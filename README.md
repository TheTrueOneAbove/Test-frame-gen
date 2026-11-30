# FrameGen: frame generation for Android games

FrameGen raises the frame rate you see in games by inserting generated
frames between the real ones. It targets **Android 17** (compile/target SDK 37)
and runs on Android 14 or newer with a 64-bit (arm64) GPU that supports Vulkan 1.1.

* **With your Lossless.dll**, it uses Lossless Scaling's LSFG 3.1 shaders
  through a port of the open-source [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk)
  backend. This gives the best quality.
* **Without the DLL**, it uses FrameGen's own GPU motion-compensated
  interpolator, so the app works out of the box.

## ⬇ Download

**[Download FrameGen-v1.2.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.2.0.apk)**
(13.5 MB, sha256 `f5e202e58afe6574c80e7a2e77ec5ea7614a990aa7095480eaca7438440a05d9`)

Open the link on your phone and install the file. If Android asks, allow
installs from your browser or file manager. The same file is in this repo at
[`release/FrameGen-v1.2.0.apk`](release/FrameGen-v1.2.0.apk). It is signed
with the same key as earlier versions, so it installs over them.

**New in 1.2.0**
* **Optimized presets:**
  * Snapdragon 8 Elite (Galaxy S25), Balanced, Max smoothness, Best quality,
    and Battery saver.
  * On first launch, the preset for your chip is applied automatically: 8 Elite
    phones get 65 % resolution, LSFG performance mode, flow 50 % and 2x.
* **LSFG no longer generates frames you can't see.** With *Adaptive* on, the
  number of generated frames follows what the display can actually show. For
  example, at 4x with a 60 fps game on a 120 Hz screen, it now generates 1
  frame instead of 3.
* **GPU time in the performance overlay:** `game fps → output fps · GPU ms`.
  This shows whether the GPU is the bottleneck.
* **New look:** a *Liquid glass* theme with a slowly drifting colour background,
  frosted panels and a glossy Launch button, plus a true-black *AMOLED* theme.
  Switch on **Tuning → Appearance**.

**New in 1.1.0**
* **Lossless.dll import works with Direct3D-only DLLs.** Builds that ship only
  DXBC shaders are converted to Vulkan once, at import.
* **Launcher UI:** a game library with icons, a launch panel, and Tuning, LSFG,
  Setup and About pages on a side rail.
* **Wider GPU support for LSFG:** the shaders are rewritten automatically when
  the GPU lacks certain Vulkan features.

> **Testing status:**
> * The APK builds, passes Android lint with 0 errors, and is v2-signed with
>   16 KB-aligned native code.
> * **LSFG was run end to end with a real (DXBC-only) Lossless.dll** on a
>   desktop Vulkan driver. Its generated frames score **40–41 dB** against the
>   true in-between frame, versus 30 dB for a 50 % blend.
> * The built-in interpolator was checked the same way.
> * The UI was rendered with Robolectric to check the layout.
> * The app has **not yet been run on a physical Android device**. Please
>   report what you see on yours.

| Liquid glass (landscape) | Liquid glass (portrait) | AMOLED |
|---|---|---|
| ![Library, landscape](docs/screenshots/library-landscape.png) | ![Library, portrait](docs/screenshots/library-portrait.png) | ![Tuning, AMOLED](docs/screenshots/tuning-amoled.png) |

<sub>UI previews rendered with sample apps.</sub>

## Two ways to run it

| | Screen capture (no root) | Shizuku virtual display |
|---|---|---|
| Needs | Accessibility overlay **or** "Display over other apps" | [Shizuku](https://shizuku.rikka.app/) running |
| How it works | MediaProjection captures the game ("A single app"). Generated frames are shown in an overlay on top of the game. | The game runs on a private virtual display that renders straight into FrameGen. FrameGen shows it full screen and forwards touches and Back. |
| Latency | Capture + compositor pass | Lower: no screen capture, no overlay, no extra compositor pass |
| Bonus | – | Capture resolution also lowers the game's own render resolution |

### Screen capture mode
1. Turn on the **FrameGen overlay** accessibility service on the **Setup** page.
   Android only lets touches pass through a full-opacity overlay when it is an
   accessibility overlay.
   * Sideloaded app on Android 13+: if the switch is greyed out, open
     *App info → ⋮ → Allow restricted settings* first.
   * If Shizuku is running, use **Enable accessibility overlay via Shizuku** to skip that step.
   * Without accessibility, FrameGen falls back to a normal app overlay at 80 %
     opacity. That is the most Android allows while still passing touches through.
2. In the **Library**, pick your game and tap **Launch**. In the Android
   dialog, choose **"A single app"** and pick the same game.
   * Do **not** choose "Entire screen". FrameGen would capture its own overlay.
3. Stop or pause frame generation from the notification.

### Shizuku mode
1. Install and start Shizuku, then tap **Grant access** on the **Setup** page.
2. Switch the launch panel to **Shizuku**, pick your game in the **Library**
   and tap **Launch**. Orientation is set on the **Tuning** page.
3. Use the **⋮** button for pause, Back, and stop. Stopping moves the game back
   to the normal screen.

## Lossless Scaling (optional)
On the **LSFG** page, tap **Import Lossless.dll** and select `Lossless.dll`
from your own Steam copy (`steamapps/common/Lossless Scaling/Lossless.dll`).

FrameGen reads only the frame-generation shaders from it:
* **Newer DLLs** embed Vulkan SPIR-V, which is used directly.
* **Older or other builds** ship only Direct3D bytecode (DXBC). That is
  translated once with DXVK's DXBC compiler, the same translator lsfg-vk 1.0
  used. Every translated shader is checked against the descriptor layout
  LSFG binds.

The shaders are stored in app-private storage and FrameGen deletes its copy of
the DLL. Nothing is downloaded, bundled, or uploaded.

**GPU requirements for LSFG:**
* Android Vulkan 1.2, or Vulkan 1.1 with `VK_KHR_spirv_1_4`.
* If the GPU lacks `vulkanMemoryModel` or format-less storage writes, the
  shaders are rewritten to compatible forms automatically.

LSFG runs with:
* **Multiplier** 2x–6x.
* **Flow scale**: lower is faster.
* **Performance mode**: recommended on phones.
* **FP16 shaders**: used when the GPU supports them; FP32 is the fallback.

If the GPU lacks a feature the shaders need, FrameGen says so and falls back
to the built-in generator.

## Settings
* **Generator:** Auto (LSFG if imported) / LSFG only / Built-in only.
* **Capture resolution:** 50–100 %. Lower is cheaper. In Shizuku mode this is
  also the game's own render resolution.
* **Adaptive:** never queue more frames than the display can show. It picks
  evenly spaced LSFG frames, or lowers the built-in multiplier, instead of
  letting frames pile up and add latency.
* **Built-in quality:** motion-grid resolution of 15 / 25 / 35 %.
* **Advanced:** vsync-aligned presentation and swapchain pre-rotation. Turn
  pre-rotation off if the picture ever appears rotated.

## How it is built (and why it is fast)
* **One Vulkan device, one queue.** Capture import, LSFG or built-in
  generation, and presentation all run on the same queue. Ordering comes from
  submission order plus pipeline barriers. There is no cross-device copying,
  semaphore export, or `vkDeviceWaitIdle` per frame.
* **Zero-copy capture.** VirtualDisplay output lands in an `AImageReader`. Its
  `AHardwareBuffer`s are imported into Vulkan once and cached. Each frame
  costs one GPU copy into the generator's input, and the buffer goes straight
  back to the producer.
* **Built-in generator:**
  * A luma pyramid feeds hierarchical symmetric block matching, using
    coarse-level, neighbour, temporal and zero candidates plus a local window
    and quarter-texel refinement. A 3×3 vector median cleans up the result.
  * Each intermediate frame is warped **directly into the swapchain image**
    with per-pixel vector selection and occlusion fallback. There is no
    extra full-resolution pass.
* **LSFG backend:** a port of lsfg-vk 2.0's backend.
  * It reads the DLL's own SPIR-V, so no DXBC translator is needed.
  * It runs on the engine's device with internal images and fence-only
    synchronisation.
  * Before building pipelines, it checks every shader's SPIR-V capabilities
    against the GPU.
* **Pacing:**
  * Real-frame interval is tracked with an EMA, and vsync timestamps come from
    `AChoreographer`.
  * Frames are submitted mid-vsync so each lands on its own refresh.
  * Leftover generated frames are dropped as soon as a newer real frame
    arrives, so latency never builds up.
* **System:**
  * FIFO swapchain with pre-rotation, so the compositor does not need a rotation pass.
  * ADPF performance hints for the render thread.
  * The display is asked for its highest refresh mode.
  * Pipeline caches are kept on disk.

Source layout:
```
app/src/main/java/...     UI, capture service, overlay, accessibility, Shizuku service
app/src/main/cpp/engine/  Vulkan engine (capture, interpolator, presenter, pacing)
app/src/main/cpp/lsfg/    lsfg-vk backend port (GPL-3.0) + DXBC import
app/src/main/cpp/thirdparty/dxbc/  DXVK's DXBC -> SPIR-V compiler (zlib)
app/src/main/cpp/shaders/ GLSL for the built-in generator (compiled into generated/)
tools/                    shader compiler script, host tests (interpolator + LSFG)
```

## Building
Requirements: JDK 17+, Android SDK platform 37, NDK 28.2.13676358, CMake 3.22.1.
```sh
./gradlew assembleRelease
# APK: app/build/outputs/apk/release/app-release.apk
```
The release build is signed with the local debug key, so an APK you build
yourself is not signature-compatible with the one in `release/`. Uninstall
before switching between them, or set your own signing config.

After editing a shader, regenerate the embedded SPIR-V:
```sh
tools/compile_shaders.sh $ANDROID_HOME/ndk/28.2.13676358/shader-tools/linux-x86_64/glslc
```

### Host tests
`tools/host_test` runs the app's real GPU code on a desktop Vulkan driver, such
as Mesa's lavapipe. It uses synthetic scenes where a textured square and the
background move at known speeds.

**`interp_test`** checks the built-in generator:
* the recovered motion vectors;
* PSNR of the generated frame against the analytic ground truth, compared
  with a 50 % blend and with repeating the frame;
* bit-exact real-frame blits and the pre-rotation mapping.

| Scene | Motion vector (true) | Generated | 50 % blend | Repeat frame |
|---|---|---|---|---|
| Square 20 px/frame | 19.9, 5.9 (20, 6) | **36.3 dB** | 29.6 dB | 27.3 dB |
| Square 36 px/frame | 36.0, −10.3 (36, −10) | **30.7 dB** | 27.7 dB | 25.5 dB |

**`lsfg_test <Lossless.dll>`** checks the LSFG path:
* imports the DLL, including DXBC translation when needed;
* builds every LSFG pipeline and runs real frame generation, scored the same way.

With a DXBC-only Lossless.dll, performance and quality modes reach
**40–41 dB** (blend: 30.4 dB).

Environment switches simulate weaker GPUs and dump the prepared shaders for
`spirv-val`:
* `FG_NO_VMM=1`: no Vulkan memory model.
* `FG_NO_WRITE_NO_FORMAT=1`: no format-less storage writes.
* `FG_MAX_SPIRV=10400`: SPIR-V 1.4 maximum.
* `FG_DUMP_PREPARED=dir`: dump the prepared shaders.

All of these pass.

```sh
cmake -S tools/host_test -B /tmp/fg-host -G Ninja \
  -DVULKAN_INCLUDE=$ANDROID_HOME/ndk/28.2.13676358/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include
cmake --build /tmp/fg-host
VK_ICD_FILENAMES=/path/to/lvp_icd.json /tmp/fg-host/interp_test
VK_ICD_FILENAMES=/path/to/lvp_icd.json /tmp/fg-host/lsfg_test /path/to/Lossless.dll
```

**UI preview:** `./gradlew :app:testDebugUnitTest --tests '*ScreenshotTest*'`
renders every page in portrait and landscape to `app/build/screens/`.

## Platform limits
* Android does not let one app hook another app's Vulkan swapchain, so frames
  are captured after the game renders. This costs some latency compared to
  lsfg-vk on Linux. Shizuku mode keeps that overhead lowest.
* Content the game marks as secure (DRM video, some banking-style screens)
  is captured as black by Android.
* Some games refuse to run on a secondary display. Use screen capture mode for those.
* Screen capture and an accessibility overlay are not allowed on Google Play.
  FrameGen is meant to be sideloaded.

## Credits & license
* **lsfg-vk** by PancakeTAS and contributors: the LSFG backend is ported from
  its 2.0 backend (GPL-3.0).
* **Lossless Scaling** by THS: the LSFG shaders come from the user's own copy;
  none are distributed here.
* **DXVK's DXBC compiler** by Philip Rebohle and contributors (zlib license),
  vendored unmodified in `app/src/main/cpp/thirdparty/dxbc`. The snapshot comes
  from the GameNative/dxbc mirror of the PancakeTAS/dxbc extraction that
  lsfg-vk 1.0 used.
* **LSFG-Android** by FrankBarretta: the reference Android port that this
  project's design builds on (Android patches for lsfg-vk, and the
  accessibility-overlay approach).
* **Shizuku** by RikkaApps.
* The virtual-display flags and input injection follow the approach used by
  **scrcpy** (Genymobile).

FrameGen is licensed under the **GNU GPL v3.0** ([LICENSE](LICENSE)). The
`app/src/main/cpp/lsfg/` subtree keeps lsfg-vk's own license file, and
`app/src/main/cpp/thirdparty/dxbc/` keeps DXVK's zlib license.
