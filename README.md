# Feather

Light frame generation and upscaling for OpenGL ES 3 and Vulkan, in plain C and GLSL, for GPUs that have little to spare.

- **Frame generation**: draws the picture at any moment between two frames. The motion is estimated from the two pictures alone (no motion vectors or depth from the game) with small fragment passes. No compute shaders, no neural network, no extra library.
- **Upscaling**: one pass that gives edges and letters back the contrast a bilinear stretch takes. Edges do not ring: the green value stays inside its four nearest source pixels.

It was written for [apklayer](https://github.com/erfanoabdi/apklayer), which runs Android apps on Linux and has it as a setting. This is the same algorithm and the same shaders as a library of its own.

## Cost

GPU time, 1280x720 game footage, OpenGL ES (measured in apklayer's test program):

| | RTX 5060 Ti | Radeon Vega 8 (integrated) |
|---|---|---|
| Frame generation, 1 picture between two frames | 0.16 ms | 1.34 ms |
| Frame generation, 2 pictures, each | 0.10 ms | 0.92 ms |
| Frame generation, 3 pictures, each | 0.075 ms | 0.79 ms |
| Upscaling to 3840x2160 | about 0.15 ms | 0.94 ms |

The Vega 8 figures are of 0.2.0. Vulkan costs about the same (0.2.0): the library alone, one picture of a new pair, both timed the same way (OpenGL ES / Vulkan): 0.18 / 0.19 ms on the RTX, 1.04 / 1.02 ms (CSGO) and 1.26 / 1.24 ms (Fallout 4) on the Vega 8.

## Quality

Frame generation: mean absolute error against the real middle frame (0 to 255, lower is better), 36 pairs from 60 fps footage of six games, each pair 1/30 s apart: Feather 6.97, a plain blend 10.15. OpenGL ES and Vulkan draw the same pictures.

Upscaling: PSNR on small and large text (higher is better):

| Render scale | bilinear | SGSR 1 | Feather |
|---|---|---|---|
| 50 % | 19.4 | 20.6 | 20.9 |
| 60 % | 20.3 | 21.4 | 21.7 |
| 75 % | 21.9 | 23.7 | 24.1 |

Known weak spots:

- small things that move on their own, such as name plates and damage numbers, are still often wrong;
- in a very fast camera turn (more than about half the picture between two frames) the newer frame is shown instead.

A scene cut shows the newer frame, not a mix. A HUD that stands still over a moving picture is recognised and kept still.

Phones: the port in [Starling](https://github.com/starling-client/starling) runs the same method on Mali and Adreno. A render pass costs a Mali-G57 about 1 ms however small, so since 0.2.1 a pair takes 7 passes instead of 12, with the same pictures. This library itself is not measured on a phone, and not tested on Intel.

## Build

Meson, a C compiler, and OpenGL ES headers, Vulkan headers or both (Debian: `meson libgles-dev libegl-dev libvulkan-dev`); each found API gives its own library, `libfeather` and `libfeather-vk`:

```sh
meson setup build && ninja -C build && meson test -C build
```

Or copy `feather.c`, `feather.h`, `feather_fs.h` and `feather_up_fs.h` into your project and link `-lGLESv2`; for Vulkan `feather_vk.c`, `feather_vk.h` and `feather_spv.h` (no library to link). After a change to a shader run `tools/gen-spv.py` (needs `glslangValidator`).

## Try it on two pictures

```sh
build/feather-demo a.ppm b.ppm out.ppm              # the picture in the middle
build/feather-demo a.ppm b.ppm out.ppm 0.25         # a quarter of the way
build/feather-demo a.ppm b.ppm out.ppm 0.5 2560x1440  # and enlarged
```

`ffmpeg -i frame.png frame.ppm` makes the input.

## Use

```c
#include <feather.h>

struct feather *f = feather_create();      /* an OpenGL ES 3 context is current; NULL: this GPU cannot */

/* frames n and n + 1 as textures (GL_LINEAR, clamped to the edge), both w x h */
feather_draw(f, 0, frame_n, frame_n1, n, n + 1, 0.5f, w, h, fbo);

/* a w x h picture enlarged to the window */
feather_upscale(f, 0, picture, w, h, 1.0f, win_w, win_h, 0);

feather_destroy(f);
```

On Vulkan (1.3, or `VK_KHR_dynamic_rendering`) the same two calls record into your command buffer:

```c
#include <feather_vk.h>

struct feather_vk *f = feather_vk_create(&(struct feather_vk_info){ .physical = gpu, .device = dev, .instance = inst, .get_proc = vkGetInstanceProcAddr,
    .format = VK_FORMAT_B8G8R8A8_UNORM, .in_flight = 4 });

/* a and b in SHADER_READ_ONLY_OPTIMAL, out in COLOR_ATTACHMENT_OPTIMAL; the barriers round the call are yours */
feather_vk_draw(f, cmd, view_n, view_n1, n, n + 1, 0.5f, w, h, out);
feather_vk_upscale(f, cmd, picture, w, h, 1.0f, win_w, win_h, out_big);
```

- Give each frame a number of its own. The motion of a pair is estimated once, however many pictures you draw from it.
- OpenGL ES: pass 1 as the second argument for external textures (`GL_TEXTURE_EXTERNAL_OES`: dmabufs, video frames).
- The calls change GL (or command buffer) state and do not put it back; `feather.h` and `feather_vk.h` list what.
- To show a picture between two frames you must have the second one, so frame generation adds about one frame of latency.
- Pacing is up to you: Feather draws pictures, it does not decide when they are shown.

## How it works

Per frame: small Y/Cb/Cr copies at 1/4, 1/8, 1/16 and 1/32 of the size. Per pair: the brightness change, one displacement for the whole picture (a camera turn), a full search at 1/32, refinement at 1/16 and 1/8, a weighted vector median, two least-squares steps for fractions of a pixel, a cut test, and one pass that packs all of it into one texel per 8x8 pixels. That is 7 passes: what is one value for the whole picture (the brightness change, the best camera turn, cut or no cut) is found in the vertex shader of the pass that needs it. Per picture: one pass. Most pixels take three texture reads; where the two frames disagree, the motion of the neighbouring blocks is tried too.

## License

MIT (`LICENSE`). Copyright (C) 2026 apklayer contributors.
