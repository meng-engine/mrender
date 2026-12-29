module mrender.rhi.vulkan.api;

import std;
import vulkan;
import mcpplibs.os;
import mlibs.memory;
import mlibs.rhi;
import mlibs.trace;
import :memory;

namespace mrender::rhi::vulkan {

namespace {

using Stage2 = vk::PipelineStageFlagBits2;
using Access2 = vk::AccessFlagBits2;

std::unexpected<Error> refused(std::string_view what, vk::Result why) {
    const Errc code = why == vk::Result::eErrorDeviceLost                                                          ? Errc::device_lost
                      : why == vk::Result::eErrorOutOfDeviceMemory || why == vk::Result::eErrorOutOfHostMemory ? Errc::out_of_memory
                                                                                                                   : Errc::backend;
    return fail(code, std::format("{}: {}", what, vk::to_string(why)));
}
// Khronos' functions that take pointers answer a result; those that take none are called by `calls_`, for the others throw.
constexpr bool good(vk::Result result) { return result == vk::Result::eSuccess; }

// ── vocabulary ───────────────────────────────────────────────────────────

vk::Format format_of(Format format) {
    switch (format) {
        case Format::rgba8_unorm: return vk::Format::eR8G8B8A8Unorm;
        case Format::bgra8_unorm: return vk::Format::eB8G8R8A8Unorm;
        case Format::r8_unorm: return vk::Format::eR8Unorm;
        case Format::rgba16_float: return vk::Format::eR16G16B16A16Sfloat;
        case Format::r32_float: return vk::Format::eR32Sfloat;
        case Format::r32_uint: return vk::Format::eR32Uint;
        case Format::d32_float: return vk::Format::eD32Sfloat;
        case Format::d32_float_s8: return vk::Format::eD32SfloatS8Uint;
        case Format::bc7_unorm: return vk::Format::eBc7UnormBlock;
        case Format::bc7_srgb: return vk::Format::eBc7SrgbBlock;
        case Format::etc2_rgba8_unorm: return vk::Format::eEtc2R8G8B8A8UnormBlock;
        case Format::etc2_rgba8_srgb: return vk::Format::eEtc2R8G8B8A8SrgbBlock;
        case Format::astc_4x4_unorm: return vk::Format::eAstc4x4UnormBlock;
        case Format::astc_4x4_srgb: return vk::Format::eAstc4x4SrgbBlock;
    }
    return vk::Format::eUndefined;
}
vk::ImageAspectFlags aspects_of(Format format) {
    if (format == Format::d32_float_s8) return vk::ImageAspectFlagBits::eDepth | vk::ImageAspectFlagBits::eStencil;
    return is_depth(format) ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor;
}
vk::ImageAspectFlagBits read_aspect(Format format) { return is_depth(format) ? vk::ImageAspectFlagBits::eDepth : vk::ImageAspectFlagBits::eColor; }

vk::Format vertex_format(VertexFormat format) {
    switch (format) {
        case VertexFormat::float1: return vk::Format::eR32Sfloat;
        case VertexFormat::float2: return vk::Format::eR32G32Sfloat;
        case VertexFormat::float3: return vk::Format::eR32G32B32Sfloat;
        case VertexFormat::float4: return vk::Format::eR32G32B32A32Sfloat;
        case VertexFormat::ubyte4_norm: return vk::Format::eR8G8B8A8Unorm;
        case VertexFormat::uint1: return vk::Format::eR32Uint;
    }
    return vk::Format::eUndefined;
}
vk::BlendFactor blend_factor(BlendFactor factor) {
    switch (factor) {
        case BlendFactor::zero: return vk::BlendFactor::eZero;
        case BlendFactor::one: return vk::BlendFactor::eOne;
        case BlendFactor::src_color: return vk::BlendFactor::eSrcColor;
        case BlendFactor::one_minus_src_color: return vk::BlendFactor::eOneMinusSrcColor;
        case BlendFactor::dst_color: return vk::BlendFactor::eDstColor;
        case BlendFactor::one_minus_dst_color: return vk::BlendFactor::eOneMinusDstColor;
        case BlendFactor::src_alpha: return vk::BlendFactor::eSrcAlpha;
        case BlendFactor::one_minus_src_alpha: return vk::BlendFactor::eOneMinusSrcAlpha;
        case BlendFactor::dst_alpha: return vk::BlendFactor::eDstAlpha;
        case BlendFactor::one_minus_dst_alpha: return vk::BlendFactor::eOneMinusDstAlpha;
    }
    return vk::BlendFactor::eOne;
}
vk::BlendOp blend_op(BlendOp op) {
    switch (op) {
        case BlendOp::add: return vk::BlendOp::eAdd;
        case BlendOp::subtract: return vk::BlendOp::eSubtract;
        case BlendOp::reverse_subtract: return vk::BlendOp::eReverseSubtract;
        case BlendOp::min: return vk::BlendOp::eMin;
        case BlendOp::max: return vk::BlendOp::eMax;
    }
    return vk::BlendOp::eAdd;
}
vk::CompareOp compare_op(Compare compare) {
    switch (compare) {
        case Compare::never: return vk::CompareOp::eNever;
        case Compare::less: return vk::CompareOp::eLess;
        case Compare::equal: return vk::CompareOp::eEqual;
        case Compare::less_equal: return vk::CompareOp::eLessOrEqual;
        case Compare::greater: return vk::CompareOp::eGreater;
        case Compare::not_equal: return vk::CompareOp::eNotEqual;
        case Compare::greater_equal: return vk::CompareOp::eGreaterOrEqual;
        case Compare::always: return vk::CompareOp::eAlways;
    }
    return vk::CompareOp::eAlways;
}
vk::PrimitiveTopology topology_of(Topology topology) {
    switch (topology) {
        case Topology::triangle_list: return vk::PrimitiveTopology::eTriangleList;
        case Topology::triangle_strip: return vk::PrimitiveTopology::eTriangleStrip;
        case Topology::line_list: return vk::PrimitiveTopology::eLineList;
    }
    return vk::PrimitiveTopology::eTriangleList;
}
vk::Filter filter_of(Filter filter) { return filter == Filter::linear ? vk::Filter::eLinear : vk::Filter::eNearest; }
vk::SamplerAddressMode address_of(AddressMode mode) {
    switch (mode) {
        case AddressMode::clamp: return vk::SamplerAddressMode::eClampToEdge;
        case AddressMode::repeat: return vk::SamplerAddressMode::eRepeat;
        case AddressMode::mirror: return vk::SamplerAddressMode::eMirroredRepeat;
    }
    return vk::SamplerAddressMode::eClampToEdge;
}
vk::AttachmentLoadOp load_op(LoadOp op) {
    return op == LoadOp::clear ? vk::AttachmentLoadOp::eClear : op == LoadOp::load ? vk::AttachmentLoadOp::eLoad : vk::AttachmentLoadOp::eDontCare;
}
vk::SampleCountFlagBits samples_of(std::uint32_t samples) { return static_cast<vk::SampleCountFlagBits>(std::max(samples, 1u)); }

// ── what a texture or a buffer is used for, and what is waited for between two uses ──

enum class Use : std::uint8_t { nothing, read, written_by_compute, color, depth, copied_from, copied_to, shown, read_by_program };
struct How {
    vk::ImageLayout         layout = vk::ImageLayout::eUndefined;
    vk::PipelineStageFlags2 stages;
    vk::AccessFlags2        access;
    bool                    writes = false;
};
How how(Use use) {
    const vk::PipelineStageFlags2 shaders = Stage2::eVertexShader | Stage2::eFragmentShader | Stage2::eComputeShader;
    switch (use) {
        case Use::nothing: return {vk::ImageLayout::eUndefined, Stage2::eNone, {}, false};
        case Use::read:
            return {vk::ImageLayout::eShaderReadOnlyOptimal, shaders | Stage2::eVertexInput | Stage2::eDrawIndirect,
                    Access2::eShaderRead | Access2::eVertexAttributeRead | Access2::eIndexRead | Access2::eIndirectCommandRead, false};
        case Use::written_by_compute: return {vk::ImageLayout::eGeneral, Stage2::eComputeShader, Access2::eShaderRead | Access2::eShaderWrite, true};
        case Use::color: return {vk::ImageLayout::eColorAttachmentOptimal, Stage2::eColorAttachmentOutput, Access2::eColorAttachmentRead | Access2::eColorAttachmentWrite, true};
        case Use::depth:
            return {vk::ImageLayout::eDepthStencilAttachmentOptimal, Stage2::eEarlyFragmentTests | Stage2::eLateFragmentTests,
                    Access2::eDepthStencilAttachmentRead | Access2::eDepthStencilAttachmentWrite, true};
        case Use::copied_from: return {vk::ImageLayout::eTransferSrcOptimal, Stage2::eTransfer, Access2::eTransferRead, false};
        case Use::copied_to: return {vk::ImageLayout::eTransferDstOptimal, Stage2::eTransfer, Access2::eTransferWrite, true};
        case Use::shown: return {vk::ImageLayout::ePresentSrcKHR, Stage2::eNone, {}, false};
        case Use::read_by_program: return {vk::ImageLayout::eGeneral, Stage2::eHost, Access2::eHostRead, false};
    }
    return {};
}
// What a texture of vertex attributes and indices cannot be told of (an image is read by shaders alone).
constexpr vk::AccessFlags2 image_access(vk::AccessFlags2 access) {
    return access & ~(vk::AccessFlags2(Access2::eVertexAttributeRead) | Access2::eIndexRead | Access2::eIndirectCommandRead);
}

// The changes of use that the next work waits for, said at once.
struct Changes {
    std::vector<vk::ImageMemoryBarrier2> images;
    vk::MemoryBarrier2                   memory;
    bool                                 any_memory = false;

    void image(vk::Image image, vk::ImageAspectFlags aspects, Use from, Use to) {
        const How before = how(from), after = how(to);
        if (from == to && !before.writes) return;
        vk::ImageMemoryBarrier2 one;
        one.srcStageMask = before.stages;
        one.srcAccessMask = before.writes ? before.access : vk::AccessFlags2{};
        one.dstStageMask = after.stages;
        one.dstAccessMask = image_access(after.access);
        one.oldLayout = before.layout;
        one.newLayout = after.layout;
        one.srcQueueFamilyIndex = one.dstQueueFamilyIndex = vk::QueueFamilyIgnored;
        one.image = image;
        one.subresourceRange = vk::ImageSubresourceRange{aspects, 0, vk::RemainingMipLevels, 0, 1};
        images.push_back(one);
    }
    void buffer(Use from, Use to) {
        const How before = how(from), after = how(to);
        if (from == Use::nothing || (!before.writes && !after.writes)) return;
        memory.srcStageMask |= before.stages;
        if (before.writes) memory.srcAccessMask |= before.access;
        memory.dstStageMask |= after.stages;
        memory.dstAccessMask |= after.access;
        any_memory = true;
    }
    void say(vk::CommandBuffer commands, const Calls& calls) {
        if (images.empty() && !any_memory) return;
        vk::DependencyInfo info;
        info.imageMemoryBarrierCount = static_cast<std::uint32_t>(images.size());
        info.pImageMemoryBarriers = images.data();
        info.memoryBarrierCount = any_memory ? 1 : 0;
        info.pMemoryBarriers = &memory;
        commands.pipelineBarrier2(&info, calls);
        images.clear(), memory = vk::MemoryBarrier2{}, any_memory = false;
    }
};

// ── a device's pieces ────────────────────────────────────────────────────

constexpr std::uint32_t uniform_most = 4096;  // bytes of one, as the other backends of Vulkan have it
constexpr std::uint32_t slots_most = 16;      // of a kind in a stage

struct BufferSlot {
    vk::Buffer buffer;
    Piece      piece;
    BufferDesc desc;
    Use        used = Use::nothing;
};
struct TextureSlot {
    vk::Image     image;
    vk::ImageView view;  // what a pass writes and a shader reads: every level, of a depth its depth alone
    vk::ImageView attached;  // … as an attachment, with its stencil; the same where there is none
    Piece         piece;
    TextureDesc   desc;
    Use           used = Use::nothing;
};
// How shaders of these counts find what is bound: descriptor sets by SDL_GPU's convention, which the shaders are compiled
// to. A stage's sampled textures, storage textures and storage buffers in one set, its uniforms in the next.
struct Layout {
    std::array<vk::DescriptorSetLayout, 4> sets{};
    std::uint32_t                          count = 0;
    vk::PipelineLayout                     whole;
    Counts                                 first, second;  // a graphics pipeline's stages; a compute pipeline's alone
};
struct GraphicsMade {
    vk::Pipeline  pipeline;
    const Layout* layout = nullptr;
};
struct GraphicsSlot {
    Alike<GraphicsMade>::Entry made;
    GraphicsPipelineInfo       info;
};
struct ComputeSlot {
    Alike<GraphicsMade>::Entry made;
    ComputePipelineInfo        info;
};

struct Bytes {  // a buffer the program reaches
    vk::Buffer    buffer;
    Piece         piece;
    std::uint32_t size = 0;
};
struct Chunk : Bytes {
    std::uint32_t used = 0;
};
// The work of one submission and what it needs until it is done; then another's.
struct Work {
    vk::CommandPool                 pool;
    vk::CommandBuffer               commands;
    std::vector<vk::DescriptorPool> sets;
    std::size_t                     set_pool = 0;
    std::vector<Chunk>              chunks;  // uploads and uniforms
    std::size_t                     chunk = 0;
    std::uint64_t                   number = 0;
};
struct Reach {
    vk::Buffer    buffer;
    std::uint32_t offset = 0;
    std::byte*    at = nullptr;
};

// What a stage has bound, as a list says it, and which of it no set says yet.
struct Bound {
    std::array<vk::DescriptorImageInfo, slots_most> samplers{};
    std::array<vk::DescriptorImageInfo, slots_most> textures{};
    std::array<vk::DescriptorBufferInfo, slots_most> buffers{};
    std::array<Reach, slots_most>                   uniforms{};
    bool                                            resources = true, pushed = true;
    vk::DescriptorSet                               uniform_set;  // of the buffers in `uniform_of`
    std::array<vk::Buffer, slots_most>              uniform_of{};
    const Layout*                                   layout = nullptr;
};

bool software_card(vk::PhysicalDeviceType type) { return type == vk::PhysicalDeviceType::eCpu; }

class VulkanDevice;
// The devices this module made and that live: `claim` takes only one of them (no RTTI to ask a Device's kind).
std::mutex                 made_mutex;
std::vector<VulkanDevice*> made_devices;

class VulkanDevice final : public Tables<BufferSlot, TextureSlot, vk::Sampler, GraphicsSlot, ComputeSlot> {
public:
    VulkanDevice(mcpplibs::os::library::handle library, Calls calls) : library_(std::move(library)), calls_(std::move(calls)) {
        const std::scoped_lock lock(made_mutex);
        made_devices.push_back(this);
    }
    ~VulkanDevice() override;

    Result<void> open(const Options& options);
    Result<void> claim(Window window);

    const Caps& caps() const noexcept override { return caps_; }

    void destroy(Buffer b) noexcept override {
        if (auto* s = buffers_.get(b)) leave([this, gone = *s] { device_.destroyBuffer(gone.buffer, nullptr, calls_), memory_->give(gone.piece); }), buffers_.erase(b);
    }
    void destroy(Texture t) noexcept override {
        if (auto* s = textures_.get(t)) leave([this, gone = *s] { let_go(gone); }), textures_.erase(t);
    }
    void destroy(Sampler s) noexcept override {
        if (auto* one = samplers_.get(s)) leave([this, gone = *one] { device_.destroySampler(gone, nullptr, calls_); }), samplers_.erase(s);
    }
    void destroy(GraphicsPipeline p) noexcept override {
        if (auto* s = graphics_.get(p)) graphics_made_.leave(s->made, [&](const GraphicsMade& one) { leave_pipeline(one); }), graphics_.erase(p);
    }
    void destroy(ComputePipeline p) noexcept override {
        if (auto* s = compute_.get(p)) compute_made_.leave(s->made, [&](const GraphicsMade& one) { leave_pipeline(one); }), compute_.erase(p);
    }
    Result<void> wait(Submission s) override { return reached(std::min(s.id, last_)); }
    Result<void> wait_idle() override { return reached(last_); }
    Result<bool> finished(Submission s) override {
        const auto done = done_by_now();
        if (!done) return std::unexpected(done.error());
        return *done >= std::min(s.id, last_);
    }

protected:
    Result<Buffer>           make(const BufferDesc& d) override;
    Result<Texture>          make(const TextureDesc& d) override;
    Result<Sampler>          make(const SamplerDesc& d) override;
    Result<GraphicsPipeline> make(const GraphicsPipelineDesc& d) override;
    Result<ComputePipeline>  make(const ComputePipelineDesc& d) override;
    Result<Submission>       run(const CommandList& list) override;
    Result<void>             fetch(Texture t, Region region, std::span<std::byte> out) override;
    Result<void>             fetch(Buffer b, std::uint32_t offset, std::span<std::byte> out) override;
    Result<Reading>          begin_fetch(Texture t, Region region, std::uint32_t bytes) override;
    Result<bool>             end_fetch(Reading r, std::span<std::byte> out) override;
    Result<bool>             show(Texture frame) override;

private:
    // ── time: one semaphore counts the submissions ──
    Result<std::uint64_t> done_by_now() {
        std::uint64_t now = 0;
        if (const auto result = device_.getSemaphoreCounterValue(clock_, &now, calls_); !good(result)) return refused("asking how far the card is", result);
        return now;
    }
    Result<void> reached(std::uint64_t number) {
        if (number == 0) return {};
        vk::SemaphoreWaitInfo info;
        info.semaphoreCount = 1;
        info.pSemaphores = &clock_;
        info.pValues = &number;
        if (const auto result = device_.waitSemaphores(&info, std::numeric_limits<std::uint64_t>::max(), calls_); !good(result)) return refused("waiting for the card", result);
        return {};
    }
    // Done once the card is through with every submission so far.
    void leave(std::function<void()> end) {
        if (going_.size() >= 256) tidy();
        going_.emplace_back(last_, std::move(end));
    }
    void tidy() {
        const auto done = done_by_now();
        if (!done) return;
        while (!going_.empty() && going_.front().first <= *done) going_.front().second(), going_.pop_front();
        while (!under_way_.empty() && under_way_.front()->number <= *done) idle_.push_back(std::move(under_way_.front())), under_way_.pop_front();
    }
    void let_go(const TextureSlot& gone) {
        device_.destroyImageView(gone.view, nullptr, calls_);
        if (gone.attached != gone.view) device_.destroyImageView(gone.attached, nullptr, calls_);
        device_.destroyImage(gone.image, nullptr, calls_);
        memory_->give(gone.piece);
    }
    void leave_pipeline(const GraphicsMade& one) {
        leave([this, gone = one.pipeline] { device_.destroyPipeline(gone, nullptr, calls_); });
    }

    // ── a submission's work ──
    Result<Work*> begin();
    Result<std::uint64_t> submit(Work& work, vk::Semaphore waits = {}, vk::Semaphore tells = {});
    Result<Bytes> bytes(std::uint32_t size, vk::BufferUsageFlags usage, Memory::For what);
    void          let_go(const Bytes& gone) { device_.destroyBuffer(gone.buffer, nullptr, calls_), memory_->give(gone.piece); }
    // `size` bytes the program writes and this work reads, a uniform's room after them.
    Result<Reach> room(Work& work, std::uint32_t size, std::uint32_t alignment);
    Result<vk::DescriptorSet> set(Work& work, vk::DescriptorSetLayout layout);

    Result<const Layout*> layout(bool compute, const Counts& first, const Counts& second);
    Result<vk::ShaderModule> module_of(const ShaderDesc& shader);
    static const ShaderCode* pick(const ShaderDesc& shader) { return shader.code_for(ShaderFormat::spirv); }

    void use(Changes& changes, TextureSlot& texture, Use now) { changes.image(texture.image, aspects_of(texture.desc.format), texture.used, now), texture.used = now; }
    void use(Changes& changes, BufferSlot& buffer, Use now) { changes.buffer(buffer.used, now), buffer.used = now; }

    Result<void> says(Work& work, vk::PipelineBindPoint point, const Layout& layout, std::uint32_t first_set, const Counts& counts, Bound& bound, std::uint32_t uniform_set);

    Result<void> make_swapchain();
    void         drop_swapchain();

    mcpplibs::os::library::handle library_;
    Calls                         calls_;
    Caps                          caps_;
    vk::Instance                  instance_;
    vk::PhysicalDevice            card_;
    vk::Device                    device_;
    vk::Queue                     queue_;
    std::uint32_t                 family_ = 0, uniform_step_ = 256;
    bool                          clamps_depth_ = false;
    std::optional<Memory>         memory_;
    vk::Semaphore                 clock_;
    vk::PipelineCache             cache_;
    std::uint64_t                 last_ = 0;  // submitted

    PipelineKeys                                              keys_;
    Alike<GraphicsMade>                                       graphics_made_, compute_made_;
    std::list<Layout>                                         layouts_;

    std::deque<std::pair<std::uint64_t, std::function<void()>>> going_;
    std::deque<std::unique_ptr<Work>>                                     under_way_;
    std::vector<std::unique_ptr<Work>>                                    idle_;

    struct Coming {
        std::uint64_t id = 0, number = 0;
        Bytes         room;
        std::uint32_t bytes = 0;
    };
    std::vector<Coming> coming_;
    std::vector<Bytes>  rooms_;  // those read, for the next
    std::uint64_t       next_reading_ = 1;

    // The window, and the pictures it takes in turn.
    std::optional<Window>      window_;
    vk::SurfaceKHR             surface_;
    vk::SwapchainKHR           swapchain_;
    vk::Extent2D               extent_;
    std::vector<vk::Image>     pictures_;
    std::vector<vk::Semaphore> drawn_;       // a picture's: it may be shown
    std::vector<vk::Semaphore> free_ready_;  // to be told that a picture is there to be drawn
};

VulkanDevice::~VulkanDevice() {
    {
        const std::scoped_lock lock(made_mutex);
        std::erase(made_devices, this);
    }
    if (device_) {
        (void)calls_.vkDeviceWaitIdle(device_);
        for (auto& [number, end] : going_) end();
        going_.clear();
        drop_swapchain();
        for (const vk::Semaphore one : free_ready_) device_.destroySemaphore(one, nullptr, calls_);
        buffers_.for_each([&](Buffer, BufferSlot& s) { device_.destroyBuffer(s.buffer, nullptr, calls_), memory_->give(s.piece); });
        textures_.for_each([&](Texture, TextureSlot& s) { let_go(s); });
        samplers_.for_each([&](Sampler, vk::Sampler& s) { device_.destroySampler(s, nullptr, calls_); });
        const auto pipeline = [&](const GraphicsMade& one) { device_.destroyPipeline(one.pipeline, nullptr, calls_); };
        graphics_made_.release_all(pipeline), compute_made_.release_all(pipeline);
        for (const Layout& one : layouts_) {
            device_.destroyPipelineLayout(one.whole, nullptr, calls_);
            for (std::uint32_t n = 0; n < one.count; ++n) device_.destroyDescriptorSetLayout(one.sets[n], nullptr, calls_);
        }
        for (const Coming& one : coming_) let_go(one.room);
        for (const Bytes& one : rooms_) let_go(one);
        for (auto& one : under_way_) idle_.push_back(std::move(one));
        for (const auto& work : idle_) {
            for (const Chunk& chunk : work->chunks) let_go(chunk);
            for (const vk::DescriptorPool one : work->sets) device_.destroyDescriptorPool(one, nullptr, calls_);
            device_.destroyCommandPool(work->pool, nullptr, calls_);
        }
        device_.destroySemaphore(clock_, nullptr, calls_);
        device_.destroyPipelineCache(cache_, nullptr, calls_);
        if (memory_) memory_->release_all();
        device_.destroy(nullptr, calls_);
    }
    if (instance_) {
        if (surface_) instance_.destroySurfaceKHR(surface_, nullptr, calls_);
        instance_.destroy(nullptr, calls_);
    }
}

Result<void> VulkanDevice::open(const Options& options) {
    std::uint32_t version = 0;
    if (!calls_.vkEnumerateInstanceVersion || !good(vk::enumerateInstanceVersion(&version, calls_)) || version < vk::ApiVersion13)
        return fail(Errc::unsupported, "Vulkan here is older than 1.3");
    // The instance: what the window's surface needs, and what lets a driver that is not whole be seen (macOS's).
    std::vector<vk::ExtensionProperties> has;
    std::uint32_t                        count = 0;
    if (good(vk::enumerateInstanceExtensionProperties(nullptr, &count, static_cast<vk::ExtensionProperties*>(nullptr), calls_))) {
        has.resize(count);
        (void)vk::enumerateInstanceExtensionProperties(nullptr, &count, has.data(), calls_);
        has.resize(count);
    }
    const auto offered = [](const std::vector<vk::ExtensionProperties>& all, std::string_view name) {
        return std::ranges::any_of(all, [&](const vk::ExtensionProperties& one) { return std::string_view(one.extensionName.data()) == name; });
    };
    constexpr const char *portable = "VK_KHR_portability_enumeration", *subset = "VK_KHR_portability_subset", *swaps = "VK_KHR_swapchain";
    std::vector<const char*> asked;
    vk::InstanceCreateInfo   instance;
    if (offered(has, portable)) asked.push_back(portable), instance.flags = vk::InstanceCreateFlagBits::eEnumeratePortabilityKHR;
    if (options.shows) {
        asked.push_back("VK_KHR_surface");
        for (const std::string& one : options.extensions) asked.push_back(one.c_str());
    }
    vk::ApplicationInfo program;
    program.pApplicationName = program.pEngineName = "mrender";
    program.apiVersion = vk::ApiVersion13;
    instance.pApplicationInfo = &program;
    instance.enabledExtensionCount = static_cast<std::uint32_t>(asked.size());
    instance.ppEnabledExtensionNames = asked.data();
    if (const auto result = vk::createInstance(&instance, nullptr, &instance_, calls_); !good(result))
        return fail(Errc::unsupported, std::format("no Vulkan here: {}", vk::to_string(result)));
    calls_.init(instance_);

    // The card: one that has what is asked, the best of them.
    if (!good(instance_.enumeratePhysicalDevices(&count, static_cast<vk::PhysicalDevice*>(nullptr), calls_)) || count == 0) return fail(Errc::unsupported, "no card is there");
    std::vector<vk::PhysicalDevice> cards(count);
    (void)instance_.enumeratePhysicalDevices(&count, cards.data(), calls_);
    cards.resize(count);
    int         best = -1;
    std::string why = "no card is there";
    for (const vk::PhysicalDevice card : cards) {
        vk::PhysicalDeviceProperties about;
        card.getProperties(&about, calls_);
        const std::string name(about.deviceName.data());
        if (!name.contains(options.card)) continue;
        if (about.apiVersion < vk::ApiVersion13) {
            why = std::format("{} has Vulkan {}.{}; 1.3 is needed", name, vk::apiVersionMajor(about.apiVersion), vk::apiVersionMinor(about.apiVersion));
            continue;
        }
        vk::PhysicalDeviceVulkan13Features newer;
        vk::PhysicalDeviceVulkan12Features later;
        later.pNext = &newer;
        vk::PhysicalDeviceFeatures2 features;
        features.pNext = &later;
        card.getFeatures2(&features, calls_);
        if (!newer.dynamicRendering || !newer.synchronization2 || !later.timelineSemaphore) {
            why = std::format("{} has not what is asked: rendering without pass objects, barriers by use, a semaphore that counts", name);
            continue;
        }
        std::uint32_t families = 0;
        card.getQueueFamilyProperties(&families, static_cast<vk::QueueFamilyProperties*>(nullptr), calls_);
        std::vector<vk::QueueFamilyProperties> queues(families);
        card.getQueueFamilyProperties(&families, queues.data(), calls_);
        std::optional<std::uint32_t> family;
        for (std::uint32_t n = 0; n < families && !family; ++n) {
            constexpr auto both = vk::QueueFlagBits::eGraphics | vk::QueueFlagBits::eCompute;
            if ((queues[n].queueFlags & both) != both) continue;
            family = n;
        }
        if (!family) {
            why = std::format("{} has no queue that draws", name);
            continue;
        }
        const auto worth = [&](vk::PhysicalDeviceType type) {
            switch (type) {
                case vk::PhysicalDeviceType::eDiscreteGpu: return options.prefer_low_power ? 3 : 4;
                case vk::PhysicalDeviceType::eIntegratedGpu: return options.prefer_low_power ? 4 : 3;
                case vk::PhysicalDeviceType::eVirtualGpu: return 2;
                case vk::PhysicalDeviceType::eCpu: return 0;
                default: return 1;
            }
        }(about.deviceType);
        if (worth <= best) continue;
        best = worth, card_ = card, family_ = *family;
    }
    if (!card_) return fail(Errc::unsupported, why);

    vk::PhysicalDeviceProperties about;
    card_.getProperties(&about, calls_);
    vk::PhysicalDeviceFeatures can;
    card_.getFeatures(&can, calls_);
    vk::PhysicalDeviceVulkan13Features newer;
    newer.dynamicRendering = newer.synchronization2 = true;
    vk::PhysicalDeviceVulkan12Features later;
    later.timelineSemaphore = true;
    later.pNext = &newer;
    vk::PhysicalDeviceFeatures2 wanted;
    wanted.pNext = &later;
    // The shaders ask which draw they are of, where the card says it.
    vk::PhysicalDeviceVulkan11Features earlier;
    vk::PhysicalDeviceFeatures2        asks;
    asks.pNext = &earlier;
    card_.getFeatures2(&asks, calls_);
    vk::PhysicalDeviceVulkan11Features draws;
    draws.shaderDrawParameters = earlier.shaderDrawParameters;
    newer.pNext = &draws;
    wanted.features.independentBlend = can.independentBlend;
    wanted.features.depthClamp = clamps_depth_ = can.depthClamp;
    wanted.features.textureCompressionBC = can.textureCompressionBC;
    wanted.features.textureCompressionETC2 = can.textureCompressionETC2;
    wanted.features.textureCompressionASTC_LDR = can.textureCompressionASTC_LDR;
    // What the shaders of other uses take where the card has it: storage reached from every stage, by a number that varies.
    wanted.features.fragmentStoresAndAtomics = can.fragmentStoresAndAtomics;
    wanted.features.vertexPipelineStoresAndAtomics = can.vertexPipelineStoresAndAtomics;
    wanted.features.shaderStorageImageWriteWithoutFormat = can.shaderStorageImageWriteWithoutFormat;
    wanted.features.shaderStorageImageReadWithoutFormat = can.shaderStorageImageReadWithoutFormat;

    std::uint32_t extensions = 0;
    std::vector<vk::ExtensionProperties> offers;
    if (good(card_.enumerateDeviceExtensionProperties(nullptr, &extensions, static_cast<vk::ExtensionProperties*>(nullptr), calls_))) {
        offers.resize(extensions);
        (void)card_.enumerateDeviceExtensionProperties(nullptr, &extensions, offers.data(), calls_);
        offers.resize(extensions);
    }
    std::vector<const char*> needs;
    if (options.shows) {
        if (!offered(offers, swaps)) return fail(Errc::unsupported, std::format("{} shows nothing in a window", about.deviceName.data()));
        needs.push_back(swaps);
    }
    if (offered(offers, subset)) needs.push_back(subset);  // asked wherever it is there, by its own rule
    const float               first = 1.0f;
    vk::DeviceQueueCreateInfo queue;
    queue.queueFamilyIndex = family_;
    queue.queueCount = 1;
    queue.pQueuePriorities = &first;
    vk::DeviceCreateInfo device;
    device.pNext = &wanted;
    device.queueCreateInfoCount = 1;
    device.pQueueCreateInfos = &queue;
    device.enabledExtensionCount = static_cast<std::uint32_t>(needs.size());
    device.ppEnabledExtensionNames = needs.data();
    if (const auto result = card_.createDevice(&device, nullptr, &device_, calls_); !good(result))
        return fail(Errc::unsupported, std::format("{}: {}", about.deviceName.data(), vk::to_string(result)));
    calls_.init(device_);
    device_.getQueue(family_, 0, &queue_, calls_);
    memory_.emplace(calls_, card_, device_);

    vk::SemaphoreTypeCreateInfo counts;
    counts.semaphoreType = vk::SemaphoreType::eTimeline;
    vk::SemaphoreCreateInfo clock;
    clock.pNext = &counts;
    if (const auto result = device_.createSemaphore(&clock, nullptr, &clock_, calls_); !good(result)) return refused("making the card's clock", result);
    const vk::PipelineCacheCreateInfo cache;
    if (const auto result = device_.createPipelineCache(&cache, nullptr, &cache_, calls_); !good(result)) return refused("making a pipeline cache", result);

    const auto& limits = about.limits;
    uniform_step_ = static_cast<std::uint32_t>(std::max<vk::DeviceSize>(limits.minUniformBufferOffsetAlignment, 16));
    caps_.backend = Backend::vulkan;
    caps_.device = std::string(about.deviceName.data());
    caps_.formats = formats({ShaderFormat::spirv});
    caps_.software = software_card(about.deviceType);
    caps_.compute = true;
    caps_.max_texture_size = std::min(limits.maxImageDimension2D, 8192u);  // what every backend says, so that a picture does not depend on it
    caps_.subpixel_bits = limits.subPixelPrecisionBits;
    caps_.max_color_targets = std::min(limits.maxColorAttachments, max_color_targets);
    caps_.independent_blend = can.independentBlend;
    const auto counted = limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts;
    for (const std::uint32_t samples : {8u, 4u, 2u})
        if (counted & samples_of(samples)) {
            caps_.max_samples = samples;
            break;
        }
    const auto allows = [&](Format format, vk::FormatFeatureFlags use) {
        vk::FormatProperties of;
        card_.getFormatProperties(format_of(format), &of, calls_);
        return (of.optimalTilingFeatures & use) == use;
    };
    caps_.depth = allows(Format::d32_float, vk::FormatFeatureFlagBits::eDepthStencilAttachment) && allows(Format::d32_float_s8, vk::FormatFeatureFlagBits::eDepthStencilAttachment);
    const auto sampled = [&](Format plain, Format colours) { return allows(plain, vk::FormatFeatureFlagBits::eSampledImage) && allows(colours, vk::FormatFeatureFlagBits::eSampledImage); };
    caps_.bc7 = can.textureCompressionBC && sampled(Format::bc7_unorm, Format::bc7_srgb);
    caps_.etc2 = can.textureCompressionETC2 && sampled(Format::etc2_rgba8_unorm, Format::etc2_rgba8_srgb);
    caps_.astc = can.textureCompressionASTC_LDR && sampled(Format::astc_4x4_unorm, Format::astc_4x4_srgb);
    return {};
}

Result<void> VulkanDevice::claim(Window window) {
    const mlibs::trace::Span span("device.claim", "rhi");
    if (surface_) {
        (void)calls_.vkDeviceWaitIdle(device_);
        drop_swapchain();
        instance_.destroySurfaceKHR(surface_, nullptr, calls_);
        surface_ = vk::SurfaceKHR{}, window_.reset();
    }
    if (!calls_.vkCreateSwapchainKHR) return fail(Errc::unsupported, "the device was not made for a window (Options::shows)");
    const auto made = window.surface ? window.surface(static_cast<vk::Instance::CType>(instance_)) : std::uint64_t{0};
    if (made == 0) return fail(Errc::unsupported, "the window has no surface for Vulkan");
    surface_ = std::bit_cast<vk::SurfaceKHR>(made);
    vk::Bool32 shows = false;
    if (const vk::Result said = card_.getSurfaceSupportKHR(family_, surface_, &shows, calls_); !good(said) || !shows) {
        instance_.destroySurfaceKHR(surface_, nullptr, calls_), surface_ = vk::SurfaceKHR{};
        return fail(Errc::unsupported, std::format("{} does not show in this window{}", caps_.device, good(said) ? std::string() : std::format(": {}", vk::to_string(said))));
    }
    window_ = std::move(window);
    return {};
}

// ── things made ──────────────────────────────────────────────────────────

Result<Bytes> VulkanDevice::bytes(std::uint32_t size, vk::BufferUsageFlags usage, Memory::For what) {
    vk::BufferCreateInfo info;
    info.size = size;
    info.usage = usage;
    Bytes made{.size = size};
    if (const auto result = device_.createBuffer(&info, nullptr, &made.buffer, calls_); !good(result)) return refused("making a buffer", result);
    vk::MemoryRequirements needs;
    device_.getBufferMemoryRequirements(made.buffer, &needs, calls_);
    auto result = memory_->take(needs, what, made.piece);
    if (good(result)) result = static_cast<vk::Result>(calls_.vkBindBufferMemory(device_, made.buffer, made.piece.memory, made.piece.offset));
    if (!good(result)) {
        let_go(made);
        return refused(std::format("{} bytes of memory", size), result);
    }
    return made;
}

Result<Buffer> VulkanDevice::make(const BufferDesc& d) {
    vk::BufferUsageFlags usage = vk::BufferUsageFlagBits::eTransferDst | vk::BufferUsageFlagBits::eTransferSrc;
    if (has(d.usage, BufferUsage::vertex)) usage |= vk::BufferUsageFlagBits::eVertexBuffer;
    if (has(d.usage, BufferUsage::index)) usage |= vk::BufferUsageFlagBits::eIndexBuffer;
    if (has(d.usage, BufferUsage::indirect)) usage |= vk::BufferUsageFlagBits::eIndirectBuffer;
    if (has(d.usage, BufferUsage::storage_read) || has(d.usage, BufferUsage::compute_read) || has(d.usage, BufferUsage::compute_write)) usage |= vk::BufferUsageFlagBits::eStorageBuffer;
    auto made = bytes(d.size, usage, Memory::card_buffer);
    if (!made) return std::unexpected(made.error());
    return buffers_.insert(BufferSlot{made->buffer, made->piece, {d.size, d.usage, {}}});
}

Result<Texture> VulkanDevice::make(const TextureDesc& d) {
    vk::ImageCreateInfo info;
    info.imageType = vk::ImageType::e2D;
    info.format = format_of(d.format);
    info.extent = vk::Extent3D{d.width, d.height, 1};
    info.mipLevels = d.levels;
    info.arrayLayers = 1;
    info.samples = samples_of(d.samples);
    info.usage = vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc;
    if (has(d.usage, TextureUsage::sampled) || has(d.usage, TextureUsage::storage_read) || has(d.usage, TextureUsage::compute_read)) info.usage |= vk::ImageUsageFlagBits::eSampled;
    if (has(d.usage, TextureUsage::compute_write)) info.usage |= vk::ImageUsageFlagBits::eStorage;
    if (has(d.usage, TextureUsage::color_target)) info.usage |= vk::ImageUsageFlagBits::eColorAttachment;
    if (has(d.usage, TextureUsage::depth_target)) info.usage |= vk::ImageUsageFlagBits::eDepthStencilAttachment;
    vk::ImageFormatProperties limits;
    if (!good(card_.getImageFormatProperties(info.format, info.imageType, info.tiling, info.usage, info.flags, &limits, calls_)))
        return fail(Errc::unsupported, std::format("{} cannot make a {} texture for that use", caps_.device, name(d.format)));
    if (!(limits.sampleCounts & info.samples)) return fail(Errc::unsupported, std::format("{} cannot make a {} texture of {} samples", caps_.device, name(d.format), d.samples));

    TextureSlot made{.desc = {d.format, d.width, d.height, d.usage, {}, d.samples, d.levels}};
    if (const auto result = device_.createImage(&info, nullptr, &made.image, calls_); !good(result)) return refused("making a texture", result);
    vk::MemoryRequirements needs;
    device_.getImageMemoryRequirements(made.image, &needs, calls_);
    auto result = memory_->take(needs, Memory::card_image, made.piece);
    if (good(result)) result = static_cast<vk::Result>(calls_.vkBindImageMemory(device_, made.image, made.piece.memory, made.piece.offset));
    const auto view = [&](vk::ImageAspectFlags aspects, vk::ImageView& out) {
        vk::ImageViewCreateInfo of;
        of.image = made.image;
        of.viewType = vk::ImageViewType::e2D;
        of.format = info.format;
        of.subresourceRange = vk::ImageSubresourceRange{aspects, 0, d.levels, 0, 1};
        return device_.createImageView(&of, nullptr, &out, calls_);
    };
    if (good(result)) result = view(read_aspect(d.format), made.view);
    made.attached = made.view;
    if (good(result) && d.format == Format::d32_float_s8) result = view(aspects_of(d.format), made.attached);
    if (!good(result)) {
        let_go(made);
        return refused(std::format("a texture of {} × {}", d.width, d.height), result);
    }
    return textures_.insert(made);
}

Result<Sampler> VulkanDevice::make(const SamplerDesc& d) {
    vk::SamplerCreateInfo info;
    info.minFilter = filter_of(d.min);
    info.magFilter = filter_of(d.mag);
    info.mipmapMode = d.between == Filter::linear ? vk::SamplerMipmapMode::eLinear : vk::SamplerMipmapMode::eNearest;
    info.addressModeU = address_of(d.u);
    info.addressModeV = address_of(d.v);
    info.addressModeW = vk::SamplerAddressMode::eClampToEdge;
    info.maxLod = 32;  // every level a texture has
    vk::Sampler made;
    if (const auto result = device_.createSampler(&info, nullptr, &made, calls_); !good(result)) return refused("making a sampler", result);
    return samplers_.insert(made);
}

Result<const Layout*> VulkanDevice::layout(bool compute, const Counts& first, const Counts& second) {
    for (const Layout& one : layouts_)
        if ((one.count == 3) == compute && one.first == first && one.second == second) return &one;
    Layout made{.first = first, .second = second};
    using Kind = vk::DescriptorType;
    const auto add = [&](vk::ShaderStageFlags stage, std::initializer_list<std::pair<Kind, std::uint32_t>> kinds) -> vk::Result {
        std::vector<vk::DescriptorSetLayoutBinding> bindings;
        for (const auto& [kind, count] : kinds)
            for (std::uint32_t n = 0; n < count; ++n) bindings.emplace_back(static_cast<std::uint32_t>(bindings.size()), kind, 1, stage);
        vk::DescriptorSetLayoutCreateInfo info;
        info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        info.pBindings = bindings.data();
        const auto result = device_.createDescriptorSetLayout(&info, nullptr, &made.sets[made.count], calls_);
        if (good(result)) ++made.count;
        return result;
    };
    // A texture a shader reads whole is said as a sampled one: that is what the shaders' code has it as.
    auto result = vk::Result::eSuccess;
    const auto stage = [&](vk::ShaderStageFlags at, const Counts& of) {
        if (good(result)) result = add(at, {{Kind::eCombinedImageSampler, of.samplers}, {Kind::eSampledImage, of.storage_textures}, {Kind::eStorageBuffer, of.storage_buffers}});
        if (good(result) && compute) result = add(at, {{Kind::eStorageImage, of.rw_storage_textures}, {Kind::eStorageBuffer, of.rw_storage_buffers}});
        if (good(result)) result = add(at, {{Kind::eUniformBufferDynamic, of.uniform_buffers}});
    };
    if (compute) stage(vk::ShaderStageFlagBits::eCompute, first);
    else stage(vk::ShaderStageFlagBits::eVertex, first), stage(vk::ShaderStageFlagBits::eFragment, second);
    if (good(result)) {
        vk::PipelineLayoutCreateInfo info;
        info.setLayoutCount = made.count;
        info.pSetLayouts = made.sets.data();
        result = device_.createPipelineLayout(&info, nullptr, &made.whole, calls_);
    }
    if (!good(result)) {
        for (std::uint32_t n = 0; n < made.count; ++n) device_.destroyDescriptorSetLayout(made.sets[n], nullptr, calls_);
        return refused("making a pipeline's layout", result);
    }
    return &layouts_.emplace_back(made);
}

Result<vk::ShaderModule> VulkanDevice::module_of(const ShaderDesc& shader) {
    const ShaderCode* code = pick(shader);
    // Words, wherever the bytes begin.
    std::vector<std::uint32_t> words(code->bytes.size() / sizeof(std::uint32_t));
    std::memcpy(words.data(), code->bytes.data(), words.size() * sizeof(std::uint32_t));
    vk::ShaderModuleCreateInfo info;
    info.codeSize = words.size() * sizeof(std::uint32_t);
    info.pCode = words.data();
    vk::ShaderModule made;
    if (const auto result = device_.createShaderModule(&info, nullptr, &made, calls_); !good(result)) return refused(std::format("the shader `{}`", shader.entry), result);
    return made;
}

Result<GraphicsPipeline> VulkanDevice::make(const GraphicsPipelineDesc& d) {
    if (1 + d.more_targets.size() > caps_.max_color_targets)
        return fail(Errc::unsupported, std::format("a pipeline of {} colour targets; the device has {} a pass", 1 + d.more_targets.size(), caps_.max_color_targets));
    if (!caps_.independent_blend && std::ranges::any_of(d.more_targets, [&](const MoreTarget& more) { return !(more.blend == d.blend); }))
        return fail(Errc::unsupported, "the device blends every colour target of a pass alike");
    const ShaderCode *vertex_code = pick(*d.vertex), *fragment_code = pick(*d.fragment);
    for (const auto& [code, shader] : {std::pair{vertex_code, d.vertex}, std::pair{fragment_code, d.fragment}})
        if (!code) return fail(Errc::unsupported, std::format("`{}` has no code this device takes", shader->entry));
    const GraphicsPipelineInfo described = info_of(d);
    std::string                key = keys_.of(d, *vertex_code, *fragment_code);
    if (const auto alike = graphics_made_.take(key)) return graphics_.insert({*alike, described});
    const mlibs::trace::Span span("device.pipeline", "rhi");  // one made: what is taken from those made is not

    const auto found = layout(false, counts(*d.vertex), counts(*d.fragment));
    if (!found) return std::unexpected(found.error());
    const auto vertex = module_of(*d.vertex);
    if (!vertex) return std::unexpected(vertex.error());
    const auto fragment = module_of(*d.fragment);
    if (!fragment) {
        device_.destroyShaderModule(*vertex, nullptr, calls_);
        return std::unexpected(fragment.error());
    }
    const std::string                                vertex_entry(d.vertex->entry), fragment_entry(d.fragment->entry);
    std::array<vk::PipelineShaderStageCreateInfo, 2> stages;
    stages[0].stage = vk::ShaderStageFlagBits::eVertex, stages[0].module = *vertex, stages[0].pName = vertex_entry.c_str();
    stages[1].stage = vk::ShaderStageFlagBits::eFragment, stages[1].module = *fragment, stages[1].pName = fragment_entry.c_str();

    std::vector<vk::VertexInputBindingDescription>   buffers;
    std::vector<vk::VertexInputAttributeDescription> attributes;
    for (std::uint32_t slot = 0; slot < d.vertex_buffers.size(); ++slot) {
        const VertexBufferLayout& one = d.vertex_buffers[slot];
        buffers.emplace_back(slot, one.stride, one.per_instance ? vk::VertexInputRate::eInstance : vk::VertexInputRate::eVertex);
        for (const VertexAttribute& a : one.attributes) attributes.emplace_back(a.location, slot, vertex_format(a.format), a.offset);
    }
    vk::PipelineVertexInputStateCreateInfo input;
    input.vertexBindingDescriptionCount = static_cast<std::uint32_t>(buffers.size());
    input.pVertexBindingDescriptions = buffers.data();
    input.vertexAttributeDescriptionCount = static_cast<std::uint32_t>(attributes.size());
    input.pVertexAttributeDescriptions = attributes.data();
    vk::PipelineInputAssemblyStateCreateInfo assembly;
    assembly.topology = topology_of(d.topology);
    vk::PipelineViewportStateCreateInfo viewport;
    viewport.viewportCount = viewport.scissorCount = 1;
    vk::PipelineRasterizationStateCreateInfo raster;
    raster.depthClampEnable = clamps_depth_;  // as the other backends draw: what is beyond the ends of depth is at them
    raster.frontFace = vk::FrontFace::eCounterClockwise;
    raster.lineWidth = 1;
    vk::PipelineMultisampleStateCreateInfo multisample;
    multisample.rasterizationSamples = samples_of(d.samples);
    vk::PipelineDepthStencilStateCreateInfo depth;
    depth.depthTestEnable = d.depth.test;
    depth.depthWriteEnable = d.depth.write;
    depth.depthCompareOp = compare_op(d.depth.compare);
    std::array<vk::PipelineColorBlendAttachmentState, max_color_targets> blends;
    std::array<vk::Format, max_color_targets>                            targets{};
    const auto target = [&](std::uint32_t at, Format format, const Blend& blend) {
        targets[at] = format_of(format);
        auto& one = blends[at];
        one.blendEnable = blend.enabled;
        one.srcColorBlendFactor = blend_factor(blend.src_color), one.dstColorBlendFactor = blend_factor(blend.dst_color), one.colorBlendOp = blend_op(blend.color_op);
        one.srcAlphaBlendFactor = blend_factor(blend.src_alpha), one.dstAlphaBlendFactor = blend_factor(blend.dst_alpha), one.alphaBlendOp = blend_op(blend.alpha_op);
        one.colorWriteMask = vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG | vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA;
    };
    target(0, d.target, d.blend);
    for (std::uint32_t n = 0; n < d.more_targets.size(); ++n) target(n + 1, d.more_targets[n].format, d.more_targets[n].blend);
    vk::PipelineColorBlendStateCreateInfo blend;
    blend.attachmentCount = static_cast<std::uint32_t>(1 + d.more_targets.size());
    blend.pAttachments = blends.data();
    constexpr std::array               moves{vk::DynamicState::eViewport, vk::DynamicState::eScissor};
    vk::PipelineDynamicStateCreateInfo dynamic;
    dynamic.dynamicStateCount = static_cast<std::uint32_t>(moves.size());
    dynamic.pDynamicStates = moves.data();
    vk::PipelineRenderingCreateInfo rendering;
    rendering.colorAttachmentCount = blend.attachmentCount;
    rendering.pColorAttachmentFormats = targets.data();
    if (d.depth_target) {
        rendering.depthAttachmentFormat = format_of(*d.depth_target);
        if (*d.depth_target == Format::d32_float_s8) rendering.stencilAttachmentFormat = rendering.depthAttachmentFormat;
    }
    vk::GraphicsPipelineCreateInfo info;
    info.pNext = &rendering;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic;
    info.layout = (*found)->whole;
    GraphicsMade made{.layout = *found};
    const auto   result = device_.createGraphicsPipelines(cache_, 1, &info, nullptr, &made.pipeline, calls_);
    device_.destroyShaderModule(*vertex, nullptr, calls_);
    device_.destroyShaderModule(*fragment, nullptr, calls_);
    if (!good(result)) return refused(std::format("the pipeline {}", d.label.empty() ? d.fragment->entry : d.label), result);
    return graphics_.insert({graphics_made_.add(std::move(key), made), described});
}

Result<ComputePipeline> VulkanDevice::make(const ComputePipelineDesc& d) {
    const ShaderCode* code = pick(*d.shader);
    if (!code) return fail(Errc::unsupported, std::format("`{}` has no code this device takes", d.shader->entry));
    std::string key = keys_.of(d, *code);
    if (const auto alike = compute_made_.take(key)) return compute_.insert({*alike, {counts(*d.shader)}});
    const mlibs::trace::Span span("device.pipeline", "rhi");
    const auto               found = layout(true, counts(*d.shader), {});
    if (!found) return std::unexpected(found.error());
    const auto module = module_of(*d.shader);
    if (!module) return std::unexpected(module.error());
    const std::string             entry(d.shader->entry);
    vk::ComputePipelineCreateInfo info;
    info.stage.stage = vk::ShaderStageFlagBits::eCompute, info.stage.module = *module, info.stage.pName = entry.c_str();
    info.layout = (*found)->whole;
    GraphicsMade made{.layout = *found};
    const auto   result = device_.createComputePipelines(cache_, 1, &info, nullptr, &made.pipeline, calls_);
    device_.destroyShaderModule(*module, nullptr, calls_);
    if (!good(result)) return refused(std::format("the compute pipeline {}", d.shader->entry), result);
    return compute_.insert({compute_made_.add(std::move(key), made), {counts(*d.shader)}});
}

// ── a submission's work ──────────────────────────────────────────────────

Result<Work*> VulkanDevice::begin() {
    tidy();
    std::unique_ptr<Work> work;
    if (!idle_.empty()) {
        work = std::move(idle_.back()), idle_.pop_back();
        (void)calls_.vkResetCommandPool(device_, work->pool, 0);
        for (const vk::DescriptorPool one : work->sets) (void)calls_.vkResetDescriptorPool(device_, one, 0);
        work->set_pool = work->chunk = 0;
        for (Chunk& chunk : work->chunks) chunk.used = 0;
    } else {
        work = std::make_unique<Work>();
        vk::CommandPoolCreateInfo pool;
        pool.flags = vk::CommandPoolCreateFlagBits::eTransient;
        pool.queueFamilyIndex = family_;
        if (const auto result = device_.createCommandPool(&pool, nullptr, &work->pool, calls_); !good(result)) return refused("making a command pool", result);
        vk::CommandBufferAllocateInfo info;
        info.commandPool = work->pool;
        info.commandBufferCount = 1;
        if (const auto result = device_.allocateCommandBuffers(&info, &work->commands, calls_); !good(result)) {
            device_.destroyCommandPool(work->pool, nullptr, calls_);
            return refused("making a command buffer", result);
        }
    }
    vk::CommandBufferBeginInfo once;
    once.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit;
    if (const auto result = work->commands.begin(&once, calls_); !good(result)) return idle_.push_back(std::move(work)), refused("beginning a command buffer", result);
    under_way_.push_back(std::move(work));
    under_way_.back()->number = last_ + 1;
    return under_way_.back().get();
}

Result<std::uint64_t> VulkanDevice::submit(Work& work, vk::Semaphore waits, vk::Semaphore tells) {
    auto result = static_cast<vk::Result>(calls_.vkEndCommandBuffer(work.commands));
    if (good(result)) {
        vk::CommandBufferSubmitInfo commands;
        commands.commandBuffer = work.commands;
        vk::SemaphoreSubmitInfo                before;
        std::array<vk::SemaphoreSubmitInfo, 2> after;
        before.semaphore = waits, before.stageMask = Stage2::eAllCommands;
        after[0].semaphore = clock_, after[0].value = last_ + 1, after[0].stageMask = Stage2::eAllCommands;
        after[1].semaphore = tells, after[1].stageMask = Stage2::eAllCommands;
        vk::SubmitInfo2 info;
        info.commandBufferInfoCount = 1;
        info.pCommandBufferInfos = &commands;
        info.waitSemaphoreInfoCount = waits ? 1 : 0;
        info.pWaitSemaphoreInfos = &before;
        info.signalSemaphoreInfoCount = tells ? 2 : 1;
        info.pSignalSemaphoreInfos = after.data();
        result = queue_.submit2(1, &info, {}, calls_);
    }
    if (!good(result)) {
        idle_.push_back(std::move(under_way_.back())), under_way_.pop_back();
        return refused("submitting", result);
    }
    return ++last_;
}

Result<Reach> VulkanDevice::room(Work& work, std::uint32_t size, std::uint32_t alignment) {
    for (; work.chunk < work.chunks.size(); ++work.chunk) {
        Chunk&              chunk = work.chunks[work.chunk];
        const std::uint32_t at = (chunk.used + alignment - 1) / alignment * alignment;
        if (std::uint64_t{at} + size + uniform_most > chunk.size) continue;
        chunk.used = at + size;
        return Reach{chunk.buffer, at, chunk.piece.mapped + at};
    }
    constexpr std::uint32_t usual = 4u << 20;
    if (size > std::numeric_limits<std::uint32_t>::max() - uniform_most) return fail(Errc::out_of_memory, "an upload of four gigabytes");
    auto made = bytes(std::max(usual, size + uniform_most), vk::BufferUsageFlagBits::eTransferSrc | vk::BufferUsageFlagBits::eUniformBuffer, Memory::written);
    if (!made) return std::unexpected(made.error());
    work.chunks.push_back({*made, size});
    return Reach{made->buffer, 0, made->piece.mapped};
}

Result<vk::DescriptorSet> VulkanDevice::set(Work& work, vk::DescriptorSetLayout layout) {
    for (;; ++work.set_pool) {
        if (work.set_pool == work.sets.size()) {
            using Kind = vk::DescriptorType;
            constexpr std::uint32_t sets = 512;
            const std::array        sizes{vk::DescriptorPoolSize{Kind::eCombinedImageSampler, sets * 4}, vk::DescriptorPoolSize{Kind::eSampledImage, sets * 2},
                                   vk::DescriptorPoolSize{Kind::eStorageBuffer, sets * 4}, vk::DescriptorPoolSize{Kind::eStorageImage, sets},
                                   vk::DescriptorPoolSize{Kind::eUniformBufferDynamic, sets * 4}};
            vk::DescriptorPoolCreateInfo info;
            info.maxSets = sets;
            info.poolSizeCount = static_cast<std::uint32_t>(sizes.size());
            info.pPoolSizes = sizes.data();
            vk::DescriptorPool made;
            if (const auto result = device_.createDescriptorPool(&info, nullptr, &made, calls_); !good(result)) return refused("making room for descriptors", result);
            work.sets.push_back(made);
        }
        vk::DescriptorSetAllocateInfo info;
        info.descriptorPool = work.sets[work.set_pool];
        info.descriptorSetCount = 1;
        info.pSetLayouts = &layout;
        vk::DescriptorSet made;
        const auto        result = device_.allocateDescriptorSets(&info, &made, calls_);
        if (good(result)) return made;
        if (result != vk::Result::eErrorOutOfPoolMemory && result != vk::Result::eErrorFragmentedPool) return refused("a set of descriptors", result);
    }
}

// What a stage has bound, said to the card where it is not said yet: its resources in one set, its uniforms in another.
Result<void> VulkanDevice::says(Work& work, vk::PipelineBindPoint point, const Layout& layout, std::uint32_t first_set, const Counts& counts, Bound& bound, std::uint32_t uniform_set) {
    if (bound.layout != &layout) bound.resources = bound.pushed = true, bound.uniform_set = vk::DescriptorSet{}, bound.layout = &layout;
    using Kind = vk::DescriptorType;
    if (bound.resources && counts.samplers + counts.storage_textures + counts.storage_buffers > 0) {
        const auto made = set(work, layout.sets[first_set]);
        if (!made) return std::unexpected(made.error());
        std::array<vk::WriteDescriptorSet, slots_most * 3> writes;
        std::uint32_t                                      count = 0;
        const auto write = [&](Kind kind, const vk::DescriptorImageInfo* image, const vk::DescriptorBufferInfo* buffer) {
            auto& one = writes[count];
            one.dstSet = *made, one.dstBinding = count++, one.descriptorCount = 1, one.descriptorType = kind, one.pImageInfo = image, one.pBufferInfo = buffer;
        };
        for (std::uint32_t n = 0; n < counts.samplers; ++n) write(Kind::eCombinedImageSampler, &bound.samplers[n], nullptr);
        for (std::uint32_t n = 0; n < counts.storage_textures; ++n) write(Kind::eSampledImage, &bound.textures[n], nullptr);
        for (std::uint32_t n = 0; n < counts.storage_buffers; ++n) write(Kind::eStorageBuffer, nullptr, &bound.buffers[n]);
        device_.updateDescriptorSets(count, writes.data(), 0, nullptr, calls_);
        work.commands.bindDescriptorSets(point, layout.whole, first_set, 1, &*made, 0, nullptr, calls_);
    }
    bound.resources = false;
    if (bound.pushed && counts.uniform_buffers > 0) {
        std::array<std::uint32_t, slots_most> offsets{};
        bool                                  same = static_cast<bool>(bound.uniform_set);
        for (std::uint32_t n = 0; n < counts.uniform_buffers; ++n) {
            if (!bound.uniforms[n].buffer) {  // never pushed: nothing but zeros
                const auto zeros = room(work, uniform_most, uniform_step_);
                if (!zeros) return std::unexpected(zeros.error());
                std::memset(zeros->at, 0, uniform_most);
                bound.uniforms[n] = *zeros;
            }
            offsets[n] = bound.uniforms[n].offset;
            same = same && bound.uniform_of[n] == bound.uniforms[n].buffer;
        }
        if (!same) {
            const auto made = set(work, layout.sets[uniform_set]);
            if (!made) return std::unexpected(made.error());
            std::array<vk::DescriptorBufferInfo, slots_most> infos;
            std::array<vk::WriteDescriptorSet, slots_most>   writes;
            for (std::uint32_t n = 0; n < counts.uniform_buffers; ++n) {
                infos[n].buffer = bound.uniform_of[n] = bound.uniforms[n].buffer, infos[n].range = uniform_most;
                writes[n].dstSet = *made, writes[n].dstBinding = n, writes[n].descriptorCount = 1, writes[n].descriptorType = Kind::eUniformBufferDynamic, writes[n].pBufferInfo = &infos[n];
            }
            device_.updateDescriptorSets(counts.uniform_buffers, writes.data(), 0, nullptr, calls_);
            bound.uniform_set = *made;
        }
        work.commands.bindDescriptorSets(point, layout.whole, uniform_set, 1, &bound.uniform_set, counts.uniform_buffers, offsets.data(), calls_);
    }
    bound.pushed = false;
    return {};
}

Result<Submission> VulkanDevice::run(const CommandList& list) {
    const mlibs::trace::Span span("device.submit", "rhi");
    const auto               begun = begin();
    if (!begun) return std::unexpected(begun.error());
    Work&                   work = **begun;
    const vk::CommandBuffer commands = work.commands;
    const auto              all = list.commands();
    Changes                 changes;
    std::array<Bound, 3>    bound;  // by stage; what is pushed is there from pass to pass
    const auto              of = [&](Stage stage) -> Bound& { return bound[std::to_underlying(stage)]; };
    const GraphicsMade*     pipeline = nullptr;
    const GraphicsMade*     computes = nullptr;
    Result<void>            went{};

    // What a pass reads is there before it begins: nothing is waited for within one.
    const auto will_read = [&](std::size_t from, const auto& ends) {
        for (std::size_t at = from; at < all.size() && !ends(all[at]); ++at) {
            if (const auto* one = std::get_if<cmd::BindTexture>(&all[at])) use(changes, *textures_.get(one->texture), Use::read);
            else if (const auto* one = std::get_if<cmd::BindStorageTexture>(&all[at])) use(changes, *textures_.get(one->texture), Use::read);
            else if (const auto* one = std::get_if<cmd::BindStorageBuffer>(&all[at])) use(changes, *buffers_.get(one->buffer), Use::read);
            else if (const auto* one = std::get_if<cmd::BindVertexBuffer>(&all[at])) use(changes, *buffers_.get(one->buffer), Use::read);
            else if (const auto* one = std::get_if<cmd::BindIndexBuffer>(&all[at])) use(changes, *buffers_.get(one->buffer), Use::read);
        }
        changes.say(commands, calls_);
    };
    const auto draws = [&] {
        if (!pipeline) return false;
        for (const auto& [stage, set] : {std::pair{Stage::vertex, 0u}, std::pair{Stage::fragment, 2u}})
            if (went) went = says(work, vk::PipelineBindPoint::eGraphics, *pipeline->layout, set, stage == Stage::vertex ? pipeline->layout->first : pipeline->layout->second, of(stage), set + 1);
        return went.has_value();
    };
    std::vector<vk::DescriptorImageInfo>  written_textures;
    std::vector<vk::DescriptorBufferInfo> written_buffers;
    bool                                  written_said = false;

    for (std::size_t index = 0; index < all.size() && went; ++index)
        std::visit(
            [&]<class T>(const T& x) {
                if constexpr (std::is_same_v<T, cmd::UploadBuffer>) {
                    BufferSlot& to = *buffers_.get(x.buffer);
                    const auto  from = room(work, static_cast<std::uint32_t>(x.data.size()), 16);
                    if (!from) return void(went = std::unexpected(from.error()));
                    std::memcpy(from->at, x.data.data(), x.data.size());
                    use(changes, to, Use::copied_to), changes.say(commands, calls_);
                    const vk::BufferCopy one{from->offset, x.offset, x.data.size()};
                    commands.copyBuffer(from->buffer, to.buffer, 1, &one, calls_);
                } else if constexpr (std::is_same_v<T, cmd::UploadTexture>) {
                    TextureSlot&        to = *textures_.get(x.texture);
                    const Format        format = to.desc.format;
                    const std::size_t   row = row_bytes(format, x.region.width), pitch = x.row_bytes ? x.row_bytes : row;
                    const std::uint32_t rows = rows_of(format, x.region.height);
                    const auto          from = room(work, static_cast<std::uint32_t>(row * rows), 16);
                    if (!from) return void(went = std::unexpected(from.error()));
                    for (std::uint32_t y = 0; y < rows; ++y) std::memcpy(from->at + y * row, x.data.data() + y * pitch, row);
                    use(changes, to, Use::copied_to), changes.say(commands, calls_);
                    vk::BufferImageCopy one;
                    one.bufferOffset = from->offset;
                    one.imageSubresource = vk::ImageSubresourceLayers{read_aspect(format), x.level, 0, 1};
                    one.imageOffset = vk::Offset3D{static_cast<std::int32_t>(x.region.x), static_cast<std::int32_t>(x.region.y), 0};
                    // A region of blocks ends with the level, which need not end with a block.
                    one.imageExtent = vk::Extent3D{std::min(x.region.width, level_extent(to.desc.width, x.level) - x.region.x), std::min(x.region.height, level_extent(to.desc.height, x.level) - x.region.y), 1};
                    commands.copyBufferToImage(from->buffer, to.image, vk::ImageLayout::eTransferDstOptimal, 1, &one, calls_);
                } else if constexpr (std::is_same_v<T, cmd::CopyTexture>) {
                    TextureSlot &from = *textures_.get(x.from), &to = *textures_.get(x.to);
                    use(changes, from, Use::copied_from), use(changes, to, Use::copied_to), changes.say(commands, calls_);
                    vk::ImageCopy one;
                    one.srcSubresource = vk::ImageSubresourceLayers{aspects_of(from.desc.format), 0, 0, 1};
                    one.dstSubresource = vk::ImageSubresourceLayers{aspects_of(to.desc.format), 0, 0, 1};
                    one.srcOffset = vk::Offset3D{static_cast<std::int32_t>(x.region.x), static_cast<std::int32_t>(x.region.y), 0};
                    one.dstOffset = vk::Offset3D{static_cast<std::int32_t>(x.x), static_cast<std::int32_t>(x.y), 0};
                    one.extent = vk::Extent3D{x.region.width, x.region.height, 1};
                    commands.copyImage(from.image, vk::ImageLayout::eTransferSrcOptimal, to.image, vk::ImageLayout::eTransferDstOptimal, 1, &one, calls_);
                } else if constexpr (std::is_same_v<T, cmd::BeginRender>) {
                    std::array<vk::RenderingAttachmentInfo, max_color_targets> targets;
                    std::uint32_t                                              count = 0;
                    const auto colour = [&](const ColorTarget& one) {
                        TextureSlot& texture = *textures_.get(one.texture);
                        use(changes, texture, Use::color);
                        auto& target = targets[count++];
                        target.imageView = texture.attached;
                        target.imageLayout = vk::ImageLayout::eColorAttachmentOptimal;
                        target.loadOp = load_op(one.load);
                        target.storeOp = vk::AttachmentStoreOp::eStore;
                        target.clearValue.color.float32 = one.clear;
                        if (!one.resolve) return;
                        TextureSlot& resolved = *textures_.get(one.resolve);
                        use(changes, resolved, Use::color);
                        target.resolveMode = vk::ResolveModeFlagBits::eAverage;
                        target.resolveImageView = resolved.attached;
                        target.resolveImageLayout = vk::ImageLayout::eColorAttachmentOptimal;
                        target.storeOp = vk::AttachmentStoreOp::eDontCare;
                    };
                    colour(x.target);
                    for (const ColorTarget& another : x.more)
                        if (another.texture) colour(another);
                    vk::RenderingAttachmentInfo depth;
                    bool                        stencil = false;
                    if (x.depth.texture) {
                        TextureSlot& texture = *textures_.get(x.depth.texture);
                        use(changes, texture, Use::depth);
                        stencil = texture.desc.format == Format::d32_float_s8;
                        depth.imageView = texture.attached;
                        depth.imageLayout = vk::ImageLayout::eDepthStencilAttachmentOptimal;
                        depth.loadOp = load_op(x.depth.load);
                        depth.storeOp = x.depth.store ? vk::AttachmentStoreOp::eStore : vk::AttachmentStoreOp::eDontCare;
                        depth.clearValue.depthStencil = vk::ClearDepthStencilValue{x.depth.clear_depth, x.depth.clear_stencil};
                    }
                    will_read(index + 1, [](const Command& c) { return std::holds_alternative<cmd::EndRender>(c); });
                    const TextureDesc& size = textures_.get(x.target.texture)->desc;
                    vk::RenderingInfo  info;
                    info.renderArea = vk::Rect2D{{0, 0}, {size.width, size.height}};
                    info.layerCount = 1;
                    info.colorAttachmentCount = count;
                    info.pColorAttachments = targets.data();
                    info.pDepthAttachment = x.depth.texture ? &depth : nullptr;
                    info.pStencilAttachment = stencil ? &depth : nullptr;
                    commands.beginRendering(&info, calls_);
                    const vk::Viewport viewport{0, static_cast<float>(size.height), static_cast<float>(size.width), -static_cast<float>(size.height), 0, 1};
                    commands.setViewport(0, 1, &viewport, calls_);
                    commands.setScissor(0, 1, &info.renderArea, calls_);
                    pipeline = nullptr;
                } else if constexpr (std::is_same_v<T, cmd::EndRender>) {
                    commands.endRendering(calls_);
                    pipeline = nullptr;
                } else if constexpr (std::is_same_v<T, cmd::SetPipeline>) {
                    pipeline = &graphics_.get(x.pipeline)->made->second.native;
                    commands.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline->pipeline, calls_);
                } else if constexpr (std::is_same_v<T, cmd::SetViewport>) {
                    // The shaders' y goes up, Vulkan's down.
                    const vk::Viewport viewport{x.x, x.y + x.height, x.width, -x.height, 0, 1};
                    commands.setViewport(0, 1, &viewport, calls_);
                } else if constexpr (std::is_same_v<T, cmd::SetScissor>) {
                    const vk::Rect2D rect{{static_cast<std::int32_t>(x.rect.x), static_cast<std::int32_t>(x.rect.y)}, {x.rect.width, x.rect.height}};
                    commands.setScissor(0, 1, &rect, calls_);
                } else if constexpr (std::is_same_v<T, cmd::BindVertexBuffer>) {
                    const vk::DeviceSize offset = x.offset;
                    commands.bindVertexBuffers(x.slot, 1, &buffers_.get(x.buffer)->buffer, &offset, calls_);
                } else if constexpr (std::is_same_v<T, cmd::BindIndexBuffer>) {
                    commands.bindIndexBuffer(buffers_.get(x.buffer)->buffer, x.offset, x.wide ? vk::IndexType::eUint32 : vk::IndexType::eUint16, calls_);
                } else if constexpr (std::is_same_v<T, cmd::BindTexture>) {
                    if (x.slot < slots_most) of(x.stage).samplers[x.slot] = vk::DescriptorImageInfo{*samplers_.get(x.sampler), textures_.get(x.texture)->view, vk::ImageLayout::eShaderReadOnlyOptimal}, of(x.stage).resources = true;
                } else if constexpr (std::is_same_v<T, cmd::BindStorageTexture>) {
                    if (x.slot < slots_most) of(x.stage).textures[x.slot] = vk::DescriptorImageInfo{{}, textures_.get(x.texture)->view, vk::ImageLayout::eShaderReadOnlyOptimal}, of(x.stage).resources = true;
                } else if constexpr (std::is_same_v<T, cmd::BindStorageBuffer>) {
                    if (x.slot < slots_most) of(x.stage).buffers[x.slot] = vk::DescriptorBufferInfo{buffers_.get(x.buffer)->buffer, 0, vk::WholeSize}, of(x.stage).resources = true;
                } else if constexpr (std::is_same_v<T, cmd::Draw>) {
                    if (draws()) commands.draw(x.vertices, x.instances, x.first_vertex, x.first_instance, calls_);
                } else if constexpr (std::is_same_v<T, cmd::DrawIndexed>) {
                    if (draws()) commands.drawIndexed(x.indices, x.instances, x.first_index, x.vertex_offset, x.first_instance, calls_);
                } else if constexpr (std::is_same_v<T, cmd::BeginCompute>) {
                    written_textures.clear(), written_buffers.clear(), written_said = false, computes = nullptr;
                    for (const Texture one : x.textures) {
                        use(changes, *textures_.get(one), Use::written_by_compute);
                        written_textures.emplace_back(vk::Sampler{}, textures_.get(one)->view, vk::ImageLayout::eGeneral);
                    }
                    for (const Buffer one : x.buffers) {
                        use(changes, *buffers_.get(one), Use::written_by_compute);
                        written_buffers.emplace_back(buffers_.get(one)->buffer, 0, vk::WholeSize);
                    }
                    will_read(index + 1, [](const Command& c) { return std::holds_alternative<cmd::EndCompute>(c); });
                } else if constexpr (std::is_same_v<T, cmd::EndCompute>) {
                    computes = nullptr;
                } else if constexpr (std::is_same_v<T, cmd::SetComputePipeline>) {
                    const GraphicsMade* next = &compute_.get(x.pipeline)->made->second.native;
                    if (!computes || computes->layout != next->layout) written_said = false;
                    computes = next;
                    commands.bindPipeline(vk::PipelineBindPoint::eCompute, computes->pipeline, calls_);
                } else if constexpr (std::is_same_v<T, cmd::Dispatch>) {
                    if (!computes) return;
                    const Layout& layout = *computes->layout;
                    went = says(work, vk::PipelineBindPoint::eCompute, layout, 0, layout.first, of(Stage::compute), 2);
                    if (went && !written_said && layout.first.rw_storage_textures + layout.first.rw_storage_buffers > 0) {
                        const auto made = set(work, layout.sets[1]);
                        if (!made) return void(went = std::unexpected(made.error()));
                        std::vector<vk::WriteDescriptorSet> writes;
                        const auto write = [&](vk::DescriptorType kind, const vk::DescriptorImageInfo* image, const vk::DescriptorBufferInfo* buffer) {
                            vk::WriteDescriptorSet one;
                            one.dstSet = *made, one.dstBinding = static_cast<std::uint32_t>(writes.size()), one.descriptorCount = 1, one.descriptorType = kind, one.pImageInfo = image, one.pBufferInfo = buffer;
                            writes.push_back(one);
                        };
                        for (std::uint32_t n = 0; n < layout.first.rw_storage_textures; ++n) write(vk::DescriptorType::eStorageImage, &written_textures[n], nullptr);
                        for (std::uint32_t n = 0; n < layout.first.rw_storage_buffers; ++n) write(vk::DescriptorType::eStorageBuffer, nullptr, &written_buffers[n]);
                        device_.updateDescriptorSets(static_cast<std::uint32_t>(writes.size()), writes.data(), 0, nullptr, calls_);
                        commands.bindDescriptorSets(vk::PipelineBindPoint::eCompute, layout.whole, 1, 1, &*made, 0, nullptr, calls_);
                        written_said = true;
                    }
                    if (went) commands.dispatch(x.x, x.y, x.z, calls_);
                } else if constexpr (std::is_same_v<T, cmd::PushUniforms>) {
                    if (x.slot >= slots_most) return;
                    if (x.data.size() > uniform_most) return void(went = fail(Errc::invalid, std::format("{} bytes of uniforms at a slot: at most {}", x.data.size(), uniform_most)));
                    const auto at = room(work, static_cast<std::uint32_t>(x.data.size()), uniform_step_);
                    if (!at) return void(went = std::unexpected(at.error()));
                    std::memcpy(at->at, x.data.data(), x.data.size());
                    of(x.stage).uniforms[x.slot] = *at, of(x.stage).pushed = true;
                }
            },
            all[index]);
    if (!went) {
        // Nothing of it is run; what it was to change is as before, but the uses are not known any more.
        (void)calls_.vkEndCommandBuffer(commands);
        idle_.push_back(std::move(under_way_.back())), under_way_.pop_back();
        return std::unexpected(went.error());
    }
    const auto number = submit(work);
    if (!number) return std::unexpected(number.error());
    return Submission{*number};
}

// ── read back ────────────────────────────────────────────────────────────

Result<Reading> VulkanDevice::begin_fetch(Texture t, Region region, std::uint32_t bytes_asked) {
    // The least room of those that hold it; none: one of its size.
    Bytes room;
    auto  fits = rooms_.end();
    for (auto one = rooms_.begin(); one != rooms_.end(); ++one)
        if (one->size >= bytes_asked && (fits == rooms_.end() || one->size < fits->size)) fits = one;
    if (fits != rooms_.end()) room = *fits, rooms_.erase(fits);
    else {
        auto made = bytes(bytes_asked, vk::BufferUsageFlagBits::eTransferDst, Memory::read);
        if (!made) return std::unexpected(made.error());
        room = *made;
    }
    const auto begun = begin();
    if (!begun) return rooms_.push_back(room), std::unexpected(begun.error());
    const vk::CommandBuffer commands = (*begun)->commands;
    TextureSlot&            from = *textures_.get(t);
    Changes                 changes;
    use(changes, from, Use::copied_from), changes.say(commands, calls_);
    vk::BufferImageCopy one;
    one.imageSubresource = vk::ImageSubresourceLayers{read_aspect(from.desc.format), 0, 0, 1};
    one.imageOffset = vk::Offset3D{static_cast<std::int32_t>(region.x), static_cast<std::int32_t>(region.y), 0};
    one.imageExtent = vk::Extent3D{region.width, region.height, 1};
    commands.copyImageToBuffer(from.image, vk::ImageLayout::eTransferSrcOptimal, room.buffer, 1, &one, calls_);
    changes.buffer(Use::copied_to, Use::read_by_program), changes.say(commands, calls_);
    const auto number = submit(**begun);
    if (!number) return rooms_.push_back(room), std::unexpected(number.error());
    coming_.push_back({next_reading_, *number, room, bytes_asked});
    return Reading{next_reading_++};
}

Result<bool> VulkanDevice::end_fetch(Reading r, std::span<std::byte> out) {
    const auto one = std::ranges::find(coming_, r.id, &Coming::id);
    if (one == coming_.end()) return fail(Errc::invalid, "read: a reading that is over, or was not begun");
    if (out.size() != one->bytes) return fail(Errc::invalid, std::format("read: {} bytes asked of a reading of {}", out.size(), one->bytes));
    const auto done = done_by_now();
    if (!done) return std::unexpected(done.error());
    if (*done < one->number) return false;
    std::memcpy(out.data(), one->room.piece.mapped, out.size());
    rooms_.push_back(one->room);
    coming_.erase(one);
    return true;
}

Result<void> VulkanDevice::fetch(Texture t, Region region, std::span<std::byte> out) {
    const auto asked = begin_fetch(t, region, static_cast<std::uint32_t>(out.size()));
    if (!asked) return std::unexpected(asked.error());
    if (auto waited = reached(last_); !waited) return waited;
    const auto read = end_fetch(*asked, out);
    return read ? Result<void>{} : std::unexpected(read.error());
}

Result<void> VulkanDevice::fetch(Buffer b, std::uint32_t offset, std::span<std::byte> out) {
    const auto made = bytes(static_cast<std::uint32_t>(out.size()), vk::BufferUsageFlagBits::eTransferDst, Memory::read);
    if (!made) return std::unexpected(made.error());
    const auto read = [&]() -> Result<void> {
        const auto begun = begin();
        if (!begun) return std::unexpected(begun.error());
        BufferSlot& from = *buffers_.get(b);
        Changes     changes;
        use(changes, from, Use::copied_from), changes.say((*begun)->commands, calls_);
        const vk::BufferCopy one{offset, 0, out.size()};
        (*begun)->commands.copyBuffer(from.buffer, made->buffer, 1, &one, calls_);
        changes.buffer(Use::copied_to, Use::read_by_program), changes.say((*begun)->commands, calls_);
        if (const auto number = submit(**begun); !number) return std::unexpected(number.error());
        if (auto waited = reached(last_); !waited) return waited;
        std::memcpy(out.data(), made->piece.mapped, out.size());
        return {};
    }();
    if (!read) (void)calls_.vkDeviceWaitIdle(device_);
    let_go(*made);
    return read;
}

// ── the window ───────────────────────────────────────────────────────────

void VulkanDevice::drop_swapchain() {
    if (swapchain_) device_.destroySwapchainKHR(swapchain_, nullptr, calls_), swapchain_ = vk::SwapchainKHR{};
    for (const vk::Semaphore one : drawn_) device_.destroySemaphore(one, nullptr, calls_);
    drawn_.clear(), pictures_.clear();
}

Result<void> VulkanDevice::make_swapchain() {
    const mlibs::trace::Span span("device.swapchain", "rhi");
    (void)calls_.vkDeviceWaitIdle(device_);
    vk::SurfaceCapabilitiesKHR can;
    if (const auto result = card_.getSurfaceCapabilitiesKHR(surface_, &can, calls_); !good(result)) return refused("asking the window what it takes", result);
    extent_ = can.currentExtent;
    if (extent_.width == std::numeric_limits<std::uint32_t>::max()) {
        const auto [width, height] = window_->size ? window_->size() : std::pair{0u, 0u};
        extent_ = vk::Extent2D{std::clamp(width, can.minImageExtent.width, can.maxImageExtent.width), std::clamp(height, can.minImageExtent.height, can.maxImageExtent.height)};
    }
    if (extent_.width == 0 || extent_.height == 0) return drop_swapchain(), Result<void>{};
    std::uint32_t count = 0;
    (void)card_.getSurfaceFormatsKHR(surface_, &count, static_cast<vk::SurfaceFormatKHR*>(nullptr), calls_);
    std::vector<vk::SurfaceFormatKHR> formats(count);
    (void)card_.getSurfaceFormatsKHR(surface_, &count, formats.data(), calls_);
    auto format = std::ranges::find_if(formats, [](const vk::SurfaceFormatKHR& one) { return one.format == vk::Format::eB8G8R8A8Unorm || one.format == vk::Format::eR8G8B8A8Unorm; });
    if (format == formats.end()) return fail(Errc::unsupported, "the window takes no picture of four bytes a pixel");
    (void)card_.getSurfacePresentModesKHR(surface_, &count, static_cast<vk::PresentModeKHR*>(nullptr), calls_);
    std::vector<vk::PresentModeKHR> modes(count);
    (void)card_.getSurfacePresentModesKHR(surface_, &count, modes.data(), calls_);

    vk::SwapchainCreateInfoKHR info;
    info.surface = surface_;
    info.minImageCount = can.maxImageCount ? std::min(std::max(3u, can.minImageCount), can.maxImageCount) : std::max(3u, can.minImageCount);
    info.imageFormat = format->format;
    info.imageColorSpace = format->colorSpace;
    info.imageExtent = extent_;
    info.imageArrayLayers = 1;
    info.imageUsage = vk::ImageUsageFlagBits::eTransferDst;
    info.preTransform = can.currentTransform;
    info.compositeAlpha = can.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::eOpaque           ? vk::CompositeAlphaFlagBitsKHR::eOpaque
                          : can.supportedCompositeAlpha & vk::CompositeAlphaFlagBitsKHR::ePreMultiplied ? vk::CompositeAlphaFlagBitsKHR::ePreMultiplied
                                                                                                          : vk::CompositeAlphaFlagBitsKHR::eInherit;
    info.presentMode = vk::PresentModeKHR::eFifo;
    if (!window_->vsync)
        for (const auto mode : {vk::PresentModeKHR::eMailbox, vk::PresentModeKHR::eImmediate})
            if (std::ranges::contains(modes, mode)) info.presentMode = mode;
    info.clipped = true;
    info.oldSwapchain = swapchain_;
    vk::SwapchainKHR made;
    const auto       result = device_.createSwapchainKHR(&info, nullptr, &made, calls_);
    drop_swapchain();
    if (!good(result)) return refused("making the window's pictures", result);
    swapchain_ = made;
    (void)device_.getSwapchainImagesKHR(swapchain_, &count, static_cast<vk::Image*>(nullptr), calls_);
    pictures_.resize(count);
    (void)device_.getSwapchainImagesKHR(swapchain_, &count, pictures_.data(), calls_);
    drawn_.resize(count);
    const vk::SemaphoreCreateInfo plain;
    for (vk::Semaphore& one : drawn_)
        if (const auto made_one = device_.createSemaphore(&plain, nullptr, &one, calls_); !good(made_one)) return refused("making a semaphore", made_one);
    return {};
}

// The frame in the window's next picture, scaled to it, after every submission so far.
Result<bool> VulkanDevice::show(Texture frame) {
    if (!window_) return fail(Errc::unsupported, "present: no window was claimed for the device (claim)");
    TextureSlot* from = textures_.get(frame);
    if (!from) return fail(Errc::invalid, "present: a stale texture handle");
    if (window_->size && swapchain_)
        if (const auto [width, height] = window_->size(); width != extent_.width || height != extent_.height) (void)make_swapchain();
    if (!swapchain_)
        if (auto made = make_swapchain(); !made) return std::unexpected(made.error());
    if (!swapchain_) return false;  // of no size now

    tidy();
    vk::Semaphore ready;
    if (free_ready_.empty()) {
        const vk::SemaphoreCreateInfo plain;
        if (const auto result = device_.createSemaphore(&plain, nullptr, &ready, calls_); !good(result)) return refused("making a semaphore", result);
    } else ready = free_ready_.back(), free_ready_.pop_back();
    std::uint32_t at = 0;
    auto          result = device_.acquireNextImageKHR(swapchain_, std::numeric_limits<std::uint64_t>::max(), ready, {}, &at, calls_);
    if (result == vk::Result::eErrorOutOfDateKHR) {
        if (auto made = make_swapchain(); !made) return free_ready_.push_back(ready), std::unexpected(made.error());
        if (!swapchain_) return free_ready_.push_back(ready), false;
        result = device_.acquireNextImageKHR(swapchain_, std::numeric_limits<std::uint64_t>::max(), ready, {}, &at, calls_);
    }
    if (!good(result) && result != vk::Result::eSuboptimalKHR) {
        free_ready_.push_back(ready);
        return result == vk::Result::eErrorOutOfDateKHR ? Result<bool>{false} : refused("the window's next picture", result);
    }
    const auto begun = begin();
    if (!begun) return leave([this, ready] { device_.destroySemaphore(ready, nullptr, calls_); }), std::unexpected(begun.error());
    const vk::CommandBuffer commands = (*begun)->commands;
    Changes                 changes;
    use(changes, *from, Use::copied_from);
    changes.image(pictures_[at], vk::ImageAspectFlagBits::eColor, Use::nothing, Use::copied_to);
    changes.images.back().srcStageMask = Stage2::eAllCommands;  // when it is there to be drawn (the semaphore's stage)
    changes.say(commands, calls_);
    vk::ImageBlit one;
    one.srcSubresource = one.dstSubresource = vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor, 0, 0, 1};
    one.srcOffsets[1] = vk::Offset3D{static_cast<std::int32_t>(from->desc.width), static_cast<std::int32_t>(from->desc.height), 1};
    one.dstOffsets[1] = vk::Offset3D{static_cast<std::int32_t>(extent_.width), static_cast<std::int32_t>(extent_.height), 1};
    const bool same = from->desc.width == extent_.width && from->desc.height == extent_.height;
    commands.blitImage(from->image, vk::ImageLayout::eTransferSrcOptimal, pictures_[at], vk::ImageLayout::eTransferDstOptimal, 1, &one, same ? vk::Filter::eNearest : vk::Filter::eLinear, calls_);
    changes.image(pictures_[at], vk::ImageAspectFlagBits::eColor, Use::copied_to, Use::shown), changes.say(commands, calls_);
    if (const auto number = submit(**begun, ready, drawn_[at]); !number) return leave([this, ready] { device_.destroySemaphore(ready, nullptr, calls_); }), std::unexpected(number.error());
    leave([this, ready] { free_ready_.push_back(ready); });
    vk::PresentInfoKHR shown;
    shown.waitSemaphoreCount = 1;
    shown.pWaitSemaphores = &drawn_[at];
    shown.swapchainCount = 1;
    shown.pSwapchains = &swapchain_;
    shown.pImageIndices = &at;
    result = queue_.presentKHR(&shown, calls_);
    if (result == vk::Result::eErrorOutOfDateKHR || result == vk::Result::eSuboptimalKHR) {
        if (auto made = make_swapchain(); !made) return std::unexpected(made.error());
        return true;
    }
    if (!good(result)) return refused("showing a picture", result);
    return true;
}

}  // namespace

Options environment_options(Options base) {
    if (const auto library = mcpplibs::os::env::get("OMUI_VULKAN_LIBRARY"); library && !library->empty()) base.library = mcpplibs::os::fs::from_utf8(*library);
    return base;
}

Result<void> claim(Device& device, Window window) {
    VulkanDevice* own = nullptr;
    {
        const std::scoped_lock lock(made_mutex);
        if (const auto found = std::ranges::find(made_devices, std::addressof(device), [](VulkanDevice* one) -> Device* { return one; }); found != made_devices.end()) own = *found;
    }
    return own ? own->claim(std::move(window)) : fail(Errc::invalid, "claim: a device this module did not make");
}

Result<std::unique_ptr<Device>> create(const Options& options) {
    const mlibs::trace::Span      span("device.create", "rhi");
    mcpplibs::os::library::handle library;
    auto                          first = reinterpret_cast<PFN_vkGetInstanceProcAddr>(options.functions);
    if (!first) {
        constexpr std::array<std::string_view, 1> names{mcpplibs::os::is_windows ? "vulkan-1.dll" : mcpplibs::os::is_macos ? "libvulkan.1.dylib" : "libvulkan.so.1"};
        const auto file = options.library.empty() ? std::filesystem::path(names[0]) : options.library;
        auto       opened = mcpplibs::os::library::open(file);
        if (!opened) return fail(Errc::unsupported, std::format("no Vulkan loader ({}): {}", mcpplibs::os::fs::utf8(file), opened.error().message()));
        library = std::move(*opened);
        first = library.function<std::remove_pointer_t<PFN_vkGetInstanceProcAddr>>("vkGetInstanceProcAddr");
        if (!first) return fail(Errc::unsupported, std::format("{} has no vkGetInstanceProcAddr", mcpplibs::os::fs::utf8(file)));
    }
    Calls calls;
    calls.init(first);
    auto device = std::make_unique<VulkanDevice>(std::move(library), std::move(calls));
    if (auto opened = device->open(options); !opened) return std::unexpected(opened.error());
    return device;
}

}  // namespace mrender::rhi::vulkan
