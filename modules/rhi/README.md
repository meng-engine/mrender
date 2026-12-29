# mrender/rhi

mrender's implementations of the GPU abstraction [mlibs.rhi](https://github.com/meng-engine/mlibs/blob/main/modules/gfx/rhi): the abstract interface stays in mlibs, because renderer and computation share it; the backends are the renderer's. A host chooses one and hands it, as an `mlibs::rhi::Device`, to rendering, simulation and the UI.

| Package | |
|---|---|
| [sdl](sdl) | `mrender.rhi.sdl`: `mlibs.rhi` on SDL_GPU — Vulkan, Metal, Direct3D 12 |
| [vulkan](vulkan) | `mrender.rhi.vulkan`: on Vulkan by its one entry, whoever gives it — the system's loader, or a driver of no platform |
| [webgpu](webgpu) | `mrender.rhi.webgpu`: on the page's WebGPU — the Web's main path, WGSL shaders |
| [webgl](webgl) | `mrender.rhi.webgl`: on the page's WebGL2 — the Web's compatibility path, ESSL shaders, no compute |

Each runs mlibs.rhi's conformance suite ([cts](https://github.com/meng-engine/mlibs/blob/main/modules/gfx/rhi/cts)).
