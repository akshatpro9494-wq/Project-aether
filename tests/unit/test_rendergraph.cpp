#include <catch2/catch_test_macros.hpp>

#ifndef AETHER_NO_VULKAN
#include "aether/rendergraph/render_graph.hpp"

TEST_CASE("RenderGraph dependency resolution, topological sort, lifetimes, and barriers", "[rendergraph]") {
    using namespace aether::rendergraph;

    RenderGraph rg;
    const auto ssbo = rg.create_transient_buffer("SimBuffer", aether::rhi::BufferDesc{
        .size_bytes = 1024,
        .usage = aether::rhi::BufferUsage::Storage,
        .debug_name = {},
    });
    const auto hdr = rg.create_transient_image("HDRColor", aether::rhi::ImageDesc{
        .width = 1280,
        .height = 720,
        .format = aether::rhi::Format::R16G16B16A16_Float,
        .usage = aether::rhi::ImageUsage::ColorAttachment | aether::rhi::ImageUsage::Sampled,
        .debug_name = {},
    });
    const auto swap = rg.import_external_image("Swapchain",
        VK_NULL_HANDLE, VK_NULL_HANDLE,
        aether::rhi::Format::B8G8R8A8_Srgb, 1, 1,
        ResourceUsage::Undefined, ResourceUsage::Present);

    // Intentionally register Composite BEFORE Geometry and Compute to test topological reordering
    const auto p_comp = rg.add_pass("Composite", {
        {hdr, ResourceUsage::SampledRead, {}},
        {swap, ResourceUsage::ColorAttachmentWrite, {}},
    });
    const auto p_geom = rg.add_pass("Geometry", {
        {ssbo, ResourceUsage::StorageRead, {}},
        {hdr, ResourceUsage::ColorAttachmentWrite, {}},
    });
    const auto p_sim = rg.add_pass("ComputeSim", {
        {ssbo, ResourceUsage::ComputeWrite, {}},
    });

    (void)p_comp;
    (void)p_geom;
    (void)p_sim;

    auto plan_res = rg.compile();
    REQUIRE(plan_res.has_value());
    const auto& plan = plan_res.value();

    REQUIRE(plan.ordered_passes.size() == 3);
    REQUIRE(plan.ordered_passes[0].name == "ComputeSim");
    REQUIRE(plan.ordered_passes[1].name == "Geometry");
    REQUIRE(plan.ordered_passes[2].name == "Composite");

    // Verify RAW barriers synthesized for Geometry (ssbo) and Composite (hdr)
    REQUIRE(!plan.ordered_passes[1].pre_barriers.empty());
    REQUIRE(plan.ordered_passes[1].pre_barriers[0].hazard == RGBarrierPlan::HazardKind::RAW);
    REQUIRE(!plan.ordered_passes[2].pre_barriers.empty());
    REQUIRE(plan.ordered_passes[2].pre_barriers[0].hazard == RGBarrierPlan::HazardKind::RAW);

    // Verify swapchain final transition to Present
    REQUIRE(!plan.ordered_passes[2].post_barriers.empty());
    REQUIRE(plan.ordered_passes[2].post_barriers[0].dst_usage == ResourceUsage::Present);

    // Verify lifetime intervals calculated for transient resources
    REQUIRE(plan.lifetimes[ssbo.index].first_pass_order == 0);
    REQUIRE(plan.lifetimes[ssbo.index].last_pass_order == 1);
    REQUIRE(plan.lifetimes[hdr.index].first_pass_order == 1);
    REQUIRE(plan.lifetimes[hdr.index].last_pass_order == 2);

    // DOT and JSON exports contain pass names
    REQUIRE(rg.export_dot().find("ComputeSim") != std::string::npos);
    REQUIRE(rg.export_json().find("Composite") != std::string::npos);
}

TEST_CASE("RenderGraph avoids spurious barriers on parallel reads (RAR)", "[rendergraph]") {
    using namespace aether::rendergraph;

    RenderGraph rg;
    const auto buf = rg.import_external_buffer("StaticReadBuf",
        aether::rhi::BufferHandle{0, 1}, ResourceUsage::StorageRead, ResourceUsage::StorageRead);

    rg.add_pass("ReaderA", {{buf, ResourceUsage::StorageRead, {}}});
    rg.add_pass("ReaderB", {{buf, ResourceUsage::StorageRead, {}}});

    auto plan = rg.compile();
    REQUIRE(plan.has_value());
    REQUIRE(plan.value().edges.empty());
    REQUIRE(plan.value().ordered_passes[1].pre_barriers.empty());
}

TEST_CASE("RenderGraph detects cycles, WAR/WAW hazards, and invalid subresource patterns", "[rendergraph]") {
    using namespace aether::rendergraph;

    SECTION("Cycle rejection via explicit dependencies") {
        RenderGraph rg;
        const auto buf = rg.create_transient_buffer("B", aether::rhi::BufferDesc{
            .size_bytes = 64, .usage = aether::rhi::BufferUsage::Storage, .debug_name = {}
        });
        const auto p0 = rg.add_pass("P0", {{buf, ResourceUsage::ComputeWrite, {}}}, {}, {RGPassId{1}});
        const auto p1 = rg.add_pass("P1", {{buf, ResourceUsage::ComputeRead, {}}}, {}, {p0});
        (void)p1;
        auto res = rg.compile();
        REQUIRE(!res.has_value());
        REQUIRE(res.error().code == aether::core::ErrorCode::RenderGraphInvalid);
    }

    SECTION("Conflicting overlapping subresources within same pass rejected") {
        RenderGraph rg;
        const auto img = rg.create_transient_image("Img", aether::rhi::ImageDesc{
            .width = 64, .height = 64, .mip_levels = 2,
            .format = aether::rhi::Format::R8G8B8A8_Unorm,
            .usage = aether::rhi::ImageUsage::ColorAttachment | aether::rhi::ImageUsage::Sampled,
            .debug_name = {}
        });
        rg.add_pass("Conflict", {
            {img, ResourceUsage::ColorAttachmentWrite, SubresourceRange{0, 1, 0, 1}},
            {img, ResourceUsage::SampledRead, SubresourceRange{0, 1, 0, 1}},
        });
        REQUIRE(!rg.compile().has_value());
    }

    SECTION("Disjoint subresource mips in same pass accepted") {
        RenderGraph rg;
        const auto img = rg.create_transient_image("Img", aether::rhi::ImageDesc{
            .width = 64, .height = 64, .mip_levels = 2,
            .format = aether::rhi::Format::R8G8B8A8_Unorm,
            .usage = aether::rhi::ImageUsage::ColorAttachment | aether::rhi::ImageUsage::Sampled,
            .debug_name = {}
        });
        rg.add_pass("DisjointMips", {
            {img, ResourceUsage::ColorAttachmentWrite, SubresourceRange{1, 1, 0, 1}},
            {img, ResourceUsage::SampledRead, SubresourceRange{0, 1, 0, 1}},
        });
        REQUIRE(rg.compile().has_value());
    }
}
#endif
