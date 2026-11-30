#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "aether/diagnostics/logger.hpp"
#include "aether/ecs/components.hpp"
#include "aether/ecs/registry.hpp"
#include "aether/renderer/sandbox_renderer.hpp"
#include "aether/rhi/vulkan/vulkan_context.hpp"
#include "aether/rhi/vulkan/vulkan_pipeline.hpp"
#include "aether/rhi/vulkan/vulkan_resource_manager.hpp"

#include <cmath>
#include <vector>

using Catch::Matchers::WithinAbs;

namespace {
struct VulkanTestFixture {
    aether::diagnostics::Logger logger;
    aether::rhi::vulkan::VulkanInstance instance;
    aether::rhi::vulkan::VulkanDevice device;
    aether::rhi::vulkan::VulkanResourceManager resources;
    bool available{false};

    VulkanTestFixture() {
        logger.configure(aether::diagnostics::LoggerConfig{
            .level = aether::diagnostics::LogLevel::Warn,
            .console_output = true,
            .file_output = false,
        });
        aether::diagnostics::set_default_logger(&logger);

        auto ir = instance.initialize(aether::rhi::vulkan::InstanceConfig{
            .application_name = "AETHER_IntegrationTest",
            .enable_validation = true,
            .headless = true,
            .extra_extensions = {},
        });
        if (!ir) return;

        auto dr = device.initialize(instance, VK_NULL_HANDLE, "auto");
        if (!dr) return;

        auto rr = resources.initialize(device);
        if (!rr) return;

        available = true;
    }

    ~VulkanTestFixture() {
        resources.shutdown();
        device.shutdown();
        instance.shutdown();
        aether::diagnostics::set_default_logger(nullptr);
    }
};
} // namespace

TEST_CASE("Vulkan buffer staged upload, readback, and timeline deferred destruction", "[vulkan][integration]") {
    VulkanTestFixture fx;
    if (!fx.available) {
        SKIP("No Vulkan 1.3-capable device available in environment");
    }

    const std::vector<std::uint32_t> input{11, 22, 33, 44, 55, 66, 77, 88};
    auto buf_res = fx.resources.create_buffer(aether::rhi::BufferDesc{
        .size_bytes = input.size() * sizeof(std::uint32_t),
        .usage = aether::rhi::BufferUsage::Storage | aether::rhi::BufferUsage::TransferDst |
                 aether::rhi::BufferUsage::TransferSrc,
        .memory = aether::rhi::MemoryUsage::GpuOnly,
        .debug_name = "TestDeviceBuffer",
    });
    REQUIRE(buf_res.has_value());
    const auto buf = buf_res.value();

    REQUIRE(fx.resources.upload_buffer_staged(buf, input.data(), input.size() * sizeof(std::uint32_t)).has_value());

    std::vector<std::uint32_t> readback(input.size(), 0);
    REQUIRE(fx.resources.readback_buffer(buf, readback.data(), readback.size() * sizeof(std::uint32_t)).has_value());
    REQUIRE(readback == input);

    // Generation-tracked handle + deferred retirement
    fx.resources.destroy_buffer(buf);
    REQUIRE(fx.resources.get_buffer(buf) == nullptr); // Immediately invalidates handle
    REQUIRE(fx.resources.memory_statistics().pending_retirements >= 1);

    fx.resources.flush_all_retirements();
    REQUIRE(fx.resources.memory_statistics().pending_retirements == 0);
    REQUIRE(fx.instance.validation_error_count() == 0);
}

TEST_CASE("Vulkan compute shader execution produces expected GPU readback output", "[vulkan][integration][compute]") {
    VulkanTestFixture fx;
    if (!fx.available) {
        SKIP("No Vulkan 1.3-capable device available in environment");
    }

    aether::rhi::vulkan::VulkanShaderModule comp;
    const std::filesystem::path spv = std::filesystem::path(AETHER_COMPILED_SHADER_DIR) / "field_sim.comp.spv";
    REQUIRE(comp.initialize_from_file(fx.device, spv, "field_sim_test").has_value());

    aether::rhi::vulkan::VulkanDescriptorAllocator dsl_alloc;
    REQUIRE(dsl_alloc.initialize(fx.device, 8).has_value());

    const aether::rhi::vulkan::DescriptorBindingDesc b{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT};
    auto dsl = dsl_alloc.create_layout(std::span(&b, 1));
    REQUIRE(dsl.has_value());

    const VkPushConstantRange pcr{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    auto pl = dsl_alloc.create_pipeline_layout(std::span(&dsl.value(), 1), std::span(&pcr, 1));
    REQUIRE(pl.has_value());

    aether::rhi::vulkan::VulkanPipeline pipe;
    REQUIRE(pipe.create_compute(fx.device, {comp.handle(), "cs_main", pl.value(), "TestCompute"}).has_value());

    constexpr std::uint32_t kCount = 4;
    std::vector<aether::renderer::InstanceGpuData> init_data(kCount);
    for (std::uint32_t i = 0; i < kCount; ++i) {
        init_data[i].model = aether::math::Mat4(1.0f);
        init_data[i].base_pos_and_phase = aether::math::Vec4(static_cast<float>(i), 2.0f, 0.0f, 0.0f);
    }

    auto ssbo_res = fx.resources.create_buffer(aether::rhi::BufferDesc{
        .size_bytes = sizeof(aether::renderer::InstanceGpuData) * kCount,
        .usage = aether::rhi::BufferUsage::Storage | aether::rhi::BufferUsage::TransferDst |
                 aether::rhi::BufferUsage::TransferSrc,
        .memory = aether::rhi::MemoryUsage::GpuOnly,
        .debug_name = "TestComputeSSBO",
    });
    REQUIRE(ssbo_res.has_value());
    const auto ssbo = ssbo_res.value();
    REQUIRE(fx.resources.upload_buffer_staged(ssbo, init_data.data(), sizeof(aether::renderer::InstanceGpuData) * kCount).has_value());

    auto set_res = dsl_alloc.allocate_set(dsl.value());
    REQUIRE(set_res.has_value());
    VkDescriptorBufferInfo dbi{fx.resources.get_buffer(ssbo)->buffer, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, set_res.value(), 0, 0, 1,
                           VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &dbi, nullptr};
    vkUpdateDescriptorSets(fx.device.handle(), 1, &w, 0, nullptr);

    struct Push { float time; float amp; std::uint32_t count; std::uint32_t pad; } pc{1.0f, 0.5f, kCount, 0};
    REQUIRE(fx.device.submit_immediate([&](VkCommandBuffer cmd) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.handle());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pl.value(), 0, 1, &set_res.value(), 0, nullptr);
        vkCmdPushConstants(cmd, pl.value(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, 1, 1, 1);
    }).has_value());

    std::vector<aether::renderer::InstanceGpuData> output(kCount);
    REQUIRE(fx.resources.readback_buffer(ssbo, output.data(), sizeof(aether::renderer::InstanceGpuData) * kCount).has_value());

    for (std::uint32_t i = 0; i < kCount; ++i) {
        const float expected_wave = std::sin(1.0f * 2.2f + static_cast<float>(i) * 0.45f);
        const float expected_y = 2.0f + expected_wave * 0.5f;
        REQUIRE_THAT(output[i].model[3][1], WithinAbs(expected_y, 1e-4f));
    }

    fx.resources.destroy_buffer(ssbo);
    fx.resources.flush_all_retirements();
    pipe.shutdown();
    dsl_alloc.shutdown();
    comp.shutdown();
    REQUIRE(fx.instance.validation_error_count() == 0);
}

TEST_CASE("Vulkan headless SandboxRenderer multi-pass Compute->Geometry execution", "[vulkan][integration][renderer]") {
    VulkanTestFixture fx;
    if (!fx.available) {
        SKIP("No Vulkan 1.3-capable device available in environment");
    }

    aether::renderer::SandboxRenderer renderer;
    REQUIRE(renderer.initialize(fx.device, fx.resources, VK_FORMAT_B8G8R8A8_SRGB,
        aether::renderer::RendererInitConfig{
            .frames_in_flight = 2,
            .max_instances = 128,
            .enable_pipeline_cache = false,
            .pipeline_cache_path = {},
            .shader_dir = {},
            .enable_gpu_timestamps = false,
        }).has_value());

    aether::ecs::Registry world;
    auto cam = world.create_entity();
    world.emplace<aether::ecs::TransformComponent>(cam, aether::ecs::TransformComponent{
        .transform = {.position = {0.0f, 3.0f, 6.0f}},
    });
    world.emplace<aether::ecs::CameraComponent>(cam);

    for (int i = 0; i < 8; ++i) {
        auto e = world.create_entity();
        world.emplace<aether::ecs::TransformComponent>(e, aether::ecs::TransformComponent{
            .transform = {.position = {static_cast<float>(i) - 3.5f, 0.0f, 0.0f}},
        });
        world.emplace<aether::ecs::RenderableComponent>(e);
    }

    for (int f = 0; f < 3; ++f) {
        REQUIRE(renderer.render_headless_offscreen(world, 320, 240, static_cast<float>(f) * 0.016f).has_value());
    }
    REQUIRE(renderer.last_instance_count() == 8);
    REQUIRE(renderer.last_render_graph_dot().find("ComputeFieldSim") != std::string::npos);
    REQUIRE(renderer.last_render_graph_dot().find("GeometryPass") != std::string::npos);

    renderer.shutdown();
    REQUIRE(fx.instance.validation_error_count() == 0);
}
