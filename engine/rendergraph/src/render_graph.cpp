#include "aether/rendergraph/render_graph.hpp"
#include "aether/diagnostics/logger.hpp"

#include <algorithm>
#include <queue>
#include <set>
#include <sstream>

namespace aether::rendergraph {

RGUsageState map_usage_to_vulkan(ResourceUsage usage, bool is_depth_image) noexcept {
    switch (usage) {
        case ResourceUsage::Undefined:
            return {VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, VK_ACCESS_2_NONE, VK_IMAGE_LAYOUT_UNDEFINED};
        case ResourceUsage::ComputeRead:
            return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        case ResourceUsage::ComputeWrite:
            return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_WRITE_BIT,
                    VK_IMAGE_LAYOUT_GENERAL};
        case ResourceUsage::ComputeReadWrite:
            return {VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT,
                    VK_IMAGE_LAYOUT_GENERAL};
        case ResourceUsage::StorageRead:
            return {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED};
        case ResourceUsage::VertexRead:
            return {VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT,
                    VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED};
        case ResourceUsage::IndexRead:
            return {VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT,
                    VK_ACCESS_2_INDEX_READ_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED};
        case ResourceUsage::UniformRead:
            return {VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_UNIFORM_READ_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED};
        case ResourceUsage::SampledRead:
            return {VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                    is_depth_image ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                                   : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        case ResourceUsage::ColorAttachmentWrite:
            return {VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        case ResourceUsage::DepthAttachmentRead:
            return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        case ResourceUsage::DepthAttachmentWrite:
            return {VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
        case ResourceUsage::TransferSrc:
            return {VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_READ_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
        case ResourceUsage::TransferDst:
            return {VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
        case ResourceUsage::Present:
            return {VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT,
                    VK_ACCESS_2_NONE,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};
    }
    return {};
}

rhi::BufferHandle RenderGraphContext::buffer_handle(RGResourceId id) const noexcept {
    if (!id.valid() || id.index >= transient_buffers_.size()) return {};
    return transient_buffers_[id.index];
}

rhi::ImageHandle RenderGraphContext::image_handle(RGResourceId id) const noexcept {
    if (!id.valid() || id.index >= transient_images_.size()) return {};
    return transient_images_[id.index];
}

VkImage RenderGraphContext::vk_image(RGResourceId id) const noexcept {
    if (!id.valid() || id.index >= external_vk_images_.size()) return VK_NULL_HANDLE;
    return external_vk_images_[id.index];
}

VkImageView RenderGraphContext::vk_image_view(RGResourceId id) const noexcept {
    if (!id.valid() || id.index >= external_vk_views_.size()) return VK_NULL_HANDLE;
    return external_vk_views_[id.index];
}

void RenderGraph::reset() {
    resources_.clear();
    passes_.clear();
    compiled_plan_ = RGCompiledPlan{};
    compiled_ = false;
    resolved_vk_images_.clear();
    resolved_vk_views_.clear();
}

void RenderGraph::release_transient_resources(rhi::vulkan::VulkanResourceManager& resources) {
    for (auto h : transient_buffers_) {
        if (h.valid()) resources.destroy_buffer(h);
    }
    transient_buffers_.clear();
    for (auto h : transient_images_) {
        if (h.valid()) resources.destroy_image(h);
    }
    transient_images_.clear();
}

RGResourceId RenderGraph::create_transient_buffer(std::string name, const rhi::BufferDesc& desc) {
    const RGResourceId id{static_cast<std::uint32_t>(resources_.size())};
    ResourceNode node;
    node.name = std::move(name);
    node.kind = RGResourceKind::Buffer;
    node.external = false;
    node.buffer_desc = desc;
    resources_.push_back(std::move(node));
    compiled_ = false;
    return id;
}

RGResourceId RenderGraph::create_transient_image(std::string name, const rhi::ImageDesc& desc) {
    const RGResourceId id{static_cast<std::uint32_t>(resources_.size())};
    ResourceNode node;
    node.name = std::move(name);
    node.kind = RGResourceKind::Image;
    node.external = false;
    node.is_depth = rhi::vulkan::is_depth_format(desc.format);
    node.mip_levels = std::max(1U, desc.mip_levels);
    node.array_layers = std::max(1U, desc.array_layers);
    node.image_desc = desc;
    resources_.push_back(std::move(node));
    compiled_ = false;
    return id;
}

RGResourceId RenderGraph::import_external_buffer(std::string name,
                                                 rhi::BufferHandle handle,
                                                 ResourceUsage initial_usage,
                                                 ResourceUsage final_usage) {
    const RGResourceId id{static_cast<std::uint32_t>(resources_.size())};
    ResourceNode node;
    node.name = std::move(name);
    node.kind = RGResourceKind::Buffer;
    node.external = true;
    node.external_buffer = handle;
    node.initial_usage = initial_usage;
    node.final_usage = final_usage;
    resources_.push_back(std::move(node));
    compiled_ = false;
    return id;
}

RGResourceId RenderGraph::import_external_image(std::string name,
                                                VkImage image,
                                                VkImageView view,
                                                rhi::Format format,
                                                std::uint32_t mip_levels,
                                                std::uint32_t array_layers,
                                                ResourceUsage initial_usage,
                                                ResourceUsage final_usage) {
    const RGResourceId id{static_cast<std::uint32_t>(resources_.size())};
    ResourceNode node;
    node.name = std::move(name);
    node.kind = RGResourceKind::Image;
    node.external = true;
    node.is_depth = rhi::vulkan::is_depth_format(format);
    node.mip_levels = std::max(1U, mip_levels);
    node.array_layers = std::max(1U, array_layers);
    node.external_vk_image = image;
    node.external_vk_view = view;
    node.initial_usage = initial_usage;
    node.final_usage = final_usage;
    resources_.push_back(std::move(node));
    compiled_ = false;
    return id;
}

RGResourceId RenderGraph::import_external_image(std::string name,
                                                rhi::ImageHandle handle,
                                                ResourceUsage initial_usage,
                                                ResourceUsage final_usage) {
    const RGResourceId id{static_cast<std::uint32_t>(resources_.size())};
    ResourceNode node;
    node.name = std::move(name);
    node.kind = RGResourceKind::Image;
    node.external = true;
    node.external_image = handle;
    node.initial_usage = initial_usage;
    node.final_usage = final_usage;
    resources_.push_back(std::move(node));
    compiled_ = false;
    return id;
}

RGPassId RenderGraph::add_pass(std::string name,
                               std::vector<RGResourceAccess> accesses,
                               ExecuteCallback execute_fn,
                               std::vector<RGPassId> explicit_dependencies) {
    const RGPassId id{static_cast<std::uint32_t>(passes_.size())};
    passes_.push_back(PassNode{
        std::move(name),
        std::move(accesses),
        std::move(explicit_dependencies),
        std::move(execute_fn),
    });
    compiled_ = false;
    return id;
}

core::Result<RGCompiledPlan> RenderGraph::compile() {
    compiled_ = false;
    compiled_plan_ = RGCompiledPlan{};

    if (passes_.empty()) {
        compiled_ = true;
        return core::Result<RGCompiledPlan>::ok(compiled_plan_);
    }

    const std::size_t num_passes = passes_.size();
    const std::size_t num_res = resources_.size();

    // 1. Validate resource handles, subresource bounds, and intra-pass conflicts
    for (std::size_t p = 0; p < num_passes; ++p) {
        const auto& pass = passes_[p];
        for (const auto& dep : pass.explicit_deps) {
            if (!dep.valid() || dep.index >= num_passes) {
                return core::Result<RGCompiledPlan>::fail(
                    core::ErrorCode::RenderGraphInvalid,
                    "Pass '" + pass.name + "' references invalid explicit dependency pass id");
            }
            if (dep.index == p) {
                return core::Result<RGCompiledPlan>::fail(
                    core::ErrorCode::RenderGraphInvalid,
                    "Pass '" + pass.name + "' has a self-dependency cycle");
            }
        }

        for (std::size_t a_idx = 0; a_idx < pass.accesses.size(); ++a_idx) {
            const auto& acc = pass.accesses[a_idx];
            if (!acc.resource.valid() || acc.resource.index >= num_res) {
                return core::Result<RGCompiledPlan>::fail(
                    core::ErrorCode::RenderGraphInvalid,
                    "Pass '" + pass.name + "' references invalid RGResourceId");
            }
            if (acc.usage == ResourceUsage::Undefined) {
                return core::Result<RGCompiledPlan>::fail(
                    core::ErrorCode::RenderGraphInvalid,
                    "Pass '" + pass.name + "' declares ResourceUsage::Undefined");
            }
            const auto& res = resources_[acc.resource.index];
            if (res.kind == RGResourceKind::Image) {
                if (acc.subresources.mip_count == 0 || acc.subresources.layer_count == 0 ||
                    acc.subresources.base_mip + acc.subresources.mip_count > res.mip_levels ||
                    acc.subresources.base_layer + acc.subresources.layer_count > res.array_layers) {
                    return core::Result<RGCompiledPlan>::fail(
                        core::ErrorCode::RenderGraphInvalid,
                        "Pass '" + pass.name + "' declares out-of-bounds image subresources on '" + res.name + "'");
                }
            }
            if (res.kind == RGResourceKind::Buffer &&
                (acc.usage == ResourceUsage::ColorAttachmentWrite ||
                 acc.usage == ResourceUsage::DepthAttachmentRead ||
                 acc.usage == ResourceUsage::DepthAttachmentWrite ||
                 acc.usage == ResourceUsage::Present)) {
                return core::Result<RGCompiledPlan>::fail(
                    core::ErrorCode::RenderGraphInvalid,
                    "Pass '" + pass.name + "' uses image-only usage on buffer '" + res.name + "'");
            }

            // Detect conflicting overlapping subresource accesses within the same pass
            for (std::size_t b_idx = a_idx + 1; b_idx < pass.accesses.size(); ++b_idx) {
                const auto& other = pass.accesses[b_idx];
                if (acc.resource == other.resource &&
                    acc.subresources.overlaps(other.subresources) &&
                    (is_write_usage(acc.usage) || is_write_usage(other.usage) || acc.usage != other.usage)) {
                    return core::Result<RGCompiledPlan>::fail(
                        core::ErrorCode::RenderGraphInvalid,
                        "Pass '" + pass.name + "' declares conflicting overlapping accesses on resource '" +
                            res.name + "'");
                }
            }
        }
    }

    // 2. Build dependency graph (explicit edges + RAW/WAR/WAW resource hazard edges)
    std::vector<std::set<std::uint32_t>> adj(num_passes);
    std::vector<std::uint32_t> indegree(num_passes, 0);

    auto add_edge = [&](std::uint32_t from, std::uint32_t to) {
        if (from == to) return;
        if (adj[from].insert(to).second) {
            ++indegree[to];
            compiled_plan_.edges.emplace_back(RGPassId{from}, RGPassId{to});
        }
    };

    for (std::uint32_t p = 0; p < num_passes; ++p) {
        for (const auto& dep : passes_[p].explicit_deps) {
            add_edge(dep.index, p);
        }
    }

    struct SubresourceTrack {
        std::uint32_t pass_idx{0};
        ResourceUsage usage{ResourceUsage::Undefined};
        SubresourceRange range{};
    };
    std::vector<std::vector<SubresourceTrack>> all_writers(num_res);
    for (std::uint32_t p = 0; p < num_passes; ++p) {
        for (const auto& acc : passes_[p].accesses) {
            if (is_write_usage(acc.usage)) {
                all_writers[acc.resource.index].push_back(SubresourceTrack{p, acc.usage, acc.subresources});
            }
        }
    }

    std::vector<std::vector<SubresourceTrack>> last_writers(num_res);
    std::vector<std::vector<SubresourceTrack>> active_readers(num_res);

    for (std::uint32_t p = 0; p < num_passes; ++p) {
        for (const auto& acc : passes_[p].accesses) {
            const std::uint32_t r = acc.resource.index;
            const auto& res = resources_[r];
            if (is_write_usage(acc.usage)) {
                // WAW against overlapping previous writers
                for (const auto& w : last_writers[r]) {
                    if (w.range.overlaps(acc.subresources)) {
                        add_edge(w.pass_idx, p);
                    }
                }
                // WAR against overlapping active readers since last write
                for (const auto& rd : active_readers[r]) {
                    if (rd.range.overlaps(acc.subresources)) {
                        add_edge(rd.pass_idx, p);
                    }
                }
                last_writers[r].push_back(SubresourceTrack{p, acc.usage, acc.subresources});
                // Remove covered readers (exact/overlapping cleared when written)
                std::erase_if(active_readers[r], [&](const SubresourceTrack& rd) {
                    return rd.range.overlaps(acc.subresources);
                });
            } else {
                // RAW against overlapping previous writers (RAR creates NO edge!)
                bool has_prior_writer = false;
                for (const auto& w : last_writers[r]) {
                    if (w.range.overlaps(acc.subresources)) {
                        add_edge(w.pass_idx, p);
                        has_prior_writer = true;
                    }
                }
                // If no prior writer exists and the resource starts Undefined (transient or uninitialized external),
                // bind this read to the first producer writing an overlapping subresource rather than creating a fake WAR.
                bool bound_to_future_producer = false;
                if (!has_prior_writer && (!res.external || res.initial_usage == ResourceUsage::Undefined)) {
                    for (const auto& w : all_writers[r]) {
                        if (w.range.overlaps(acc.subresources)) {
                            add_edge(w.pass_idx, p);
                            bound_to_future_producer = true;
                            break;
                        }
                    }
                }
                if (!bound_to_future_producer) {
                    active_readers[r].push_back(SubresourceTrack{p, acc.usage, acc.subresources});
                }
            }
        }
    }

    // 3. Kahn's topological sort with deterministic registration-order tie-breaking + cycle detection
    std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<std::uint32_t>> ready;
    for (std::uint32_t p = 0; p < num_passes; ++p) {
        if (indegree[p] == 0) {
            ready.push(p);
        }
    }

    std::vector<std::uint32_t> order;
    order.reserve(num_passes);
    while (!ready.empty()) {
        const std::uint32_t u = ready.top();
        ready.pop();
        order.push_back(u);
        for (std::uint32_t v : adj[u]) {
            if (--indegree[v] == 0) {
                ready.push(v);
            }
        }
    }

    if (order.size() != num_passes) {
        std::ostringstream oss;
        oss << "RenderGraph cycle detected involving passes:";
        for (std::uint32_t p = 0; p < num_passes; ++p) {
            if (indegree[p] > 0) {
                oss << " '" << passes_[p].name << "'";
            }
        }
        return core::Result<RGCompiledPlan>::fail(core::ErrorCode::RenderGraphInvalid, oss.str());
    }

    // 4. Resource lifetime analysis & Synchronization2 barrier synthesis
    compiled_plan_.lifetimes.resize(num_res);
    for (std::uint32_t r = 0; r < num_res; ++r) {
        compiled_plan_.lifetimes[r].resource = RGResourceId{r};
        compiled_plan_.lifetimes[r].name = resources_[r].name;
        compiled_plan_.lifetimes[r].external = resources_[r].external;
    }

    struct ResourceTrackedState {
        ResourceUsage usage{ResourceUsage::Undefined};
        bool had_access{false};
    };
    std::vector<ResourceTrackedState> tracked(num_res);
    for (std::uint32_t r = 0; r < num_res; ++r) {
        tracked[r].usage = resources_[r].external ? resources_[r].initial_usage : ResourceUsage::Undefined;
    }

    compiled_plan_.ordered_passes.reserve(num_passes);
    for (std::uint32_t exec_idx = 0; exec_idx < num_passes; ++exec_idx) {
        const std::uint32_t p = order[exec_idx];
        const auto& pass = passes_[p];
        RGCompiledPass compiled_pass;
        compiled_pass.pass_id = RGPassId{p};
        compiled_pass.name = pass.name;

        for (const auto& acc : pass.accesses) {
            const std::uint32_t r = acc.resource.index;
            const auto& res = resources_[r];
            auto& life = compiled_plan_.lifetimes[r];
            life.first_pass_order = std::min(life.first_pass_order, exec_idx);
            life.last_pass_order = std::max(life.last_pass_order, exec_idx);

            const ResourceUsage prev = tracked[r].usage;
            const bool need_barrier = !tracked[r].had_access
                ? (res.kind == RGResourceKind::Image && prev != acc.usage) || is_write_usage(prev)
                : (is_write_usage(prev) || is_write_usage(acc.usage) ||
                   (res.kind == RGResourceKind::Image && prev != acc.usage));

            if (need_barrier) {
                RGBarrierPlan::HazardKind hazard = RGBarrierPlan::HazardKind::InitialTransition;
                if (tracked[r].had_access) {
                    if (is_write_usage(prev) && is_write_usage(acc.usage)) {
                        hazard = RGBarrierPlan::HazardKind::WAW;
                    } else if (is_write_usage(prev)) {
                        hazard = RGBarrierPlan::HazardKind::RAW;
                    } else {
                        hazard = RGBarrierPlan::HazardKind::WAR;
                    }
                }
                compiled_pass.pre_barriers.push_back(RGBarrierPlan{
                    .resource = acc.resource,
                    .kind = res.kind,
                    .hazard = hazard,
                    .src_usage = prev,
                    .dst_usage = acc.usage,
                    .subresources = acc.subresources,
                    .is_depth = res.is_depth,
                });
            }

            tracked[r].usage = acc.usage;
            tracked[r].had_access = true;
        }

        compiled_plan_.ordered_passes.push_back(std::move(compiled_pass));
    }

    // 5. External resource final-state transitions (e.g., swapchain -> Present)
    if (!compiled_plan_.ordered_passes.empty()) {
        auto& last_pass = compiled_plan_.ordered_passes.back();
        for (std::uint32_t r = 0; r < num_res; ++r) {
            const auto& res = resources_[r];
            if (!res.external) continue;
            if (res.final_usage != ResourceUsage::Undefined && tracked[r].usage != res.final_usage) {
                last_pass.post_barriers.push_back(RGBarrierPlan{
                    .resource = RGResourceId{r},
                    .kind = res.kind,
                    .hazard = RGBarrierPlan::HazardKind::FinalTransition,
                    .src_usage = tracked[r].usage,
                    .dst_usage = res.final_usage,
                    .subresources = SubresourceRange{0, res.mip_levels, 0, res.array_layers},
                    .is_depth = res.is_depth,
                });
            }
        }
    }

    compiled_ = true;
    return core::Result<RGCompiledPlan>::ok(compiled_plan_);
}

void RenderGraph::emit_barrier_batch(VkCommandBuffer cmd,
                                       const std::vector<RGBarrierPlan>& plans,
                                       rhi::vulkan::VulkanResourceManager& resources) const {
    if (plans.empty()) return;

    std::vector<VkImageMemoryBarrier2> img_barriers;
    std::vector<VkBufferMemoryBarrier2> buf_barriers;

    for (const auto& b : plans) {
        const RGUsageState src_state = map_usage_to_vulkan(b.src_usage, b.is_depth);
        const RGUsageState dst_state = map_usage_to_vulkan(b.dst_usage, b.is_depth);

        if (b.kind == RGResourceKind::Image) {
            const VkImage vk_img = resolved_vk_images_[b.resource.index];
            if (vk_img == VK_NULL_HANDLE) continue;

            VkImageMemoryBarrier2 imb{};
            imb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            imb.srcStageMask = src_state.stage_mask;
            imb.srcAccessMask = src_state.access_mask;
            imb.dstStageMask = dst_state.stage_mask;
            imb.dstAccessMask = dst_state.access_mask;
            imb.oldLayout = src_state.layout;
            imb.newLayout = dst_state.layout;
            imb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            imb.image = vk_img;
            imb.subresourceRange.aspectMask = b.is_depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
            imb.subresourceRange.baseMipLevel = b.subresources.base_mip;
            imb.subresourceRange.levelCount = b.subresources.mip_count;
            imb.subresourceRange.baseArrayLayer = b.subresources.base_layer;
            imb.subresourceRange.layerCount = b.subresources.layer_count;
            img_barriers.push_back(imb);
        } else {
            const auto bh = resources_[b.resource.index].external
                ? resources_[b.resource.index].external_buffer
                : transient_buffers_[b.resource.index];
            const auto* buf = resources.get_buffer(bh);
            if (!buf) continue;

            VkBufferMemoryBarrier2 bmb{};
            bmb.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2;
            bmb.srcStageMask = src_state.stage_mask;
            bmb.srcAccessMask = src_state.access_mask;
            bmb.dstStageMask = dst_state.stage_mask;
            bmb.dstAccessMask = dst_state.access_mask;
            bmb.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bmb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            bmb.buffer = buf->buffer;
            bmb.offset = 0;
            bmb.size = VK_WHOLE_SIZE;
            buf_barriers.push_back(bmb);
        }
    }

    if (img_barriers.empty() && buf_barriers.empty()) return;

    VkDependencyInfo dep{};
    dep.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dep.bufferMemoryBarrierCount = static_cast<std::uint32_t>(buf_barriers.size());
    dep.pBufferMemoryBarriers = buf_barriers.empty() ? nullptr : buf_barriers.data();
    dep.imageMemoryBarrierCount = static_cast<std::uint32_t>(img_barriers.size());
    dep.pImageMemoryBarriers = img_barriers.empty() ? nullptr : img_barriers.data();
    vkCmdPipelineBarrier2(cmd, &dep);
}

core::Result<void> RenderGraph::execute(VkCommandBuffer cmd,
                                        rhi::vulkan::VulkanResourceManager& resources,
                                        rhi::vulkan::VulkanGpuProfiler* gpu_profiler,
                                        std::uint32_t frame_index) {
    if (!compiled_) {
        auto comp = compile();
        if (!comp) return comp.error();
    }

    const std::size_t num_res = resources_.size();
    transient_buffers_.resize(num_res);
    transient_images_.resize(num_res);
    resolved_vk_images_.assign(num_res, VK_NULL_HANDLE);
    resolved_vk_views_.assign(num_res, VK_NULL_HANDLE);

    // Ensure transient resources exist and match descriptor sizes
    for (std::size_t r = 0; r < num_res; ++r) {
        const auto& res = resources_[r];
        if (res.external) {
            if (res.kind == RGResourceKind::Image) {
                if (res.external_image.valid()) {
                    if (const auto* img = resources.get_image(res.external_image)) {
                        resolved_vk_images_[r] = img->image;
                        resolved_vk_views_[r] = img->default_view;
                    }
                } else {
                    resolved_vk_images_[r] = res.external_vk_image;
                    resolved_vk_views_[r] = res.external_vk_view;
                }
            }
            continue;
        }

        if (res.kind == RGResourceKind::Buffer) {
            auto* existing = resources.get_buffer(transient_buffers_[r]);
            if (!existing || existing->desc.size_bytes != res.buffer_desc.size_bytes) {
                if (transient_buffers_[r].valid()) resources.destroy_buffer(transient_buffers_[r]);
                auto created = resources.create_buffer(res.buffer_desc);
                if (!created) return created.error();
                transient_buffers_[r] = created.value();
            }
        } else {
            auto* existing = resources.get_image(transient_images_[r]);
            if (!existing || existing->desc.width != res.image_desc.width ||
                existing->desc.height != res.image_desc.height ||
                existing->desc.format != res.image_desc.format) {
                if (transient_images_[r].valid()) resources.destroy_image(transient_images_[r]);
                auto created = resources.create_image(res.image_desc);
                if (!created) return created.error();
                transient_images_[r] = created.value();
            }
            if (const auto* img = resources.get_image(transient_images_[r])) {
                resolved_vk_images_[r] = img->image;
                resolved_vk_views_[r] = img->default_view;
            }
        }
    }

    const RenderGraphContext ctx(
        cmd, resources, transient_buffers_, transient_images_, resolved_vk_images_, resolved_vk_views_);

    for (const auto& cp : compiled_plan_.ordered_passes) {
        emit_barrier_batch(cmd, cp.pre_barriers, resources);

        std::uint32_t gpu_scope = UINT32_MAX;
        if (gpu_profiler && gpu_profiler->supported()) {
            gpu_scope = gpu_profiler->begin_pass(cmd, frame_index, cp.name);
        }

        const auto& pass = passes_[cp.pass_id.index];
        if (pass.execute_fn) {
            pass.execute_fn(ctx);
        }

        if (gpu_profiler && gpu_profiler->supported() && gpu_scope != UINT32_MAX) {
            gpu_profiler->end_pass(cmd, frame_index, gpu_scope);
        }

        emit_barrier_batch(cmd, cp.post_barriers, resources);
    }

    return core::Result<void>::ok();
}

std::string RenderGraph::export_dot() const {
    std::ostringstream os;
    os << "digraph AetherRenderGraph {\n"
       << "  rankdir=LR;\n"
       << "  node [shape=box, style=rounded];\n";
    for (const auto& cp : compiled_plan_.ordered_passes) {
        os << "  p" << cp.pass_id.index << " [label=\"" << cp.name << "\"];\n";
    }
    for (const auto& [from, to] : compiled_plan_.edges) {
        os << "  p" << from.index << " -> p" << to.index << ";\n";
    }
    os << "}\n";
    return os.str();
}

std::string RenderGraph::export_json() const {
    std::ostringstream os;
    os << "{\n  \"passes\": [\n";
    for (std::size_t i = 0; i < compiled_plan_.ordered_passes.size(); ++i) {
        const auto& cp = compiled_plan_.ordered_passes[i];
        os << "    {\"id\": " << cp.pass_id.index
           << ", \"name\": \"" << cp.name << "\""
           << ", \"pre_barriers\": " << cp.pre_barriers.size()
           << ", \"post_barriers\": " << cp.post_barriers.size() << "}"
           << (i + 1 < compiled_plan_.ordered_passes.size() ? "," : "") << "\n";
    }
    os << "  ],\n  \"lifetimes\": [\n";
    for (std::size_t i = 0; i < compiled_plan_.lifetimes.size(); ++i) {
        const auto& lt = compiled_plan_.lifetimes[i];
        os << "    {\"name\": \"" << lt.name << "\""
           << ", \"external\": " << (lt.external ? "true" : "false")
           << ", \"first_pass\": " << lt.first_pass_order
           << ", \"last_pass\": " << lt.last_pass_order << "}"
           << (i + 1 < compiled_plan_.lifetimes.size() ? "," : "") << "\n";
    }
    os << "  ]\n}\n";
    return os.str();
}

} // namespace aether::rendergraph
