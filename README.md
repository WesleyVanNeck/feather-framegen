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

## The apps

Feather as an app of its own, root not needed: a game runs at a lower resolution, and Feather enlarges it and adds frames.

### Android

The APK is on the [releases page](https://github.com/WesleyVanNeck/feather-framegen/releases).

`android/`, an APK. Pick a game, a resolution and a multiplier, and press Start. A floating icon over the game opens a panel to change them while it runs. Four ways to run a game:

| | Lowers the game's resolution | Needs |
|---|---|---|
| Root (default where a `su` is found) | yes | Magisk, KernelSU or APatch, and Feather allowed there once |
| Feather's helper (default without root) | yes | wireless debugging (Android 11), paired once |
| Shizuku | yes | the Shizuku app |
| Screen capture | no, only adds frames | Android 14 and Feather's overlay (an accessibility service, for touches to reach the game) |

With the first three the game runs on a virtual display of the chosen size, opened by a small process of adb's shell user; Feather shows it enlarged and passes on touches, keys and game controllers. Without root, the helper stays until the phone restarts, also with wireless debugging off again; after a restart turn wireless debugging on and press Start helper.

With root there is nothing to do after a restart: Start also starts the helper, which gives root up and runs as the shell user (as root only where `su` cannot change to that user). To allow Feather: in Magisk 31.1 or newer, Superuser, then +; older Magisk asks by itself; in KernelSU and APatch, the list of apps. These two hide `su` from apps that are not allowed, so choose Root yourself with the button at the top of Feather.

Without root, a computer can start the helper too: open Feather, then

```sh
adb shell 'P=org.feather.framegen; CLASSPATH=$(pm path $P | head -1 | cut -d: -f2) setsid app_process /system/bin --nice-name=feather_helper $P.HelperMain $(pm list packages -U $P | sed "s/.*uid://") 2 </dev/null >/dev/null 2>&1 & sleep 1'
```

Tested in the Android 15 emulator only, not yet on a phone; root with Magisk 31.1 and 30.7, not with KernelSU or APatch. A game may refuse a virtual display, and one that sets its own fixed render size gets no faster. Protected pictures (`FLAG_SECURE`) stay black.

Build: the Android SDK with NDK 29.0.14206865 and CMake 4.1.2, then `cd android && ./gradlew assembleRelease`. It is signed with the debug key; `-Pfeather.key=FILE` signs with your own (see `app/build.gradle`). It contains [libadb-android](https://github.com/MuntashirAkon/libadb-android) (Apache-2.0, with a dependency under the LGPL), Conscrypt, Bouncy Castle and the Shizuku API; their licenses are in the APK, and in `android/app/src/main/assets/licenses`.

### Linux

`linux/`: a Vulkan layer that adds frames in the game itself, the command `feather-framegen`, and a window (`feather-framegen` without a command).

```sh
meson setup build -Dapp=true --prefix=$HOME/.local && ninja -C build install
feather-framegen --mult 2 vkcube               # twice the frames
feather-framegen --mult 2 --res 720p game      # and on a 720p screen, shown enlarged
feather-framegen --mult 2 %command%            # in Steam's launch options
```

Fedora Rawhide: the releases page has RPMs (`sudo dnf install ./feather-framegen-0*.x86_64.rpm`), built from `packaging/feather-framegen.spec`.

The window has a switch for each app, and one for every game:

- **An app from the menu**: Feather goes in front of its menu entry (a copy in `~/.local/share/applications`, or a change in the one you have there; off again puts it back), with its resolution, frames and limit.
- **A Steam game**, or **every game**: a Vulkan layer for your user, `~/.local/share/vulkan/implicit_layer.d/feather_desktop.json`, there only while one of these is on. It is then loaded into every 64-bit Vulkan program you start, and stays idle in those that are not meant. "Every game" leaves out the desktop, browsers and video players, and the window lists the programs it is in, to leave out others. Also: `feather-framegen --global on` and `off`. A lower resolution is per app only.
- Online games with anti-cheat may object to a layer inside them: leave them out.

- Frame generation: 64-bit Vulkan games, so also Windows games through Proton (DXVK, VKD3D). Not OpenGL, not HDR, and the GPU needs Vulkan 1.3. The game must run below the screen's rate for frames to fit in between; `--limit` holds it there.
- `--res` works for any X11 game: it runs in a full-screen Xwayland of that size, with a small window manager (`feather-wm`). It needs a Wayland desktop, and the desktop does the enlarging, not Feather's upscaler.
- Flatpak apps are closed off from the layer. An app that hands over to one that runs already gets nothing from its own switch.

Tested with `vkcube` on Mesa's software driver under a 60 Hz virtual KWin. Not yet with a game, and not timed on a real GPU and screen.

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
- OpenGL ES: `feather_flip(f, 1)` makes `feather_upscale` draw upside down, for Android's hardware buffers, whose first row is the top one.
- The calls change GL (or command buffer) state and do not put it back; `feather.h` and `feather_vk.h` list what.
- To show a picture between two frames you must have the second one, so frame generation adds about one frame of latency.
- Pacing is up to you: Feather draws pictures, it does not decide when they are shown.

## How it works

Per frame: small Y/Cb/Cr copies at 1/4, 1/8, 1/16 and 1/32 of the size. Per pair: the brightness change, one displacement for the whole picture (a camera turn), a full search at 1/32, refinement at 1/16 and 1/8, a weighted vector median, two least-squares steps for fractions of a pixel, a cut test, and one pass that packs all of it into one texel per 8x8 pixels. That is 7 passes: what is one value for the whole picture (the brightness change, the best camera turn, cut or no cut) is found in the vertex shader of the pass that needs it. Per picture: one pass. Most pixels take three texture reads; where the two frames disagree, the motion of the neighbouring blocks is tried too.

## License

MIT (`LICENSE`). Copyright (C) 2026 apklayer contributors.
