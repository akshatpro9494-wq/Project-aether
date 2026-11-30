#include "aether/renderer/sandbox_renderer.hpp"
#include "aether/diagnostics/logger.hpp"
#include "aether/ecs/components.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace aether::renderer {

namespace {

struct Vertex {
    math::Vec3 position;
    math::Vec3 normal;
};

struct FieldPushConstants {
    float time;
    float amplitude;
    std::uint32_t instance_count;
    std::uint32_t pad;
};

struct ScenePushConstants {
    math::Mat4 view_proj;
    math::Vec4 light_dir;
};

} // namespace

SandboxRenderer::~SandboxRenderer() {
    shutdown();
}

core::Result<void> SandboxRenderer::initialize(const rhi::vulkan::VulkanDevice& device,
                                               rhi::vulkan::VulkanResourceManager& resources,
                                               VkFormat swapchain_format,
                                               const RendererInitConfig& config) {
    device_ = &device;
    resources_ = &resources;
    config_ = config;
    color_target_format_ = swapchain_format;
    if (config_.shader_dir.empty()) {
        config_.shader_dir = AETHER_COMPILED_SHADER_DIR;
    }

    if (config_.enable_pipeline_cache) {
        auto pc_res = pipeline_cache_.initialize(device, config_.pipeline_cache_path);
        if (!pc_res) return pc_res.error();
    }

    if (auto da = descriptors_.initialize(device, 64); !da) return da.error();
    if (config_.enable_gpu_timestamps) {
        if (auto gp = gpu_profiler_.initialize(device, config_.frames_in_flight); !gp) {
            AETHER_LOG_WARN("Renderer", "GPU profiler disabled: " + gp.error().message);
        }
    }

    if (auto mb = create_mesh_buffers(); !mb) return mb.error();
    if (auto pl = create_pipelines(swapchain_format); !pl) return pl.error();

    auto samp_res = resources_->create_sampler(rhi::SamplerDesc{
        .min_filter = rhi::FilterMode::Linear,
        .mag_filter = rhi::FilterMode::Linear,
        .mip_filter = rhi::FilterMode::Linear,
        .address_u = rhi::AddressMode::ClampToEdge,
        .address_v = rhi::AddressMode::ClampToEdge,
        .address_w = rhi::AddressMode::ClampToEdge,
        .debug_name = "AETHER_LinearClampSampler",
    });
    if (!samp_res) return samp_res.error();
    linear_sampler_ = samp_res.value();

    const std::uint32_t fif = std::max(1U, config_.frames_in_flight);
    instance_buffers_.resize(fif);
    ssbo_sets_.resize(fif, VK_NULL_HANDLE);
    composite_sets_.resize(fif, VK_NULL_HANDLE);

    const std::uint64_t ssbo_bytes = sizeof(InstanceGpuData) * std::max(1U, config_.max_instances);
    for (std::uint32_t i = 0; i < fif; ++i) {
        auto b_res = resources_->create_buffer(rhi::BufferDesc{
            .size_bytes = ssbo_bytes,
            .usage = rhi::BufferUsage::Storage,
            .memory = rhi::MemoryUsage::CpuToGpu,
            .debug_name = "AETHER_InstanceSSBO_" + std::to_string(i),
        });
        if (!b_res) return b_res.error();
        instance_buffers_[i] = b_res.value();

        auto s_res = descriptors_.allocate_set(ssbo_dsl_);
        if (!s_res) return s_res.error();
        ssbo_sets_[i] = s_res.value();

        const auto* buf = resources_->get_buffer(instance_buffers_[i]);
        VkDescriptorBufferInfo dbi{};
        dbi.buffer = buf->buffer;
        dbi.offset = 0;
        dbi.range = ssbo_bytes;

        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = ssbo_sets_[i];
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &dbi;
        vkUpdateDescriptorSets(device_->handle(), 1, &write, 0, nullptr);

        auto cs_res = descriptors_.allocate_set(sampler_dsl_);
        if (!cs_res) return cs_res.error();
        composite_sets_[i] = cs_res.value();
    }

    return core::Result<void>::ok();
}

void SandboxRenderer::shutdown() noexcept {
    if (!device_) return;
    device_->wait_idle();

    if (config_.enable_pipeline_cache) {
        auto save_res = pipeline_cache_.save();
        if (!save_res) {
            AETHER_LOG_WARN("Renderer", "Failed saving pipeline cache: " + save_res.error().message);
        }
    }

    if (resources_) {
        render_graph_.release_transient_resources(*resources_);
        if (vertex_buffer_.valid()) resources_->destroy_buffer(vertex_buffer_);
        if (index_buffer_.valid()) resources_->destroy_buffer(index_buffer_);
        if (linear_sampler_.valid()) resources_->destroy_sampler(linear_sampler_);
        if (hdr_color_target_.valid()) resources_->destroy_image(hdr_color_target_);
        if (depth_target_.valid()) resources_->destroy_image(depth_target_);
        for (auto h : instance_buffers_) {
            if (h.valid()) resources_->destroy_buffer(h);
        }
        resources_->flush_all_retirements();
    }

    vertex_buffer_ = {};
    index_buffer_ = {};
    linear_sampler_ = {};
    hdr_color_target_ = {};
    depth_target_ = {};
    instance_buffers_.clear();
    ssbo_sets_.clear();
    composite_sets_.clear();

    compute_pipeline_.shutdown();
    geom_pipeline_.shutdown();
    composite_pipeline_.shutdown();
    comp_shader_.shutdown();
    geom_vert_.shutdown();
    geom_frag_.shutdown();
    comp_vert_.shutdown();
    comp_frag_.shutdown();
    descriptors_.shutdown();
    gpu_profiler_.shutdown();
    pipeline_cache_.shutdown();

    device_ = nullptr;
    resources_ = nullptr;
}

core::Result<void> SandboxRenderer::create_mesh_buffers() {
    // Unit cube with per-face outward normals (CCW in right-handed world space)
    const std::array<Vertex, 24> vertices{{
        // +Z front
        {{-0.5f, -0.5f,  0.5f}, { 0.0f,  0.0f,  1.0f}},
        {{ 0.5f, -0.5f,  0.5f}, { 0.0f,  0.0f,  1.0f}},
        {{ 0.5f,  0.5f,  0.5f}, { 0.0f,  0.0f,  1.0f}},
        {{-0.5f,  0.5f,  0.5f}, { 0.0f,  0.0f,  1.0f}},
        // -Z back
        {{ 0.5f, -0.5f, -0.5f}, { 0.0f,  0.0f, -1.0f}},
        {{-0.5f, -0.5f, -0.5f}, { 0.0f,  0.0f, -1.0f}},
        {{-0.5f,  0.5f, -0.5f}, { 0.0f,  0.0f, -1.0f}},
        {{ 0.5f,  0.5f, -0.5f}, { 0.0f,  0.0f, -1.0f}},
        // +X right
        {{ 0.5f, -0.5f,  0.5f}, { 1.0f,  0.0f,  0.0f}},
        {{ 0.5f, -0.5f, -0.5f}, { 1.0f,  0.0f,  0.0f}},
        {{ 0.5f,  0.5f, -0.5f}, { 1.0f,  0.0f,  0.0f}},
        {{ 0.5f,  0.5f,  0.5f}, { 1.0f,  0.0f,  0.0f}},
        // -X left
        {{-0.5f, -0.5f, -0.5f}, {-1.0f,  0.0f,  0.0f}},
        {{-0.5f, -0.5f,  0.5f}, {-1.0f,  0.0f,  0.0f}},
        {{-0.5f,  0.5f,  0.5f}, {-1.0f,  0.0f,  0.0f}},
        {{-0.5f,  0.5f, -0.5f}, {-1.0f,  0.0f,  0.0f}},
        // +Y top
        {{-0.5f,  0.5f,  0.5f}, { 0.0f,  1.0f,  0.0f}},
        {{ 0.5f,  0.5f,  0.5f}, { 0.0f,  1.0f,  0.0f}},
        {{ 0.5f,  0.5f, -0.5f}, { 0.0f,  1.0f,  0.0f}},
        {{-0.5f,  0.5f, -0.5f}, { 0.0f,  1.0f,  0.0f}},
        // -Y bottom
        {{-0.5f, -0.5f, -0.5f}, { 0.0f, -1.0f,  0.0f}},
        {{ 0.5f, -0.5f, -0.5f}, { 0.0f, -1.0f,  0.0f}},
        {{ 0.5f, -0.5f,  0.5f}, { 0.0f, -1.0f,  0.0f}},
        {{-0.5f, -0.5f,  0.5f}, { 0.0f, -1.0f,  0.0f}},
    }};

    const std::array<std::uint16_t, 36> indices{{
        0, 1, 2, 2, 3, 0,
        4, 5, 6, 6, 7, 4,
        8, 9, 10, 10, 11, 8,
        12, 13, 14, 14, 15, 12,
        16, 17, 18, 18, 19, 16,
        20, 21, 22, 22, 23, 20
    }};
    index_count_ = static_cast<std::uint32_t>(indices.size());

    auto vb = resources_->create_buffer(rhi::BufferDesc{
        .size_bytes = sizeof(vertices),
        .usage = rhi::BufferUsage::Vertex | rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::GpuOnly,
        .debug_name = "AETHER_CubeVB",
    });
    if (!vb) return vb.error();
    vertex_buffer_ = vb.value();

    if (auto up = resources_->upload_buffer_staged(vertex_buffer_, vertices.data(), sizeof(vertices)); !up) {
        return up.error();
    }

    auto ib = resources_->create_buffer(rhi::BufferDesc{
        .size_bytes = sizeof(indices),
        .usage = rhi::BufferUsage::Index | rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::GpuOnly,
        .debug_name = "AETHER_CubeIB",
    });
    if (!ib) return ib.error();
    index_buffer_ = ib.value();

    if (auto up = resources_->upload_buffer_staged(index_buffer_, indices.data(), sizeof(indices)); !up) {
        return up.error();
    }

    return core::Result<void>::ok();
}

core::Result<void> SandboxRenderer::create_pipelines(VkFormat swapchain_format) {
    const auto& sd = config_.shader_dir;
    if (auto r = comp_shader_.initialize_from_file(*device_, sd / "field_sim.comp.spv", "field_sim.comp"); !r) return r;
    if (auto r = geom_vert_.initialize_from_file(*device_, sd / "geometry.vert.spv", "geometry.vert"); !r) return r;
    if (auto r = geom_frag_.initialize_from_file(*device_, sd / "geometry.frag.spv", "geometry.frag"); !r) return r;
    if (auto r = comp_vert_.initialize_from_file(*device_, sd / "composite.vert.spv", "composite.vert"); !r) return r;
    if (auto r = comp_frag_.initialize_from_file(*device_, sd / "composite.frag.spv", "composite.frag"); !r) return r;

    const rhi::vulkan::DescriptorBindingDesc ssbo_binding{
        .binding = 0,
        .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
        .count = 1,
        .stage_flags = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT,
    };
    auto ssbo_dsl_res = descriptors_.create_layout(std::span(&ssbo_binding, 1));
    if (!ssbo_dsl_res) return ssbo_dsl_res.error();
    ssbo_dsl_ = ssbo_dsl_res.value();

    const rhi::vulkan::DescriptorBindingDesc samp_binding{
        .binding = 0,
        .type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .count = 1,
        .stage_flags = VK_SHADER_STAGE_FRAGMENT_BIT,
    };
    auto samp_dsl_res = descriptors_.create_layout(std::span(&samp_binding, 1));
    if (!samp_dsl_res) return samp_dsl_res.error();
    sampler_dsl_ = samp_dsl_res.value();

    const VkPushConstantRange comp_pc{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(FieldPushConstants)};
    auto cpl = descriptors_.create_pipeline_layout(std::span(&ssbo_dsl_, 1), std::span(&comp_pc, 1));
    if (!cpl) return cpl.error();
    compute_pipe_layout_ = cpl.value();

    const VkPushConstantRange geom_pc{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ScenePushConstants)};
    auto gpl = descriptors_.create_pipeline_layout(std::span(&ssbo_dsl_, 1), std::span(&geom_pc, 1));
    if (!gpl) return gpl.error();
    geom_pipe_layout_ = gpl.value();

    auto fpl = descriptors_.create_pipeline_layout(std::span(&sampler_dsl_, 1), {});
    if (!fpl) return fpl.error();
    composite_pipe_layout_ = fpl.value();

    const VkPipelineCache cache = config_.enable_pipeline_cache ? pipeline_cache_.handle() : VK_NULL_HANDLE;

    if (auto r = compute_pipeline_.create_compute(*device_,
            rhi::vulkan::ComputePipelineDesc{
                .compute_shader = comp_shader_.handle(),
                .entry = "cs_main",
                .layout = compute_pipe_layout_,
                .debug_name = "AETHER_FieldSimCompute",
            },
            cache);
        !r) {
        return r;
    }

    rhi::vulkan::GraphicsPipelineDesc gpd;
    gpd.vertex_shader = geom_vert_.handle();
    gpd.fragment_shader = geom_frag_.handle();
    gpd.layout = geom_pipe_layout_;
    gpd.color_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    gpd.depth_format = VK_FORMAT_D32_SFLOAT;
    gpd.cull_mode = VK_CULL_MODE_BACK_BIT;
    gpd.front_face = VK_FRONT_FACE_CLOCKWISE; // Matches Vulkan Y-flipped RH projection
    gpd.depth_test = true;
    gpd.depth_write = true;
    gpd.depth_compare = VK_COMPARE_OP_GREATER_OR_EQUAL; // Reverse-Z!
    gpd.vertex_bindings = {{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX}};
    gpd.vertex_attributes = {
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
        {1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, normal)},
    };
    gpd.debug_name = "AETHER_GeometryPipeline";

    if (auto r = geom_pipeline_.create_graphics(*device_, gpd, cache); !r) {
        return r;
    }

    rhi::vulkan::GraphicsPipelineDesc cpd;
    cpd.vertex_shader = comp_vert_.handle();
    cpd.fragment_shader = comp_frag_.handle();
    cpd.layout = composite_pipe_layout_;
    cpd.color_format = swapchain_format;
    cpd.depth_format = VK_FORMAT_UNDEFINED;
    cpd.cull_mode = VK_CULL_MODE_NONE;
    cpd.depth_test = false;
    cpd.depth_write = false;
    cpd.debug_name = "AETHER_CompositePipeline";

    return composite_pipeline_.create_graphics(*device_, cpd, cache);
}

std::uint32_t SandboxRenderer::upload_ecs_instances(std::uint32_t frame_index,
                                                    const ecs::Registry& world,
                                                    math::Mat4& out_view_proj) {
    // Find primary camera or use default orbit viewpoint
    math::Vec3 cam_pos{0.0f, 6.5f, 13.5f};
    math::Mat4 view = math::look_at(cam_pos, math::Vec3{0.0f, 0.0f, 0.0f});
    float fov = math::radians(55.0f);
    float near_p = 0.1f;
    float far_p = 150.0f;

    auto& non_const_world = const_cast<ecs::Registry&>(world);
    non_const_world.view<ecs::TransformComponent, ecs::CameraComponent>(
        [&](ecs::EntityId /*e*/, ecs::TransformComponent& tf, ecs::CameraComponent& cam) {
            if (!cam.primary) return;
            const math::Vec3 forward = tf.transform.forward();
            const math::Vec3 up = tf.transform.up();
            view = math::look_at(tf.transform.position, tf.transform.position + forward, up);
            fov = cam.fov_y_radians;
            near_p = cam.near_plane;
            far_p = cam.far_plane;
        });

    const float aspect = (cached_extent_h_ > 0)
        ? (static_cast<float>(cached_extent_w_) / static_cast<float>(cached_extent_h_))
        : (16.0f / 9.0f);
    const math::Mat4 proj = math::perspective_reverse_z(fov, aspect, near_p, far_p);
    out_view_proj = proj * view;

    std::vector<InstanceGpuData> instances;
    instances.reserve(std::min<std::size_t>(world.alive_count(), config_.max_instances));

    non_const_world.view<ecs::TransformComponent, ecs::RenderableComponent>(
        [&](ecs::EntityId /*e*/, ecs::TransformComponent& tf, ecs::RenderableComponent& rnd) {
            if (!rnd.visible || instances.size() >= config_.max_instances) return;
            InstanceGpuData gpu{};
            gpu.model = tf.transform.to_matrix();
            gpu.color = rnd.tint;
            gpu.base_pos_and_phase = math::Vec4(tf.transform.position, rnd.phase_offset);
            instances.push_back(gpu);
        });

    const std::uint32_t count = static_cast<std::uint32_t>(instances.size());
    if (count > 0) {
        auto wr = resources_->write_mapped_buffer(
            instance_buffers_[frame_index], instances.data(), sizeof(InstanceGpuData) * count, 0);
        (void)wr;
    }
    last_instance_count_ = count;
    return count;
}

core::Result<void> SandboxRenderer::render_frame(const rhi::vulkan::AcquiredFrame& frame,
                                                 const ecs::Registry& world,
                                                 float elapsed_seconds,
                                                 profiling::FrameProfiler* profiler) {
    const std::uint32_t fif_idx = frame.frame_index % static_cast<std::uint32_t>(instance_buffers_.size());

    // Non-blocking collect GPU timestamps from this frame slot's previous execution
    if (gpu_profiler_.supported() && profiler) {
        double gpu_ms = 0.0;
        std::vector<profiling::GpuPassTiming> pass_timings;
        gpu_profiler_.collect_results(frame.frame_index, gpu_ms, pass_timings);
        if (gpu_ms > 0.0) {
            profiler->set_gpu_timings(gpu_ms, std::move(pass_timings));
        }
    }

    const std::uint32_t w = frame.extent.width;
    const std::uint32_t h = frame.extent.height;
    if (w == 0 || h == 0) {
        return core::Result<void>::ok();
    }

    // Recreate offscreen HDR + Depth targets if viewport changed
    if (!hdr_color_target_.valid() || cached_extent_w_ != w || cached_extent_h_ != h) {
        if (hdr_color_target_.valid()) resources_->destroy_image(hdr_color_target_);
        if (depth_target_.valid()) resources_->destroy_image(depth_target_);

        auto hdr_res = resources_->create_image(rhi::ImageDesc{
            .width = w,
            .height = h,
            .format = rhi::Format::R16G16B16A16_Float,
            .usage = rhi::ImageUsage::ColorAttachment | rhi::ImageUsage::Sampled,
            .debug_name = "AETHER_OffscreenHDR",
        });
        if (!hdr_res) return hdr_res.error();
        hdr_color_target_ = hdr_res.value();

        auto depth_res = resources_->create_image(rhi::ImageDesc{
            .width = w,
            .height = h,
            .format = rhi::Format::D32_Float,
            .usage = rhi::ImageUsage::DepthStencilAttachment,
            .debug_name = "AETHER_SceneDepth",
        });
        if (!depth_res) return depth_res.error();
        depth_target_ = depth_res.value();

        cached_extent_w_ = w;
        cached_extent_h_ = h;

        // Update all composite descriptor sets with new offscreen image view
        const auto* hdr_img = resources_->get_image(hdr_color_target_);
        const auto* samp = resources_->get_sampler(linear_sampler_);
        for (VkDescriptorSet set : composite_sets_) {
            VkDescriptorImageInfo dii{};
            dii.sampler = samp->sampler;
            dii.imageView = hdr_img->default_view;
            dii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = set;
            write.dstBinding = 0;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            write.pImageInfo = &dii;
            vkUpdateDescriptorSets(device_->handle(), 1, &write, 0, nullptr);
        }
    }

    math::Mat4 view_proj{1.0f};
    std::uint32_t instance_count = 0;
    {
        double prep_ms = 0.0;
        {
            profiling::ScopedCpuStage prep_scope(prep_ms, profiler != nullptr);
            instance_count = upload_ecs_instances(fif_idx, world, view_proj);
        }
        if (profiler) profiler->add_stage_ms(profiling::CpuStage::RenderPrep, prep_ms);
    }

    // Build declarative RenderGraph for this frame
    render_graph_.reset();
    const auto rg_ssbo = render_graph_.import_external_buffer(
        "InstanceSSBO",
        instance_buffers_[fif_idx],
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::Undefined);
    const auto rg_hdr = render_graph_.import_external_image(
        "OffscreenHDR",
        resources_->get_image(hdr_color_target_)->image,
        resources_->get_image(hdr_color_target_)->default_view,
        rhi::Format::R16G16B16A16_Float,
        1, 1,
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::SampledRead);
    const auto rg_depth = render_graph_.import_external_image(
        "SceneDepth",
        resources_->get_image(depth_target_)->image,
        resources_->get_image(depth_target_)->default_view,
        rhi::Format::D32_Float,
        1, 1,
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::DepthAttachmentWrite);
    const auto rg_swap = render_graph_.import_external_image(
        "SwapchainColor",
        frame.swapchain_image,
        frame.swapchain_view,
        rhi::vulkan::from_vk_format(frame.format),
        1, 1,
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::Present);

    render_graph_.add_pass(
        "ComputeFieldSim",
        {{rg_ssbo, rendergraph::ResourceUsage::ComputeReadWrite, {}}},
        [this, fif_idx, elapsed_seconds, instance_count](const rendergraph::RenderGraphContext& ctx) {
            if (instance_count == 0) return;
            device_->begin_cmd_label(ctx.cmd(), "ComputeFieldSim");
            vkCmdBindPipeline(ctx.cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, compute_pipeline_.handle());
            vkCmdBindDescriptorSets(
                ctx.cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, compute_pipe_layout_, 0, 1, &ssbo_sets_[fif_idx], 0, nullptr);
            const FieldPushConstants pc{elapsed_seconds, 0.55f, instance_count, 0};
            vkCmdPushConstants(ctx.cmd(), compute_pipe_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            const std::uint32_t groups = (instance_count + 63U) / 64U;
            vkCmdDispatch(ctx.cmd(), groups, 1, 1);
            device_->end_cmd_label(ctx.cmd());
        });

    render_graph_.add_pass(
        "GeometryPass",
        {
            {rg_ssbo, rendergraph::ResourceUsage::StorageRead, {}},
            {rg_hdr, rendergraph::ResourceUsage::ColorAttachmentWrite, {}},
            {rg_depth, rendergraph::ResourceUsage::DepthAttachmentWrite, {}},
        },
        [this, fif_idx, instance_count, view_proj, rg_hdr, rg_depth, w, h](const rendergraph::RenderGraphContext& ctx) {
            device_->begin_cmd_label(ctx.cmd(), "GeometryPass");

            VkRenderingAttachmentInfo color_att{};
            color_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            color_att.imageView = ctx.vk_image_view(rg_hdr);
            color_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            color_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            color_att.clearValue.color = {{0.02f, 0.025f, 0.04f, 1.0f}};

            VkRenderingAttachmentInfo depth_att{};
            depth_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depth_att.imageView = ctx.vk_image_view(rg_depth);
            depth_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depth_att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depth_att.clearValue.depthStencil = {0.0f, 0}; // Reverse-Z far clear = 0.0!

            VkRenderingInfo ri{};
            ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            ri.renderArea = {{0, 0}, {w, h}};
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &color_att;
            ri.pDepthAttachment = &depth_att;

            vkCmdBeginRendering(ctx.cmd(), &ri);
            if (instance_count > 0) {
                const VkViewport vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
                const VkRect2D sc{{0, 0}, {w, h}};
                vkCmdSetViewport(ctx.cmd(), 0, 1, &vp);
                vkCmdSetScissor(ctx.cmd(), 0, 1, &sc);

                vkCmdBindPipeline(ctx.cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, geom_pipeline_.handle());
                vkCmdBindDescriptorSets(
                    ctx.cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, geom_pipe_layout_, 0, 1, &ssbo_sets_[fif_idx], 0, nullptr);

                const ScenePushConstants pc{
                    view_proj,
                    math::Vec4(glm::normalize(math::Vec3(-0.5f, -0.8f, -0.4f)), 0.0f),
                };
                vkCmdPushConstants(
                    ctx.cmd(), geom_pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

                const VkBuffer vb = resources_->get_buffer(vertex_buffer_)->buffer;
                const VkBuffer ib = resources_->get_buffer(index_buffer_)->buffer;
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(ctx.cmd(), 0, 1, &vb, &offset);
                vkCmdBindIndexBuffer(ctx.cmd(), ib, 0, VK_INDEX_TYPE_UINT16);
                vkCmdDrawIndexed(ctx.cmd(), index_count_, instance_count, 0, 0, 0);
            }
            vkCmdEndRendering(ctx.cmd());
            device_->end_cmd_label(ctx.cmd());
        });

    render_graph_.add_pass(
        "CompositePass",
        {
            {rg_hdr, rendergraph::ResourceUsage::SampledRead, {}},
            {rg_swap, rendergraph::ResourceUsage::ColorAttachmentWrite, {}},
        },
        [this, fif_idx, rg_swap, w, h](const rendergraph::RenderGraphContext& ctx) {
            device_->begin_cmd_label(ctx.cmd(), "CompositePass");

            VkRenderingAttachmentInfo color_att{};
            color_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            color_att.imageView = ctx.vk_image_view(rg_swap);
            color_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            color_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            color_att.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};

            VkRenderingInfo ri{};
            ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            ri.renderArea = {{0, 0}, {w, h}};
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &color_att;

            vkCmdBeginRendering(ctx.cmd(), &ri);
            const VkViewport vp{0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h), 0.0f, 1.0f};
            const VkRect2D sc{{0, 0}, {w, h}};
            vkCmdSetViewport(ctx.cmd(), 0, 1, &vp);
            vkCmdSetScissor(ctx.cmd(), 0, 1, &sc);

            vkCmdBindPipeline(ctx.cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, composite_pipeline_.handle());
            vkCmdBindDescriptorSets(
                ctx.cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, composite_pipe_layout_, 0, 1, &composite_sets_[fif_idx], 0, nullptr);
            vkCmdDraw(ctx.cmd(), 3, 1, 0, 0);
            vkCmdEndRendering(ctx.cmd());
            device_->end_cmd_label(ctx.cmd());
        });

    {
        double compile_ms = 0.0;
        core::Result<rendergraph::RGCompiledPlan> comp_res = core::Result<rendergraph::RGCompiledPlan>::fail(
            core::ErrorCode::InternalError, "uninitialized");
        {
            profiling::ScopedCpuStage compile_scope(compile_ms, profiler != nullptr);
            comp_res = render_graph_.compile();
        }
        if (profiler) profiler->add_stage_ms(profiling::CpuStage::GraphCompile, compile_ms);
        if (!comp_res) return comp_res.error();
    }

    {
        double record_ms = 0.0;
        core::Result<void> exec_res = core::Result<void>::ok();
        {
            profiling::ScopedCpuStage rec_scope(record_ms, profiler != nullptr);
            if (gpu_profiler_.supported()) {
                gpu_profiler_.begin_frame(frame.cmd, frame.frame_index);
            }
            exec_res = render_graph_.execute(
                frame.cmd, *resources_, gpu_profiler_.supported() ? &gpu_profiler_ : nullptr, frame.frame_index);
            if (gpu_profiler_.supported()) {
                gpu_profiler_.end_frame(frame.cmd, frame.frame_index);
            }
        }
        if (profiler) profiler->add_stage_ms(profiling::CpuStage::CommandRecord, record_ms);
        if (!exec_res) return exec_res.error();
    }

    return core::Result<void>::ok();
}

core::Result<void> SandboxRenderer::render_headless_offscreen(const ecs::Registry& world,
                                                              std::uint32_t width,
                                                              std::uint32_t height,
                                                              float elapsed_seconds) {
    if (width == 0 || height == 0) {
        return core::Result<void>::fail(core::ErrorCode::InvalidArgument, "Headless extent must be > 0");
    }

    if (!hdr_color_target_.valid() || cached_extent_w_ != width || cached_extent_h_ != height) {
        if (hdr_color_target_.valid()) resources_->destroy_image(hdr_color_target_);
        if (depth_target_.valid()) resources_->destroy_image(depth_target_);

        auto hdr_res = resources_->create_image(rhi::ImageDesc{
            .width = width,
            .height = height,
            .format = rhi::Format::R16G16B16A16_Float,
            .usage = rhi::ImageUsage::ColorAttachment | rhi::ImageUsage::Sampled | rhi::ImageUsage::TransferSrc,
            .debug_name = "AETHER_HeadlessHDR",
        });
        if (!hdr_res) return hdr_res.error();
        hdr_color_target_ = hdr_res.value();

        auto depth_res = resources_->create_image(rhi::ImageDesc{
            .width = width,
            .height = height,
            .format = rhi::Format::D32_Float,
            .usage = rhi::ImageUsage::DepthStencilAttachment,
            .debug_name = "AETHER_HeadlessDepth",
        });
        if (!depth_res) return depth_res.error();
        depth_target_ = depth_res.value();

        cached_extent_w_ = width;
        cached_extent_h_ = height;
    }

    math::Mat4 view_proj{1.0f};
    const std::uint32_t instance_count = upload_ecs_instances(0, world, view_proj);

    render_graph_.reset();
    const auto rg_ssbo = render_graph_.import_external_buffer(
        "InstanceSSBO",
        instance_buffers_[0],
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::Undefined);
    const auto rg_hdr = render_graph_.import_external_image(
        "OffscreenHDR",
        resources_->get_image(hdr_color_target_)->image,
        resources_->get_image(hdr_color_target_)->default_view,
        rhi::Format::R16G16B16A16_Float,
        1, 1,
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::SampledRead);
    const auto rg_depth = render_graph_.import_external_image(
        "SceneDepth",
        resources_->get_image(depth_target_)->image,
        resources_->get_image(depth_target_)->default_view,
        rhi::Format::D32_Float,
        1, 1,
        rendergraph::ResourceUsage::Undefined,
        rendergraph::ResourceUsage::DepthAttachmentWrite);

    render_graph_.add_pass(
        "ComputeFieldSim",
        {{rg_ssbo, rendergraph::ResourceUsage::ComputeReadWrite, {}}},
        [this, elapsed_seconds, instance_count](const rendergraph::RenderGraphContext& ctx) {
            if (instance_count == 0) return;
            vkCmdBindPipeline(ctx.cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, compute_pipeline_.handle());
            vkCmdBindDescriptorSets(
                ctx.cmd(), VK_PIPELINE_BIND_POINT_COMPUTE, compute_pipe_layout_, 0, 1, &ssbo_sets_[0], 0, nullptr);
            const FieldPushConstants pc{elapsed_seconds, 0.55f, instance_count, 0};
            vkCmdPushConstants(ctx.cmd(), compute_pipe_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            vkCmdDispatch(ctx.cmd(), (instance_count + 63U) / 64U, 1, 1);
        });

    render_graph_.add_pass(
        "GeometryPass",
        {
            {rg_ssbo, rendergraph::ResourceUsage::StorageRead, {}},
            {rg_hdr, rendergraph::ResourceUsage::ColorAttachmentWrite, {}},
            {rg_depth, rendergraph::ResourceUsage::DepthAttachmentWrite, {}},
        },
        [this, instance_count, view_proj, rg_hdr, rg_depth, width, height](const rendergraph::RenderGraphContext& ctx) {
            VkRenderingAttachmentInfo color_att{};
            color_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            color_att.imageView = ctx.vk_image_view(rg_hdr);
            color_att.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            color_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            color_att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            color_att.clearValue.color = {{0.02f, 0.025f, 0.04f, 1.0f}};

            VkRenderingAttachmentInfo depth_att{};
            depth_att.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depth_att.imageView = ctx.vk_image_view(rg_depth);
            depth_att.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depth_att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depth_att.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depth_att.clearValue.depthStencil = {0.0f, 0};

            VkRenderingInfo ri{};
            ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            ri.renderArea = {{0, 0}, {width, height}};
            ri.layerCount = 1;
            ri.colorAttachmentCount = 1;
            ri.pColorAttachments = &color_att;
            ri.pDepthAttachment = &depth_att;

            vkCmdBeginRendering(ctx.cmd(), &ri);
            if (instance_count > 0) {
                const VkViewport vp{0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.0f, 1.0f};
                const VkRect2D sc{{0, 0}, {width, height}};
                vkCmdSetViewport(ctx.cmd(), 0, 1, &vp);
                vkCmdSetScissor(ctx.cmd(), 0, 1, &sc);

                vkCmdBindPipeline(ctx.cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, geom_pipeline_.handle());
                vkCmdBindDescriptorSets(
                    ctx.cmd(), VK_PIPELINE_BIND_POINT_GRAPHICS, geom_pipe_layout_, 0, 1, &ssbo_sets_[0], 0, nullptr);
                const ScenePushConstants pc{
                    view_proj,
                    math::Vec4(glm::normalize(math::Vec3(-0.5f, -0.8f, -0.4f)), 0.0f),
                };
                vkCmdPushConstants(
                    ctx.cmd(), geom_pipe_layout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
                const VkBuffer vb = resources_->get_buffer(vertex_buffer_)->buffer;
                const VkBuffer ib = resources_->get_buffer(index_buffer_)->buffer;
                const VkDeviceSize offset = 0;
                vkCmdBindVertexBuffers(ctx.cmd(), 0, 1, &vb, &offset);
                vkCmdBindIndexBuffer(ctx.cmd(), ib, 0, VK_INDEX_TYPE_UINT16);
                vkCmdDrawIndexed(ctx.cmd(), index_count_, instance_count, 0, 0, 0);
            }
            vkCmdEndRendering(ctx.cmd());
        });

    auto comp = render_graph_.compile();
    if (!comp) return comp.error();

    core::Result<void> exec_res = core::Result<void>::ok();
    auto sub = device_->submit_immediate([&](VkCommandBuffer cmd) {
        exec_res = render_graph_.execute(cmd, *resources_, nullptr, 0);
    });
    if (!sub) return sub.error();
    return exec_res;
}

std::string SandboxRenderer::last_render_graph_dot() const {
    return render_graph_.export_dot();
}

std::string SandboxRenderer::last_render_graph_json() const {
    return render_graph_.export_json();
}

} // namespace aether::renderer
