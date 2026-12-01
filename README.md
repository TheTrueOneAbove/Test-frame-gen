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

**Phones: [Download FrameGen-v1.5.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.5.1.apk)**
(13.7 MB, sha256 `64f1ce276e5617fabd90eec90ecd08d477e2248b421cbd71c2934ebbdb954fd1`)

**Meta Quest 3 / 3S: [Download FrameGenVR-v1.1.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.1.0.apk)**
(13.7 MB, sha256 `719a48703bc727afc43f46ba0bbe4faf7aa215d593f7ba738e3890762ef42ac4`) - see [FrameGen VR](#framegen-vr-meta-quest-3--3s) below.

Open the link on your phone and install the file. If Android asks, allow
installs from your browser or file manager. The same files are in this repo
under [`release/`](release/). Every FrameGen version is signed with the same
key, so it installs over the previous one. FrameGen VR is a separate app
(`io.github.thetrueoneabove.framegen.vr`) and can be installed next to it.

**All versions** (every one is also in [`release/`](release/) and on the
[Releases](https://github.com/TheTrueOneAbove/Test-frame-gen/releases) page once published):

| Version | APK | Highlights |
|---|---|---|
| 1.5.1 | [FrameGen-v1.5.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.5.1.apk) | fix: glass could keep redrawing after moving |
| 1.5.0 | [FrameGen-v1.5.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.5.0.apk) | CPU / CPU + GPU frame generation, protect game FPS |
| 1.4.0 | [FrameGen-v1.4.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.4.0.apk) | glass fixes, background colour |
| 1.3.0 | [FrameGen-v1.3.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.3.0.apk) | liquid glass, redesign, AI assistant |
| 1.2.0 | [FrameGen-v1.2.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.2.0.apk) | presets, adaptive LSFG, GPU timing |
| 1.1.0 | [FrameGen-v1.1.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.1.0.apk) | DXBC Lossless.dll support, launcher UI |
| 1.0.0 | [FrameGen-v1.0.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.0.0.apk) | first release |

FrameGen VR: [FrameGenVR-v1.1.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.1.0.apk) (VR-friendly menu),
[FrameGenVR-v1.0.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.0.0.apk) (first release).

To publish them all as GitHub releases, open **Actions → Publish releases → Run
workflow**. Versions that already have a release are skipped. FrameGen VR gets
its own releases (tags `vr-v1.0.0`, ...).

**New in 1.5.1**
* Fix: a liquid glass panel that moved (scrolling, animations) could, in rare
  cases, keep the screen redrawing every frame. Each movement now causes
  exactly one refresh.

**New in 1.5.0**
* **Choose where frame generation runs** (**Tuning → Processor**):
  * **GPU**: everything on the GPU, as before. Fastest, and the only option
    for LSFG.
  * **CPU + GPU**: the CPU cores find the motion; the GPU only draws each
    frame (one light pass, the same one needed to show any frame).
  * **CPU**: everything on the CPU, written straight to the screen. FrameGen
    uses no GPU time at all.

  Both CPU options use the built-in generator. A new **GPU-heavy games** preset
  sets CPU + GPU, 70 % resolution and 2x.
* **Fix for games that already use the whole GPU** (e.g. Minecraft Java with
  shaders), whose frame rate could collapse when FrameGen started. Until now
  every part of FrameGen ran on the GPU and fought the game for it. Now:
  * FrameGen's GPU work runs at **low priority**, so the game always goes first.
  * **Protect game FPS** (on by default) watches the game's own frame rate.
    If it drops while FrameGen is busy on the GPU, FrameGen eases off one step
    at a time: lighter LSFG, then fewer generated frames, then the built-in
    generator, then real frames only. Steps that don't help are undone, and
    quality comes back once the game has headroom again. The performance
    overlay shows `protecting game (N)` while it is easing off.

**New in 1.4.0**
* **Background colour, your choice.** With Liquid glass on, go to
  **Tuning → Appearance → Background**: pick Aurora (the multi-colour
  default), one of ten presets, or any colour with the hue, saturation and
  brightness sliders or a hex code. It changes live, and all the glass
  refracts the new colour. The assistant can change it too ("make the
  background red").
* **Liquid glass rendering fixes:**
  * Glass now refreshes every frame the background moves. Before, it could
    show an old frame or update in rectangular patches.
  * The Launch button and selected tiles no longer fade a little more each
    time they animate.
  * No more dark fringe on glass next to the screen edges: the background
    now extends past the edges, so there is real content to blur and bend.
  * Glass stays aligned with what is behind it during scale animations
    (opening the assistant, pressing buttons).
  * Glass renders at full resolution, so edges and refraction are crisp
    instead of soft or pixelated.

**New in 1.3.0**
* **Real liquid glass.** Every glass surface now renders what is behind it
  through a GPU lens shader (AGSL): the backdrop is blurred, bent outward along
  a curved bezel so it wraps around the rim, split into colour fringes like
  real glass, boosted in vibrancy and lit by a specular highlight. The
  assistant sheet refracts the page underneath it live.
* **Redesigned interface:** grouped settings lists, a consistent type scale,
  Material icons, a status capsule in the header, and segmented controls in
  the launch panel.
* **Smooth motion everywhere:** the background is driven by the display's
  vsync instead of a 20 fps timer and allocates nothing per frame. Page
  changes, the assistant sheet, buttons, library filtering and selection all
  animate with Material easing curves. "Remove animations" in Android's
  settings is respected.
* **AI assistant** (bottom-left button). Bring your own API key from
  Anthropic (Claude), OpenAI, Google Gemini, OpenRouter, Groq, Mistral,
  DeepSeek, xAI, Together, or any OpenAI-compatible server such as Ollama or
  LM Studio. Paste a key and the provider is detected for you. The assistant
  can read your device, settings and last session's performance, then apply
  presets, change settings, pick a game or open a page for you.
* **Fixes:**
  * In Shizuku mode, settings changed during a session now apply right away,
    and the launch button shows **Stop** while the session runs.
  * Library selection no longer redraws the whole grid (no icon flicker).
  * The notification permission is requested once, not on every start.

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
> * The UI was rendered with Android's real hardware renderer (via Robolectric)
>   to check the layout and the liquid-glass shader; a test checks that glass
>   blurs and refracts what is behind it.
> * The assistant's Anthropic and OpenAI-compatible protocols, tool loop,
>   retries and error handling are tested against a local mock server. It has
>   not been tried against the live services.
> * 1.2.0 has been used on a Galaxy S25. 1.3.0 to 1.5.0 have not been run on
>   a physical device yet. The CPU generator is tested on synthetic motion
>   (recovered vectors, quality vs. ground truth, timing); the glass fixes and
>   the low-priority GPU queue are covered by tests too. Please report what you see.

| Liquid glass (landscape) | Assistant (portrait) | AMOLED |
|---|---|---|
| ![Library, landscape](docs/screenshots/library-landscape.png) | ![Assistant, portrait](docs/screenshots/assistant-portrait.png) | ![Tuning, AMOLED](docs/screenshots/tuning-amoled.png) |

![Assistant over the library, landscape: the glass sheet refracts the page behind it](docs/screenshots/assistant-landscape.png)

![Custom background colour: library and the colour picker](docs/screenshots/custom-background.png)

<img src="docs/screenshots/processor.png" width="360" alt="Tuning: processor choice and Protect game FPS">

<sub>UI previews rendered with Android's hardware renderer (Robolectric) using sample apps and a sample conversation.</sub>

## FrameGen VR (Meta Quest 3 / 3S)

A separate app for the headset, built from the same code, running as a 2D panel
in Horizon OS (Android 14 based). It does two different things, because VR
games and flat games need different fixes.

**What Quest allows, and what it doesn't.** No app can insert generated frames
into an immersive VR game on Quest. The VR compositor belongs to the system,
other apps can't capture or draw over a VR app's eye images, and Meta's own
Application Space Warp only works in games built for it. Interpolating VR frames
would also add a frame of latency, which causes motion sickness. When a VR game
drops frames, Quest already re-projects your head movement (time warp). So
FrameGen VR fixes the *cause* of drops in VR games, and generates frames where
that is possible: flat games.

**New in FrameGen VR 1.1.0**
* **A menu made for the headset**:
  * Everything you can aim at reacts to the controller ray or your hand:
    tiles and list rows light up, and buttons and tiles lift slightly towards
    you (a static highlight only if animations are turned off).
  * Sized for arm's length: about 20 % larger text and hit targets, bigger
    library tiles, thicker sliders, and a labelled navigation rail.
  * The background drifts at half speed in the headset, which is calmer in VR.
* **In-game control bar**: point at the top of a running flat game and a large
  bar appears with **Pause / Resume frame generation**, **Back** and **Stop**.
  It hides 3 seconds after you look away, and touches go to the game whenever
  it is hidden. This replaces the phone app's small menu button.

**New in FrameGen VR 1.0.0**
* **VR Boost** for immersive VR games (**VR games** tab, **VR Boost** page):
  per-game render settings, applied when the game starts.
  * Render resolution (% of the 1680 x 1760 per-eye default): the biggest win
    against frame drops.
  * Fixed foveated rendering level (off to highest) and dynamic foveation (the
    level becomes a maximum used only under load).
  * Refresh rate (72 / 90 / 120 Hz) and CPU / GPU levels (0-5).
  * Presets: Stop frame drops (recommended), Battery saver, Balanced, Smooth
    120 Hz, Sharp, Game default.
  * **Boost & launch** stops the game, clears every override, sets the game's
    values and starts it. **Reset headset** clears all overrides, and **Check
    live values** shows what the headset currently uses.
* **Frame generation for flat (2D) Android games** (**Flat apps** tab): the
  game runs on a private display inside FrameGen VR's panel with LSFG or the
  built-in generator, on the GPU, CPU + GPU or CPU. This is the phone app's
  Shizuku mode, with a Meta Quest preset (full panel resolution, LSFG
  performance, flow 50 %, 2x).
* The assistant knows the Quest rules and can set VR Boost profiles.

**How VR Boost works.** It sets the headset's documented `debug.oculus.*`
system properties (`textureWidth`/`textureHeight`, `foveation.level`,
`foveation.dynamic`, `refreshRate`, `cpuLevel`, `gpuLevel`). Only the shell
user may set them, so FrameGen VR does it through Shizuku. Its helper accepts
only these keys and plain numbers. Games read the values when they start. They
stay active for **every** VR game until you tap Reset headset or reboot, and an
empty value means "the game's own setting". Some games choose their own
resolution and ignore the override. CPU / GPU levels 4-5 run the headset warmer
and drain the battery faster.

**Install and set up**
1. Turn on Developer mode for the headset in the Meta Horizon phone app, then
   restart the headset.
2. Install `FrameGenVR-v1.1.0.apk` and the Shizuku app with
   `adb install <file>.apk` (or SideQuest). Both appear under *Unknown sources*
   in the app library.
3. Start Shizuku: connect the headset to a computer, allow USB debugging, and
   run the command Shizuku shows under "Start via connected computer". Repeat
   after every reboot.
4. Open FrameGen VR, go to **Setup** and tap **Grant**.

> **Testing status (FrameGen VR):** it builds, passes lint and 42 unit /
> screenshot tests. The tests cover the exact property values each profile
> writes, the reset-then-apply order, the helper's allowlist, the panel UI at
> 1280 x 800 dp, pointer hover (highlight, lift) and the in-game control bar
> (appears only for the top of the game, buttons, auto-hide). It has **not been run on a Quest yet**. Two things only a
> headset can confirm: that Horizon OS lets Shizuku create the private display
> for flat games, and how much each VR Boost setting helps a given game.
> Please report what you see.

| Pointing at a game (hover) | VR Boost | VR Boost settings |
|---|---|---|
| ![VR library with a hovered tile](docs/screenshots/vr-hover.png) | ![VR Boost](docs/screenshots/vr-boost.png) | ![VR Boost settings](docs/screenshots/vr-boost-settings.png) |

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

## Assistant (optional)
Tap the sparkle button at the bottom left. The first time, choose a provider
and paste your API key (the provider is detected from the key's format), then
**Save and connect**. FrameGen checks the key, loads the provider's model list
and picks a suitable model, which you can change.

| Provider | Default model | Notes |
|---|---|---|
| Anthropic (Claude) | `claude-opus-5-5` | Messages API |
| OpenAI | `gpt-5-mini` | |
| Google Gemini | `gemini-2.5-flash` | Gemini's OpenAI-compatible endpoint |
| OpenRouter | `openrouter/auto` | any model OpenRouter offers |
| Groq, Mistral, DeepSeek, xAI, Together | provider's flagship chat model | |
| Custom | – | any OpenAI-compatible `/v1` server; plain `http://` only for `localhost` |

If the default model is not offered to your key, the best available one from
the provider's list is used instead. Models without tool support still answer;
they just tell you what to change instead of changing it.

What it can do: read your device, chip, display refresh rate, settings, setup
state and the last performance-overlay reading; apply presets; change any
tuning setting; list installed apps and select the game; open a page. It
cannot start frame generation, grant permissions or import files.

Privacy: the key is encrypted with an Android Keystore key and never leaves the
phone except in requests to the provider you chose. Nothing is sent until you
message the assistant; then the chat, FrameGen's settings and your device model
go to that provider. This is the only part of FrameGen that uses the internet.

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
* **Processor:** GPU / CPU + GPU / CPU (see "New in 1.5.0"). Applies on the
  next launch. If a game's frame rate drops a lot when FrameGen starts, the
  game needs the whole GPU: use CPU + GPU, or CPU.
* **Protect game FPS:** eases off automatically when FrameGen costs the game
  frames, and runs FrameGen's GPU work at low priority.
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
app/src/main/java/...     UI (liquid glass, assistant), capture service, overlay, accessibility, Shizuku service
app/src/main/cpp/engine/  Vulkan engine (capture, interpolator, presenter, pacing)
app/src/main/cpp/lsfg/    lsfg-vk backend port (GPL-3.0) + DXBC import
app/src/main/cpp/thirdparty/dxbc/  DXVK's DXBC -> SPIR-V compiler (zlib)
app/src/main/cpp/shaders/ GLSL for the built-in generator (compiled into generated/)
tools/                    shader compiler script, host tests (interpolator + LSFG)
```

## Building
Requirements: JDK 17+, Android SDK platform 37, NDK 28.2.13676358, CMake 3.22.1.
```sh
./gradlew assemblePhoneRelease   # FrameGen:    app/build/outputs/apk/phone/release/app-phone-release.apk
./gradlew assembleQuestRelease   # FrameGen VR: app/build/outputs/apk/quest/release/app-quest-release.apk
```
Both apps come from the same code: `phone` and `quest` product flavors.
Quest-only behaviour is switched on by `BuildConfig.QUEST`, and Quest-only
resources live in `app/src/quest/`.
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

**Tests and UI previews:** `./gradlew :app:testPhoneDebugUnitTest
:app:testQuestDebugUnitTest` runs the unit tests of both apps and renders their
pages (phone portrait/landscape, Quest panel) to `app/build/screens/`.

## Platform limits
* Android does not let one app hook another app's Vulkan swapchain, so frames
  are captured after the game renders. This costs some latency compared to
  lsfg-vk on Linux. Shizuku mode keeps that overhead lowest.
* Content the game marks as secure (DRM video, some banking-style screens)
  is captured as black by Android.
* Some games refuse to run on a secondary display. Use screen capture mode for those.
* Meta Quest: frames can't be added to immersive VR games by any app (see
  [FrameGen VR](#framegen-vr-meta-quest-3--3s)); FrameGen VR tunes them with VR
  Boost and generates frames for flat games.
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
* **VRTune** by JakkaLakka (MIT): FrameGen VR's VR Boost follows the same
  apply order (stop the game, clear, set, launch) and value conventions for
  Meta's documented Quest system properties. No code was copied.
* The virtual-display flags and input injection follow the approach used by
  **scrcpy** (Genymobile).

FrameGen is licensed under the **GNU GPL v3.0** ([LICENSE](LICENSE)). The
`app/src/main/cpp/lsfg/` subtree keeps lsfg-vk's own license file, and
`app/src/main/cpp/thirdparty/dxbc/` keeps DXVK's zlib license.
