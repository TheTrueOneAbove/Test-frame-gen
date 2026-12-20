# Product

<!-- impeccable:product-schema 1 -->

## Platform

android

## Users
Tinkerers on Android phones (Samsung Galaxy S25 class, Snapdragon/Adreno) who play games and want higher displayed frame rates. They spend real time in the app: comparing generators, presets, multipliers, root and GPU-clock options, and reading the log when something breaks. (Confirmed by the user.)

## Product Purpose
FrameGen captures a running game's frames and inserts generated frames between them, raising the frame rate you see. Success: the user can pick, compare and tune a generator quickly, see what the engine is actually doing (backend, fps, fallbacks), and diagnose crashes from the in-app log.

## Positioning
Several interchangeable frame-generation engines in one app (LSFG 3.1 and LSFG 4 via the user's own Lossless.dll, a built-in motion-compensated interpolator, ZeroFG, Ghost, low-latency extrapolation, Pan, CPU modes), with FSR 1 upscaling, Shizuku/root options and an AI assistant, all on-device.

## Operating Context
Opened before or between game sessions, often in a dim room, sometimes on a Samsung DeX monitor. An overlay HUD runs over the game. Root/Shizuku users toggle privileged options. Logs are viewed and shared from the app.

## Capabilities and Constraints
- Native Android Views built in Java code (no XML layouts for screens), Material 3 components, minSdk 34, targetSdk 37.
- Screens today: Setup, Tune (generator, presets, processor, capture, upscaling, LSFG, built-in, Shizuku, display, appearance, logs), LSFG (Lossless.dll), Library (installed games), VR Boost, Monitors (DeX), About; plus a floating AI assistant sheet.
- The Quest VR build shares the code but is out of scope for this redesign: it must keep working, unchanged in layout.
- Every feature stays; the redesign changes look and organisation, not function.

## Brand Commitments
- Name: FrameGen.
- The previous liquid-glass look is retired as the default. The user wants **real liquid glass** (true refraction of the content behind it, not a frosted tint) offered as an optional appearance.
- Must not feel plain or like stock Android settings.

## Evidence on Hand
No testimonials, benchmarks or press. Do not invent performance claims.

## Product Principles
1. Show the engine's truth: which backend is really running, and why it fell back.
2. Density for tinkerers: every option reachable within two taps, nothing hidden behind wizards.
3. Never cost the game frames: the UI stays light when a game is running.
4. Every feature stays available; organisation can change.

## Accessibility & Inclusion
48dp touch targets, ≥4.5:1 body contrast, sp text that follows the system font scale, respect Remove animations.
