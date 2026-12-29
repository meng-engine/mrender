# mrender/rhi/vulkan

`mrender.rhi.vulkan` is `mlibs.rhi` over Vulkan's own functions, wherever they come from: the system's loader, or a driver that is part of the program, as an ok image has it.

```cpp
import mrender.rhi.vulkan;

auto device = mrender::rhi::vulkan::create();                               // the system's loader
auto device = mrender::rhi::vulkan::create({.functions = of_my_driver});    // vkGetInstanceProcAddr of any driver
```

- **One entry.** Every function is asked of `vkGetInstanceProcAddr`. No library of a window system is linked; a window is claimed as whoever makes a surface of it (`claim`).
- **The shaders are those of SDL_GPU's Vulkan**: the same SPIR-V, the same places of descriptors. Nothing is compiled anew.
- **Vulkan 1.3** is asked: rendering without pass objects, barriers by use, one semaphore that counts the submissions.
- What a pass reads is known from the recorded list, so every barrier is said before the pass begins.

## Experimental (release 0.1)

- **Target**: the default on Linux and Windows once it is ahead of SDL_GPU by measurement, and the only one in an image.
- **Now**: the suites of `mlibs.rhi` and `mrender` pass, and its pictures are those of [sdl](../sdl) on the same card, byte for byte.
- **Gap**: macOS by MoltenVK is not tried; no picture is shared between devices.
- **Limits**: Vulkan 1.3 with the features the suites use; one queue; a window is given by whoever makes its surface.
- **Graduation to preview**: a program on each of the four systems draws by it, and its frame and first-frame times are not above SDL_GPU's.

## Agent surface

A part of [mrender.frame](../../frame): the device is chosen there, and what it draws is read there.
