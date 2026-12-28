// mrender.rhi.vulkan — mlibs.rhi over Vulkan's functions alone.
//
//     auto device = mrender::rhi::vulkan::create();                                              // the system's loader
//     auto device = mrender::rhi::vulkan::create({.functions = luban::mvulkan::functions()});     // a driver in the program
//
// Every function is asked of one, `vkGetInstanceProcAddr`; whoever has that one has a device here. No library of a window
// system is known: a window comes as whoever makes a surface of it. The shaders are the SPIR-V the other backends of
// Vulkan take, with their places of descriptors.
//
// Vulkan 1.3 is asked (rendering without render-pass objects, one semaphore that counts submissions, barriers by use). A
// Device is used from one thread at a time.
export module mrender.rhi.vulkan.api;

import std;
import mlibs.rhi;

namespace mrender::rhi::vulkan { using namespace mlibs::rhi; }  // the interface it implements
export namespace mrender::rhi::vulkan {

// `vkGetInstanceProcAddr`, as any driver or loader has it.
using Function = void (*)();
using Functions = Function (*)(void* instance, const char* name);

// Where the device's pictures are shown.
struct Window {
    std::function<std::uint64_t(void* instance)>             surface;  // a VkSurfaceKHR, the device's from then on; 0: none
    std::function<std::pair<std::uint32_t, std::uint32_t>()> size;     // in device pixels, where the surface itself has none
    bool                                                     vsync = true;
};

struct Options {
    Functions             functions = nullptr;  // null: the system's loader
    std::filesystem::path library;              // … that one, by its file; empty: by the name every system has it by
    std::string           card;                 // a card whose name has this in it; empty: the best there is
    bool                  prefer_low_power = false;
    // Its pictures are shown in a window (`claim`), whose surface needs these of the instance beside VK_KHR_surface.
    bool                     shows = false;
    std::vector<std::string> extensions;
};

// A device, or why there is none (Errc::unsupported: no loader, no card, one that has not what is asked).
[[nodiscard]] Result<std::unique_ptr<Device>> create(const Options& options = {});

// A window for a device made here with `Options::shows`: `present` shows in it from now on.
[[nodiscard]] Result<void> claim(Device& device, Window window);

// What this machine's environment names (OMUI_VULKAN_LIBRARY, as mrender.rhi.sdl's), over `base`.
[[nodiscard]] Options environment_options(Options base = {});

}  // namespace mrender::rhi::vulkan
