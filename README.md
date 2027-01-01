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

**Phones: [Download FrameGen-v1.7.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.7.1.apk)**
(13.7 MB, sha256 `1b297152304c7909d1ec5bfbbd359364b07e68888503311f46e3c03aa775342a`)

**Meta Quest 3 / 3S: [Download FrameGenVR-v1.3.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.3.0.apk)**
(13.7 MB, sha256 `3ddbb16ed80f1a9b8f7ff433bdf17286fd9d4454cdfd39160702c6eb99f2cc28`) - see [FrameGen VR](#framegen-vr-meta-quest-3--3s) below.

Open the link on your phone and install the file. If Android asks, allow
installs from your browser or file manager. The same files are in this repo
under [`release/`](release/). FrameGen 1.0.0 to 1.7.0 are signed with the same
key, so each installs over the previous one; 1.7.1 uses a new key (see "New in
1.7.1"). FrameGen VR is a separate app
(`io.github.thetrueoneabove.framegen.vr`) and can be installed next to it.

**All versions** (every one is also in [`release/`](release/) and on the
[Releases](https://github.com/TheTrueOneAbove/Test-frame-gen/releases) page once published):

| Version | APK | Highlights |
|---|---|---|
| 1.7.1 | [FrameGen-v1.7.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.7.1.apk) | segmented controls take a flick, new signing key |
| 1.7.0 | [FrameGen-v1.7.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.7.0.apk) | rebuilt built-in generator, LSFG + CPU |
| 1.6.1 | [FrameGen-v1.6.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.6.1.apk) | redesigned menu: glass dock, animations, fixes |
| 1.6.0 | [FrameGen-v1.6.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.6.0.apk) | AMD FSR 1 upscaling, Samsung DeX, S25 + cooler DeX preset |
| 1.5.1 | [FrameGen-v1.5.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.5.1.apk) | fix: glass could keep redrawing after moving |
| 1.5.0 | [FrameGen-v1.5.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.5.0.apk) | CPU / CPU + GPU frame generation, protect game FPS |
| 1.4.0 | [FrameGen-v1.4.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.4.0.apk) | glass fixes, background colour |
| 1.3.0 | [FrameGen-v1.3.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.3.0.apk) | liquid glass, redesign, AI assistant |
| 1.2.0 | [FrameGen-v1.2.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.2.0.apk) | presets, adaptive LSFG, GPU timing |
| 1.1.0 | [FrameGen-v1.1.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.1.0.apk) | DXBC Lossless.dll support, launcher UI |
| 1.0.0 | [FrameGen-v1.0.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGen-v1.0.0.apk) | first release |

FrameGen VR: [FrameGenVR-v1.3.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.3.0.apk) (rebuilt built-in generator),
[FrameGenVR-v1.2.1.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.2.1.apk) (new controls and animations),
[FrameGenVR-v1.2.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.2.0.apk) (FSR 1 upscaling),
[FrameGenVR-v1.1.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.1.0.apk) (VR-friendly menu),
[FrameGenVR-v1.0.0.apk](https://raw.githubusercontent.com/TheTrueOneAbove/Test-frame-gen/main/release/FrameGenVR-v1.0.0.apk) (first release).

To publish them all as GitHub releases, open **Actions → Publish releases → Run
workflow**. Versions that already have a release are skipped. FrameGen VR gets
its own releases (tags `vr-v1.0.0`, ...).

**Next version (on `main`, no release yet)**
* **Settings per game.** Each game keeps its own mode and tuning and gets them
  back when you pick it. Turn it off under **Tuning → Per game**.
* **Recently played first** in the library.
* **Hide or show the stats overlay while playing**, from the notification or the
  in-game menu. The overlay and graph switches now apply to a running game.
* **Session average and 1 % low** in the performance overlay, and a summary of
  the last session (length, fps, battery temperature) at the top of **Tuning**.
* **Crosshair**: cross, dot or circle in four colours. Some competitive games
  forbid such overlays.
* **Vivid colours** (0–100 %): a vibrance boost in the final draw.
* **Free memory on launch** (Shizuku mode): closes cached background apps
  5 seconds after the game starts.
* **Search covers every app**, even with the Games filter on, and has a clear button.

**New in 1.7.1**
* **Segmented controls take a flick.** Letting go of a dragged thumb now carries
  the finger's speed into the spring and lands where the flick would coast to.
  Before, it snapped to the nearest option and stalled for a moment first.
* **New signing key.** This build is signed with a different key than 1.0.0 to
  1.7.0, so Android will not install it over them: uninstall FrameGen first
  (this clears its settings).

**New in 1.7.0**
* **The built-in generator, rebuilt for real games.** A new game-like test
  (`game_test`) found where the old generator broke, and each failure is fixed:
  * **HUDs, crosshairs, menus and text** used to be dragged along with the
    moving world, which made them wobble and smear. A pixel is now recognised as
    static when it matches in both frames and its content did not move with the
    scene. HUD quality went from about 30 dB to 36-47 dB.
  * **Lighting changes** (shader lighting, flicker, bloom, auto-exposure)
    threw the motion search off and broke the picture into blocks. Matching now
    ignores brightness changes: 23.6 → 32.0 dB, and badly wrong pixels went from
    4.5 % to 0.35 %.
  * **Coloured objects on a background of similar brightness** (for example a
    red enemy on green ground) were invisible to the motion search, which looked
    at brightness only. It now uses colour too, so fast enemies and projectiles
    stop splitting into two ghosts.
  * **Scene cuts, flashes and menus opening** produced a ghosted mix of two
    unrelated pictures. A new detector notices when most of the frame found no
    real match and shows the nearer real frame instead.
  * Fast small objects are searched more widely, and every pixel considers a
    wider ring of motion vectors.
  * The CPU + GPU and CPU processors get the same brightness-proof matching,
    static-HUD handling and scene-cut detection.
  ![Built-in generator before and after 1.7.0, on the game_test scenes](docs/generator-before-after.png)
* **New processor: LSFG + CPU** (**Tuning → Processor**). LSFG runs on the GPU
  while the game has GPU to spare. When the game starts losing frames, the CPU
  takes over finding the motion and the GPU only draws the frames. Once the game
  recovers, LSFG comes back. LSFG itself can only run on the GPU: it is
  Lossless Scaling's GPU shader pipeline. This mode makes it give way instead of
  costing the game frames. The "GPU-heavy games" preset now uses it. Without
  Lossless.dll it works like CPU + GPU.
* If frame generation seems to do nothing, check the performance overlay:
  * "protecting game (4)" means the game was below 24 fps and FrameGen stepped
    back to protect it.
  * "x1" means the display can't show more frames than the game already
    renders (adaptive pacing).

**New in 1.6.1**
* **A redesigned menu.**
  * Portrait: the page now uses the full width, with a floating glass dock at
    the bottom. The dock holds a launch bar (your game, how it will run, and
    Launch) and the navigation. Tap the game in the launch bar to slide out the
    mode and multiplier.
  * Pages scroll underneath the dock, so the glass shows the content passing
    behind it. Content fades out under the header instead of being cut off.
  * The assistant button moved into the header.
* **New glass controls**:
  * Every choice (mode, multiplier, generator, processor, theme...) is a glass
    pill with a lit thumb that springs to your pick. You can also drag it
    across, with a light haptic tick for each option.
  * The navigation highlight springs from tab to tab, and the tapped icon pops.
  * Buttons on the settings pages are glass, like the Launch button.
* **Smooth animations everywhere**:
  * Pages slide in from the direction of their tab, and their sections float
    in one after another.
  * The launch dock expands and collapses smoothly.
  * The library fills in tile by tile.
  * The chosen game and the chosen preset pop.
  * The status chip cross-fades when it changes.
  * The assistant grows out of the button that opened it.
* **Lighter on the battery**:
  * The animated background now redraws 30 times a second. Its colour fields
    move about a pixel per frame, so it looks the same, but on a 120 Hz screen
    the glass is re-rendered a quarter as often.
  * In battery saver it holds still.
* **Fixes**:
  * If the game window changed size and the capture surface couldn't be
    re-created, screen capture stopped silently. It now ends the session with
    a message.
  * A late Pause / Stop tap from the notification could start an idle service
    that showed a stale "Frame generation active" notification.
  * Snackbars no longer cover the navigation.

**New in 1.6.0**
* **AMD FSR 1 upscaling** (**Tuning → Upscaling**): when the game is captured
  below your screen resolution, FSR 1's edge-adaptive upscaler (EASU) rebuilds
  it at screen resolution, and its contrast-adaptive sharpening (RCAS) restores
  detail (**Sharpness** 0–100 %). It runs in the present pass on generated and
  real frames, with the GPU and CPU + GPU processors. In Shizuku mode the game
  itself renders fewer pixels, so a lower **Resolution** plus FSR gives the game
  more headroom. On the host test FSR beats plain bilinear scaling by 0.8 dB at
  67 % and 1.4 dB at 50 %. "Protect game FPS" switches it off at its higher
  levels.
  * **DLSS and XeSS are not included**: DLSS needs NVIDIA's tensor cores and
    SDK, and XeSS's SDK is for Windows PC GPUs. Neither can run on a phone, and
    FrameGen won't put fake labels on another upscaler. FSR 1 is AMD's open
    (MIT) upscaler that runs on any GPU. FSR 2 / 3 need the game's own depth and
    motion vectors, which a captured frame doesn't have.
* **Samsung DeX** (Shizuku mode, see [Samsung DeX](#samsung-dex)):
  * The game window opens full size on the DeX monitor and can be resized.
  * The game renders for the monitor's resolution (times **Resolution**),
    whatever the window size, and FSR scales it to the window.
  * Mouse clicks and drags reach the game as touches, right click is Back,
    the wheel scrolls, and keyboard keys go to the game.
  * **Tuning → Monitor · Samsung DeX** shows the refresh rates Android offers
    for the monitor, and can ask for the fastest one through Shizuku.
  * Hover highlights for the mouse, and Samsung's keep-alive settings so the
    app survives switching between phone and DeX.
* **Preset "DeX mode"**: for an 8 Elite+ phone with an
  active cooler (e.g. RedMagic Cooler) on a 1080p 120 Hz monitor. The game
  renders at about 720p (67 %), FSR brings it to 1080p, LSFG performance at
  flow 60 % and 2x targets 120 fps from 60. GPU processor, protect game FPS on.
* Every preset below 100 % resolution now turns FSR on.
* The performance overlay shows **FSR** while frames are being upscaled.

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
  * 8 Elite+, Balanced, Max smoothness, Best quality,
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
> * 1.2.0 has been used on a Galaxy S25. 1.3.0 to 1.7.1 have not been run on
>   a physical device yet. The CPU generator is tested on synthetic motion
>   (recovered vectors, quality vs. ground truth, timing); the glass fixes and
>   the low-priority GPU queue are covered by tests too. Please report what you see.
> * FSR 1 runs on lavapipe in `fsr_test`: quality against a real high-res
>   render, the generated-frame path, pre-rotation and letterbox. DeX
>   detection, monitor sizing, mouse-to-touch input and the DeX preset are
>   unit-tested. DeX itself and the 120 Hz request need a Galaxy phone and a
>   monitor, so they have not been tried on hardware.

| Library | Dock expanded | Tuning presets | This device |
|---|---|---|---|
| ![Library](docs/screenshots/library.png) | ![Dock expanded: mode, frame multiplier, cadence](docs/screenshots/dock.png) | ![Tuning presets](docs/screenshots/tuning.png) | ![Device card and processor choice](docs/screenshots/device.png) |

| Lossless Scaling | Setup | About | Assistant |
|---|---|---|---|
| ![Lossless Scaling page](docs/screenshots/lsfg.png) | ![Setup](docs/screenshots/setup.png) | ![About](docs/screenshots/about.png) | ![Assistant](docs/screenshots/assistant.png) |

<sub>Captured on an Android 14 emulator (x86_64, software GPU), so the device card shows the emulator's chip and the liquid glass renders without hardware blur.</sub>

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

**New in FrameGen VR 1.3.0**
* The rebuilt built-in generator of FrameGen 1.7.0 for flat games: static HUDs
  and text stay sharp, lighting changes no longer break the picture into
  blocks, coloured objects are tracked, and scene cuts show a real frame
  instead of a ghost.

**New in FrameGen VR 1.2.1**
* The new glass choice controls and animations of FrameGen 1.6.1 (springing
  selection, sliding pages, the assistant growing out of its button), the
  lighter background animation, and the screen-capture fixes.

**New in FrameGen VR 1.2.0**
* **AMD FSR 1 upscaling** for flat games (**Tuning → Upscaling**), the same
  as in FrameGen 1.6.0: lower the resolution so the game renders fewer pixels,
  and FSR upscales and sharpens it for the panel.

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
2. Install `FrameGenVR-v1.3.0.apk` and the Shizuku app with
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
3. Stop or pause frame generation, or hide the stats, from the notification.

### Shizuku mode
1. Install and start Shizuku, then tap **Grant access** on the **Setup** page.
2. Switch the launch panel to **Shizuku**, pick your game in the **Library**
   and tap **Launch**. Orientation is set on the **Tuning** page.
3. Use the **⋮** button for pause, Back, and stop. Stopping moves the game back
   to the normal screen.

### Root
* **No Shizuku app needed:** with the [Sui](https://github.com/RikkaApps/Sui)
  module (Magisk or KernelSU), Shizuku mode works as is. Starting Shizuku with
  root also works. The **Setup** page then shows "Ready · root".
* **Max GPU clocks (root)** (Tuning → Processor): sets the GPU governor to
  `performance` while frame generation runs, so frames don't wait for the GPU to
  ramp up. The old governor comes back when the session stops. It only writes
  governor names that the kernel lists as available. It uses more battery and
  heat.

## Samsung DeX
FrameGen works on a DeX monitor in **Shizuku mode**. Open FrameGen on the
monitor, pick the game and tap **Launch**:
* The game window opens as large as the monitor allows. You can resize it,
  and the picture stays sharp because FSR scales to the window.
* The game renders for the monitor's resolution times **Resolution**, e.g.
  1280 × 720 at 67 % on a 1080p monitor.
* Mouse: left click and drag touch the game, right click is Back, and the
  wheel scrolls. Turn off **Tuning → Shizuku mode → Mouse clicks as touch** for
  games with their own mouse support. Keyboard keys go to the game, while
  volume, media and DeX's own shortcuts stay with Android.

**120 Hz on DeX.** FrameGen does everything an app can to get the fastest
refresh on the monitor:
* The game window asks Android for the monitor's fastest mode and frame rate.
* **Request max refresh rate** (in **Tuning → Monitor · Samsung DeX** and in
  the game's **⋮** menu) goes further through Shizuku. It runs Android's
  `cmd display set-user-preferred-display-mode` for the monitor, then checks
  whether the monitor really switched. **Reset** removes the request.

Galaxy owners report that One UI's DeX keeps external monitors at 60 Hz on the
S25 series, with no refresh option in DeX
([Samsung Members](https://r1.community.samsung.com/t5/galaxy-s/samsung-dex-limitado-a-60-hz-em-monitor-externo-galaxy-s25/td-p/36711191),
[Samsung Community](https://eu.community.samsung.com/t5/galaxy-s25-series/dex-120-hz/td-p/12432277)).
If Android only offers 60 Hz modes for the monitor, the Monitor section says so.
Shizuku has ADB-level rights, not root, so it can't lift a cap built into One
UI. Frame generation then fills every refresh the monitor accepts, and adaptive
pacing never sends more frames than it shows.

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

**LSFG 4** (Lossless Scaling 3.3 and newer): turn on **Tune → LSFG → LSFG 4
model**. Re-import the DLL after updating Lossless Scaling. LSFG 4 needs
format-less storage writes; if the DLL or GPU lacks it, FrameGen uses 3.1 and
the status line says which model is running.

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
* **Processor:** GPU / LSFG + CPU / CPU + GPU / CPU (see "New in 1.5.0" and
  "New in 1.7.0"). Applies on the next launch. If a game's frame rate drops a
  lot when FrameGen starts, the game needs the whole GPU. Use LSFG + CPU
  (LSFG when possible, the CPU otherwise), CPU + GPU, or CPU.
* **Protect game FPS:** eases off automatically when FrameGen costs the game
  frames, and runs FrameGen's GPU work at low priority.
* **Generator:** Auto (LSFG if imported) / LSFG only / Built-in only / ZeroFG / Ghost.
  ZeroFG is the open-source [ZeroFG](https://github.com/ZeroFGLabs/ZeroFG)
  dense-flow generator. It needs a Vulkan 1.3 GPU and generates up to 4x;
  without one FrameGen uses the built-in generator and says why.
  Its **Flow scale** sets the size of the optical-flow search: 50, 25 or 12 % of
  the picture, or Auto (about 25 %, and 12 % while Android reports moderate
  throttling or worse).
  Ghost is a GLSL port of [ghostframe](https://github.com/Lyamon4/ghostframe):
  a luma pyramid, a bilateral block search on the in-between frame's grid at
  reduced resolution, and a per-pixel compose. It runs on any GPU, up to 4x.
* **Low latency** (with Ghost): predicts frames past the newest one along the
  same motion field instead of waiting for the next real frame. No frame is
  held back, so no latency is added; sudden motion shows more artifacts.
* **Camera motion only** (with Ghost, the "Pan" generator): finds one shift for
  the whole picture, coarse to fine on the same pyramid, and moves both frames
  along it. Where they still disagree (objects moving on their own) it shows
  the nearer real frame instead of a smear. It is the cheapest generator, up to
  4x. The idea of a global-motion pass comes from
  [win-fg](https://github.com/The412Banner/win-fg); that repo has no license,
  so this is a clean-room implementation and none of its code is used.
* **Capture resolution:** 50–100 %. Lower is cheaper. In Shizuku mode this is
  also the game's own render resolution.
* **Upscaling:** AMD FSR 1 on/off and its sharpness (0–100 %). FSR only works
  while the capture is smaller than the picture on screen; at 100 % the frame
  is shown 1:1.
* **Vivid colours:** strengthens dull colours more than vivid ones. Applied when
  the GPU draws the picture, so not with the CPU processor.
* **Crosshair:** style, colour and size of an aiming mark in the screen centre.
* **Free memory on launch** (Shizuku mode): runs `am kill-all` 5 seconds after
  the game starts, when the game itself is in front.
* **Mouse clicks as touch** (Shizuku mode): mouse and DeX input for touch games.
* **Monitor · Samsung DeX:** refresh rates of connected monitors, plus Request
  max refresh rate / Reset (Shizuku).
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
app/src/main/cpp/thirdparty/zerofg/  ZeroFG 1.3.0 generator (Apache-2.0 OR GPL-2.0-or-later)
app/src/main/cpp/thirdparty/ghostframe/  ghostframe WGSL reference + LICENSE (MIT); GLSL port in shaders/ghost_*.comp
app/src/main/cpp/shaders/ GLSL for the built-in generator (compiled into generated/);
                          sgsr1*.glsl/.frag and gsr2_upscale.frag are ports of Qualcomm's
                          snapdragon-gsr shaders (BSD-3-Clause, Copyright (c) 2024-2025
                          Qualcomm Innovation Center, Inc.; header kept in each file)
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
| Square 20 px/frame | 19.9, 5.7 (20, 6) | **42.9 dB** | 29.6 dB | 27.3 dB |
| Square 36 px/frame | 36.0, −10.1 (36, −10) | **36.0 dB** | 27.7 dB | 25.5 dB |

**`zerofg_test`** runs ZeroFG through the app's Vulkan context on the 20
px/frame scene: about 40–42 dB against 30–31 dB for a blend (lavapipe). At 36
px/frame on 640x360 it falls back to a blend. Every flow scale must pass;
`ZEROFG_BIG=1` runs at 1280x720 and `ZEROFG_COMPAT=1` uses the path the app
takes on Adreno. With both, compared with 25 %, 50 % costs about 1.7x and
scores 1 dB higher, and 12 % costs about 20 % less and scores 2 dB lower
(lavapipe, a CPU renderer: a phone GPU will differ).

**`ghost_test`** runs Ghost and Low latency on the same scene (lavapipe):
interpolation scores 41–43 dB against 30–31 dB for a blend; extrapolating
0.25–0.75 frames ahead scores 32–38 dB against 26–30 dB for repeating the
newest frame.
`ghost_test pan` runs Camera motion only on a scene where the whole picture moves
14,-5 px/frame and a square moves on its own: 34–38 dB against 24–27 dB for a
blend.

**`game_test`** runs the built-in generator on game-like content:
* a textured world with buildings and lit windows;
* a static HUD (health bar, minimap, crosshair, text);
* fast enemies, a parallax sky, lighting flicker and grain, a turning camera
  and a scene cut.

It reports quality overall and on the HUD only, and the share of badly wrong
pixels (more than 48/255 off). Each scene must beat blending by 4 dB, keep the
HUD above 33 dB, and break less than 1.5 % of the pixels. After a cut the
output must be a real frame.

| Scene | Generated | 50 % blend | Repeat | HUD (gen / blend) | Badly wrong (gen / repeat) |
|---|---|---|---|---|---|
| Pan + HUD + enemies | **32.7 dB** | 24.1 dB | 22.1 dB | 39.5 / 68.5 dB | 0.48 % / 6.7 % |
| Fast pan, 36 px/frame | **29.6 dB** | 22.4 dB | 20.0 dB | 36.3 / 59.7 dB | 1.15 % / 10.6 % |
| Parallax | **33.4 dB** | 25.6 dB | 23.5 dB | 35.7 / 66.6 dB | 0.38 % / 4.9 % |
| Lighting flicker + grain | **32.0 dB** | 24.3 dB | 22.1 dB | 42.7 / 69.6 dB | 0.35 % / 5.9 % |
| Camera turn, 2°/frame | **33.6 dB** | 25.6 dB | 23.3 dB | 42.9 / 73.1 dB | 0.39 % / 5.6 % |
| Scene cut | **real frame** | ghost | – | – | 0 % |

Before 1.7.0 the same test gave 31.4 / 28.9 / 32.9 / **23.6** / 31.9 dB and a
ghosted frame (19 dB) after the cut. The HUD scored about 30 dB.

**`fsr_test`** checks FSR 1 as the presenter runs it. It renders a scene with
hard-edged shapes, thin lines and text-like bars at a low and at the target
resolution (supersampled), then compares the upscales with the real
high-resolution render:

| Upscale to 1440 × 810 | Bilinear | FSR EASU | FSR EASU + RCAS 80 % |
|---|---|---|---|
| from 960 × 540 (67 %) | 30.60 dB | 31.37 dB | **31.39 dB** |
| from 720 × 405 (50 %) | 29.35 dB | 30.74 dB | **30.77 dB** |

It also checks three things:
* The generated-frame path matches the real-frame path exactly. That path
  runs the warp at source resolution, then FSR.
* The pre-rotated output matches exactly.
* The letterbox bars stay black.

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
VK_ICD_FILENAMES=/path/to/lvp_icd.json /tmp/fg-host/fsr_test
VK_ICD_FILENAMES=/path/to/lvp_icd.json /tmp/fg-host/game_test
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
* DLSS and XeSS can't run on Android (NVIDIA / Intel hardware and SDKs). FSR
  2 / 3 need the game's depth and motion vectors. FrameGen uses FSR 1, which
  only needs the frame.
* Samsung DeX: One UI decides the monitor's refresh rate. Reportedly it is 60
  Hz on the S25 series, and no app can raise it without root (see
  [Samsung DeX](#samsung-dex)).
* Screen capture and an accessibility overlay are not allowed on Google Play.
  FrameGen is meant to be sideloaded.

## Credits & license
* **lsfg-vk** by PancakeTAS and contributors: the LSFG backend is ported from
  its 2.0 backend (GPL-3.0).
* **ARMSX3** (from Eden PR #4263 by Camille LaVey), GPL-2.0-or-later: the LSFG 4
  pass graph and descriptor layouts in
  `app/src/main/cpp/lsfg/backend/src/shaderchains/lsfg4.cpp` are ported from its
  `Lsfg4Chain.cpp`.
* **Lossless Scaling** by THS: the LSFG shaders come from the user's own copy;
  none are distributed here.
* **DXVK's DXBC compiler** by Philip Rebohle and contributors (zlib license),
  vendored unmodified in `app/src/main/cpp/thirdparty/dxbc`. The snapshot comes
  from the GameNative/dxbc mirror of the PancakeTAS/dxbc extraction that
  lsfg-vk 1.0 used.
* **LSFG-Android** by FrankBarretta: the reference Android port that this
  project's design builds on (Android patches for lsfg-vk, and the
  accessibility-overlay approach).
* **ZeroFG** 1.3.0 by ZeroFG Labs (Apache-2.0 OR GPL-2.0-or-later, used here
  under GPL-2.0-or-later), vendored in
  `app/src/main/cpp/thirdparty/zerofg` with its license files and ATTRIBUTION.md.
  Local change: `Interpolator::Resize` takes an optional flow level.
* **ghostframe** by Alim (Lyamon4) (MIT): its WGSL shaders are ported to GLSL in
  `app/src/main/cpp/shaders/ghost_*.comp`; the originals and the license are in
  `app/src/main/cpp/thirdparty/ghostframe`. The extrapolation mode is FrameGen's.
* **AMD FidelityFX Super Resolution 1** (MIT, Copyright (c) 2021 Advanced
  Micro Devices, Inc.): EASU and RCAS are ported to GLSL in
  `app/src/main/cpp/shaders/easu.frag` and `rcas.frag`, with AMD's license notice.
* **Shizuku** by RikkaApps.
* **VRTune** by JakkaLakka (MIT): FrameGen VR's VR Boost follows the same
  apply order (stop the game, clear, set, launch) and value conventions for
  Meta's documented Quest system properties. No code was copied.
* The virtual-display flags and input injection follow the approach used by
  **scrcpy** (Genymobile).

FrameGen is licensed under the **GNU GPL v3.0** ([LICENSE](LICENSE)). The
`app/src/main/cpp/lsfg/` subtree keeps lsfg-vk's own license file, and
`app/src/main/cpp/thirdparty/dxbc/` keeps DXVK's zlib license.
