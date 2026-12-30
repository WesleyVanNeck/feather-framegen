# Feather

Light frame generation and upscaling for OpenGL ES 3, in plain C and GLSL, for GPUs that have little to spare.

- **Frame generation**: draws the picture at any moment between two frames. The motion is estimated from the two pictures alone (no motion vectors or depth from the game) with small fragment passes. No compute shaders, no neural network, no extra library.
- **Upscaling**: one pass that makes edges narrower than a bilinear stretch does. It cannot ring: no value leaves the source's range.

It was written for [apklayer](https://github.com/erfanoabdi/apklayer), which runs Android apps on Linux and has it as a setting. This is the same algorithm and the same shaders as a library of its own.

## Cost

GPU time measured in apklayer's test program, 1280x720 game footage:

| | RTX 5060 Ti | Radeon Vega 8 (integrated) |
|---|---|---|
| Frame generation, 1 picture between two frames | 0.166 ms | 1.32 ms |
| Frame generation, 2 pictures, each | 0.098 ms | 0.91 ms |
| Frame generation, 3 pictures, each | 0.075 ms | 0.77 ms |
| Upscaling to 3840x2160 | 0.120 ms | 0.89 ms |

## Quality

Mean absolute error against the real middle frame (0 to 255, lower is better), 36 pairs from 60 fps footage of six games, each pair 1/30 s apart: Feather 7.01, a plain blend 10.15.

Known weak spots:

- very fast camera turns;
- small things that move on their own, such as name plates;
- text comes out softer than with a sharpening upscaler such as SGSR 1, and below about 60 % render scale the upscaler is hardly better than bilinear.

A scene cut shows the newer frame, not a mix. A HUD that stands still over a moving picture is recognised and kept still.

Not tested yet: Intel and phone GPUs.

## Build

Meson, a C compiler and OpenGL ES headers (Debian: `meson libgles-dev libegl-dev`):

```sh
meson setup build && ninja -C build && meson test -C build
```

Or copy `feather.c`, `feather.h`, `feather_fs.h` and `feather_up_fs.h` into your project and link `-lGLESv2`.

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

- Give each frame a number of its own. The motion of a pair is estimated once, however many pictures you draw from it.
- Pass 1 as the second argument for external textures (`GL_TEXTURE_EXTERNAL_OES`: dmabufs, video frames).
- The calls change GL state and do not put it back; `feather.h` lists what.
- To show a picture between two frames you must have the second one, so frame generation adds about one frame of latency.
- Pacing is up to you: Feather draws pictures, it does not decide when they are shown.

## How it works

Per frame: small Y/Cb/Cr copies at 1/4, 1/8, 1/16 and 1/32 of the size. Per pair: the brightness change, a full search at 1/32, refinement at 1/16 and 1/8, a weighted vector median, two least-squares steps for fractions of a pixel, a cut test, and one pass that packs all of it into one texel per 8x8 pixels. Per picture: one pass. Most pixels take three texture reads; where the two frames disagree, the motion of the neighbouring blocks is tried too.

## License

GNU AGPL v3.0 or later, as apklayer (`LICENSE`). Copyright (C) 2026 apklayer contributors.
