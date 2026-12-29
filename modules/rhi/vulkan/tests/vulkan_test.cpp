// mrender.rhi.vulkan on whatever card this machine has: mlibs.rhi's suite, mrender's, and each picture of the second the
// same bytes as SDL_GPU's Vulkan draws on the same card. With OMUI_REQUIRE_GPU=1 a missing device fails; otherwise it is
// said and the cases pass vacuously.
import std;
import mlibs.cts;
import mlibs.rhi;
import mlibs.rhi.cts;
import mlibs.testing;
import mrender.cts;
import mrender.rhi.sdl;
import mrender.rhi.vulkan;
import mcpplibs.mtest;

using namespace mlibs::testing;
using namespace mcpplibs::mtest;
namespace rhi = mlibs::rhi;
namespace vulkan = mrender::rhi::vulkan;

namespace {

std::unique_ptr<rhi::Device> open_device() {
    auto device = vulkan::create(vulkan::environment_options());
    if (!device) {
        if (mrender::rhi::sdl::device_required()) expect(false) << std::format("OMUI_REQUIRE_GPU=1 and no device: {}", device.error().message);
        else std::println("no Vulkan here ({}); set OMUI_REQUIRE_GPU=1 to make that a failure", device.error().message);
        return nullptr;
    }
    const rhi::Caps& caps = (*device)->caps();
    std::println("device: {}{}, {} samples, a corner to 1/{} of a pixel", caps.device, caps.software ? " (software)" : "", caps.max_samples, 1u << caps.subpixel_bits);
    return std::move(*device);
}

}  // namespace

UTest cases{"rhi.vulkan", [] {
    "a loader that is not there, a card that is not there: said, and no device"_test = [] {
        const auto none = vulkan::create({.library = "a-loader-that-is-not-there"});
        expect(!none && none.error().code == rhi::Errc::unsupported && none.error().message.contains("a-loader-that-is-not-there"));
        const auto silent = vulkan::create({.functions = +[](void*, const char*) -> vulkan::Function { return nullptr; }});
        expect(!silent && silent.error().code == rhi::Errc::unsupported) << "functions that are none";
        if (!open_device()) return;
        auto options = vulkan::environment_options();
        options.card = "a card nobody has";
        const auto other = vulkan::create(options);
        expect(!other && other.error().code == rhi::Errc::unsupported);
    };

    "the suite of mlibs.rhi passes on this device, every case"_test = [] {
        if (const auto device = open_device()) rhi::cts::declare(*device, {.subject = "vulkan"});
    };

    "the render suite passes on this device, every case"_test = [] {
        const auto device = open_device();
        if (!device) return;
        mrender::cts::declare(*device, {.subject = "vulkan"}, {.scratch = scratch_dir("mrender-cts-vulkan")});
    };

    "every picture is the one SDL_GPU's Vulkan draws on the same card, byte for byte"_test = [] {
        using Pictures = std::map<std::string, std::vector<std::byte>, std::less<>>;
        const auto of = [](rhi::Device& device, std::string_view subject) {
            Pictures all;
            mrender::cts::declare(device, {.subject = std::string(subject)}, {.drawn = [&](std::string_view scene, std::span<const std::byte> pixels) {
                all.insert_or_assign(std::string(scene), std::vector(pixels.begin(), pixels.end()));
            }});
            return all;
        };
        const auto device = open_device();
        if (!device) return;
        const auto pictures = of(*device, "this");
        const auto other = mrender::rhi::sdl::create(mrender::rhi::sdl::environment_options({.formats = mrender::cts::shader_formats(), .backend = rhi::Backend::vulkan}));
        if (!other || (*other)->caps().device != device->caps().device) return std::println("SDL_GPU has no Vulkan on this card here: not compared");
        const auto theirs = of(**other, "sdl");
        expect(!pictures.empty() && pictures.size() == theirs.size());
        std::size_t other_ones = 0;
        for (const auto& [scene, pixels] : pictures)
            if (const auto same = theirs.find(scene); same == theirs.end() || same->second != pixels) ++other_ones, std::println("  other: {}", scene);
        std::println("{} pictures of {} compared", pictures.size() - other_ones, pictures.size());
        expect(eq(other_ones, 0u));
    };
}};
