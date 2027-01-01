// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.os.Build;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.Iterator;
import java.util.List;
import java.util.Locale;

/** The Hyperframe actions the assistant may take, and the system prompt that explains them. */
final class AiTools implements AiClient.Tools {
    /** What the tools need from the app. All calls happen on the main thread. */
    interface Host {
        Prefs prefs();

        /** Launchable apps, or null while the library is still loading. */
        List<AppLibrary.App> apps();

        void selectApp(AppLibrary.App app);

        void openPage(String page);

        /** Settings changed: refresh the UI and push them to a running session. */
        void settingsChanged();

        /** Setup state: shizuku, accessibility overlay, overlay permission, notifications. */
        JSONObject setupStatus() throws JSONException;

        boolean lsfgImported();

        float displayRefreshRate();

        /** VR Boost profiles (Hyperframe VR); unused on phones. */
        VrBoost vrBoost();
    }

    static final String[] PRESET_IDS = {"snapdragon_8_elite", "balanced", "max_smoothness", "best_quality",
        "battery_saver", "gpu_heavy_games", "meta_quest", "dex_mode"};
    /** index = NativeEngine.PROCESSOR_* */
    private static final String[] PROCESSORS = {"gpu", "cpu_gpu", "cpu", "lsfg_cpu"};
    private static final String[] GENERATORS = {"auto", "lsfg", "builtin", "zerofg", "ghost", "extrapolate", "pan"};
    private static final String[] QUALITIES = {"fast", "balanced", "quality"};
    private static final String[] ZEROFG_FLOWS = {"auto", "50", "25", "12"};
    private static final String[] UPSCALER_IDS = {"bilinear", "fsr1", "sgsr", "lanczos", "gsr2"};
    private static final String[] CROSSHAIR_IDS = {"off", "cross", "dot", "circle"};
    private static final String[] AA_IDS = {"off", "fxaa", "taa"};
    private static final String[] ORIENTATIONS = {"landscape", "portrait", "current"};
    private static final String[] PAGES = BuildConfig.QUEST
            ? new String[] {"library", "vr_boost", "tuning", "lsfg", "setup", "about"}
            : new String[] {"library", "tuning", "lsfg", "setup", "about"};

    private final Host host;

    /** Tool definitions (they do not depend on the host). */
    static final JSONArray SPECS = new AiTools(null).specs();

    AiTools(Host host) {
        this.host = host;
    }

    static String systemPrompt() {
        return BuildConfig.QUEST ? questPrompt() + basePrompt() : basePrompt();
    }

    /** What is different in Hyperframe VR (Meta Quest 3 / 3S). */
    private static String questPrompt() {
        return "This is Hyperframe VR, running on a Meta Quest 3 or 3S headset (Horizon OS) as a 2D panel app.\n"
                + "- Immersive VR games cannot get frame generation: Quest lets no app insert frames into another "
                + "VR app, Meta's Space Warp only works in games built for it, and interpolation would add "
                + "latency that causes motion sickness. Say so plainly if asked.\n"
                + "- For VR games Hyperframe VR offers VR Boost: per-game overrides of the headset's render "
                + "settings, applied by restarting the game: refresh rate (72/90/120 Hz), render resolution in % "
                + "of 1680x1760 per eye (lower = the biggest fix for frame drops), fixed foveated rendering level "
                + "0-4 (higher = cheaper edges), dynamic foveation (the level becomes a maximum used only under "
                + "load) and CPU/GPU levels 0-5 (higher = faster, warmer, more battery). Overrides stay active for "
                + "all VR games until 'Reset headset' or a reboot. Use set_vr_boost to change the selected VR "
                + "game's profile; the user starts it with 'Boost & launch'. Good starting point for drops: "
                + "the stop_frame_drops preset, then lower resolution further (e.g. 75-80%).\n"
                + "- Flat (2D) Android games run on a private virtual display inside Hyperframe VR's panel and DO "
                + "get frame generation (LSFG or built-in, GPU/CPU processors) exactly like the phone app. Only "
                + "Shizuku mode exists on Quest. Started over USB from a computer, Shizuku must be started again "
                + "after every reboot.\n\n";
    }

    private static String basePrompt() {
        return "You are the assistant inside Hyperframe, an Android app that adds frame generation to games. "
                + "You help the user get smooth, stable frame rates: explain settings, diagnose low FPS, check "
                + "what still needs setting up, and change Hyperframe's settings for them.\n\n"
                + "How Hyperframe works:\n"
                + "- It captures the game's frames and inserts generated frames between them. The multiplier "
                + "(2x-6x) is output frames per real frame; adaptive pacing never queues more frames than the "
                + "display can show.\n"
                + "- Generators: LSFG (Lossless Scaling Frame Generation 3.1, best quality, available only after "
                + "the user imports Lossless.dll from their own purchased copy of Lossless Scaling on Steam) "
                + "Built-in (a lighter motion-compensated interpolator that always works) and ZeroFG (open-source "
                + "dense-flow generator, Vulkan 1.3 GPUs only, up to 4x; its flow scale sets the motion search size), Ghost (Ghostframe: block-matching "
                + "interpolation, any GPU, up to 4x) and Extrapolate (Ghostframe motion pushed past the newest "
                + "frame: no added latency, more artifacts on sudden motion, up to 4x) and Pan (one global camera "
                + "shift on the Ghostframe pyramid: cheapest, best for camera pans and scrolling, up to 4x). Auto uses LSFG when imported.\n"
                + "- Modes: Shizuku runs the game on a private virtual display (lowest latency, no capture dialog, "
                + "needs the Shizuku app running and permission granted; the capture resolution is also the "
                + "game's render resolution). Screen capture uses Android's single-app screen sharing plus an "
                + "overlay (the accessibility overlay is best; 'display over other apps' is a fallback capped at "
                + "80% opacity).\n"
                + "- Cost (GPU unless noted): LSFG high (motion estimation is about half of it), ZeroFG high, Ghost "
                + "medium, Pan low, Built-in low to medium; cpu/cpu_gpu processors move the motion search to 4 CPU "
                + "threads. Upscalers are GPU only: fsr1 low, sgsr lowest sharp option, lanczos low-medium, gsr2 "
                + "medium (best at 50% resolution and in motion, about equal to sgsr at 67%). fxaa/taa low, RCAS low. "
                + "The log line 'LSFG 4 GPU ms' gives per-stage GPU time.\n"
                + "- Cost drivers, biggest first: capture resolution, LSFG flow scale, LSFG quality mode "
                + "(performance mode is much cheaper), multiplier. Low base FPS (below ~30) gives poor results; "
                + "lowering resolution usually helps more than anything else. Phones throttle when hot.\n"
                + "- Processor: gpu runs everything on the GPU (needed for LSFG). In GPU-bound games (e.g. "
                + "Minecraft Java with shaders, or anything whose fps drops a lot when frame generation starts) "
                + "use cpu_gpu - the CPU does the motion search and the GPU only draws frames - or cpu, which "
                + "uses no GPU at all. Protect game FPS eases off automatically and gives the game GPU priority. "
                + "The performance readout's 'protecting game (N)' means it is easing off at level N of 4.\n"
                + "- Presets: gpu_heavy_games (CPU + GPU processor, 70%, 2x), snapdragon_8_elite (\"8 Elite+\" preset: 65% resolution, LSFG performance, flow 50%, "
                + "2x), balanced (80%, flow 60%, 2x), max_smoothness (75%, flow 50%, 3x), best_quality "
                + "(100%, LSFG quality, flow 75%, 2x - needs lots of GPU headroom), battery_saver (50%, flow 35%, "
                + "2x).\n\n"
                + "Rules:\n"
                + "- Call get_status before giving device-specific advice or diagnosing a problem.\n"
                + "- Change settings with the tools when the user asks for it or agrees; say briefly what you "
                + "changed. Settings apply immediately, even during a running session.\n"
                + "- You cannot start frame generation, grant permissions or import files: tell the user which "
                + "button to press (Launch button, Setup page, LSFG page).\n"
                + "- Never help obtain Lossless.dll other than from the user's own Lossless Scaling purchase.\n"
                + "- The background colour only shows with the Liquid glass theme (not AMOLED); "
                + "it can be changed with update_settings.\n"
                + "- Be concise and practical: short paragraphs or a few bullet points, no tables, no headings.";
    }

    // --- tool specs -------------------------------------------------------------------------

    @Override
    public JSONArray specs() {
        try {
            JSONArray a = new JSONArray();
            a.put(spec("get_status",
                    "Returns the device, the current Hyperframe settings, the selected game, setup state (Shizuku, "
                            + "overlay permissions), whether LSFG is imported and live/last-session performance stats.",
                    obj()));
            a.put(spec("apply_preset",
                    "Applies one of Hyperframe's optimized presets (resolution, LSFG flow/mode, multiplier, generator).",
                    obj().put("preset", enumProp("Preset to apply.", PRESET_IDS))
                            .put("__required", new JSONArray().put("preset"))));
            JSONObject settings = obj()
                    .put("mode", enumProp("Capture mode.", new String[] {"screen_capture", "shizuku"}))
                    .put("generator", enumProp("Frame generator.", GENERATORS))
                    .put("multiplier", intProp("Output frames per real frame.", 2, 6))
                    .put("render_scale_percent", intProp("Capture resolution in % of the screen.", 50, 100))
                    .put("upscaler", enumProp("Upscaler for frames captured below the screen resolution: "
                            + "bilinear (off), fsr1 (AMD), sgsr (Qualcomm GSR 1, cheapest on Adreno), lanczos, "
                            + "gsr2 (temporal GSR 2 fed by our own motion estimate, sharper on slow pans, costs more GPU). "
                            + "FSR 2+/DLSS/XeSS need game motion vectors and depth.", UPSCALER_IDS))
                    .put("anti_aliasing", enumProp("Anti-aliasing at capture resolution, low GPU cost; taa can soften fast motion.", AA_IDS))
                    .put("sharpness_percent", intProp("RCAS sharpening after upscaling in %, 0 = off.", 0, 100))
                    .put("vivid_colors_percent", intProp("Stronger colours in the shown picture in %, 0 = off. GPU paths only.", 0, 100))
                    .put("crosshair", enumProp("Aiming mark in the middle of the screen. Some competitive games forbid such overlays.", CROSSHAIR_IDS))
                    .put("free_memory_on_launch", boolProp("Shizuku mode: close cached background apps once the game has started."))
                    .put("lsfg_flow_scale_percent", intProp("LSFG optical flow resolution in %. The biggest LSFG GPU cost; 50 is the phone default.", 25, 100))
                    .put("lsfg_performance_mode", boolProp("LSFG performance shader set (cheaper)."))
                    .put("fp16", boolProp("Half-precision LSFG maths where safe (less GPU). Turn off only for artifacts."))
                    .put("builtin_quality", enumProp("Built-in generator motion quality.", QUALITIES))
                    .put("zerofg_flow_percent", enumProp("ZeroFG motion resolution. auto is about 25 and eases to 12 while the phone is hot.", ZEROFG_FLOWS))
                    .put("adaptive_pacing", boolProp("Never queue more frames than the display shows."))
                    .put("performance_overlay", boolProp("Show the fps / GPU time overlay."))
                    .put("vsync_align", boolProp("Align presentation to vsync."))
                    .put("pre_rotation", boolProp("Swapchain pre-rotation."))
                    .put("shizuku_orientation", enumProp("Virtual display orientation in Shizuku mode.", ORIENTATIONS))
                    .put("restart_game_on_launch", boolProp("Restart the game when launching in Shizuku mode."))
                    .put("processor", enumProp("Where frame generation runs: gpu (fastest, LSFG or built-in), "
                            + "lsfg_cpu (LSFG on the GPU while the game has headroom; when the game loses frames "
                            + "the CPU takes over the motion search - best for GPU-heavy games with Lossless.dll), "
                            + "cpu_gpu (CPU motion search on 4 threads + light GPU drawing), cpu (no GPU use at all, highest CPU). LSFG itself "
                            + "only runs on the GPU. Applies on the next launch.", PROCESSORS))
                    .put("protect_game_fps", boolProp("Ease off automatically and give the game GPU priority when "
                            + "frame generation costs the game frames."))
                    .put("background_color", new JSONObject().put("type", "string").put("description",
                            "Liquid glass background colour: \"aurora\" for the multi-colour default, or a hex "
                                    + "colour like \"#EF4444\". Convert colour names to hex yourself."));
            a.put(spec("update_settings",
                    "Changes individual Hyperframe settings. Only include the settings you want to change.", settings));
            a.put(spec("list_apps",
                    "Lists installed launchable apps (label, package, whether Android marks it as a game).",
                    obj().put("query", new JSONObject().put("type", "string")
                                    .put("description", "Optional case-insensitive filter on name or package."))
                            .put("games_only", boolProp("Only apps marked as games."))));
            a.put(spec("select_app", "Selects the game Hyperframe will launch.",
                    obj().put("package", new JSONObject().put("type", "string").put("description", "Package name."))
                            .put("__required", new JSONArray().put("package"))));
            if (BuildConfig.QUEST) {
                JSONObject vr = obj()
                        .put("preset", enumProp("Start from this preset (other fields then override it).",
                                VrProfile.PRESET_IDS))
                        .put("refresh_hz", new JSONObject().put("type", "integer")
                                .put("description", "0 = game default, or 72, 90, 120."))
                        .put("resolution_percent", new JSONObject().put("type", "integer")
                                .put("description", "0 = game default, or 50-150 (% of 1680x1760 per eye)."))
                        .put("foveation_level", new JSONObject().put("type", "integer")
                                .put("description", "-1 = game default, or 0 (off) to 4 (highest)."))
                        .put("dynamic_foveation", new JSONObject().put("type", "integer")
                                .put("description", "-1 = game default, 1 = on, 0 = off."))
                        .put("cpu_level", new JSONObject().put("type", "integer")
                                .put("description", "-1 = game default, or 0-5."))
                        .put("gpu_level", new JSONObject().put("type", "integer")
                                .put("description", "-1 = game default, or 0-5."));
                a.put(spec("set_vr_boost", "Changes the VR Boost profile of the selected VR game (takes effect "
                        + "the next time the user taps Boost & launch). Only include fields to change.", vr));
            }
            a.put(spec("open_page", "Shows a page of the Hyperframe app to the user.",
                    obj().put("page", enumProp("Page to open.", PAGES))
                            .put("__required", new JSONArray().put("page"))));
            return a;
        } catch (JSONException e) {
            throw new IllegalStateException(e);
        }
    }

    private static JSONObject obj() {
        return new JSONObject();
    }

    private static JSONObject spec(String name, String description, JSONObject props) throws JSONException {
        JSONArray required = props.optJSONArray("__required");
        props.remove("__required");
        JSONObject schema = new JSONObject().put("type", "object").put("properties", props);
        if (required != null) schema.put("required", required);
        return new JSONObject().put("name", name).put("description", description).put("schema", schema);
    }

    private static JSONObject enumProp(String description, String[] values) throws JSONException {
        JSONArray e = new JSONArray();
        for (String v : values) e.put(v);
        return new JSONObject().put("type", "string").put("enum", e).put("description", description);
    }

    private static JSONObject intProp(String description, int min, int max) throws JSONException {
        return new JSONObject().put("type", "integer").put("minimum", min).put("maximum", max)
                .put("description", description);
    }

    private static JSONObject boolProp(String description) throws JSONException {
        return new JSONObject().put("type", "boolean").put("description", description);
    }

    // --- execution ----------------------------------------------------------------------------

    @Override
    public AiClient.ToolOutcome run(String name, JSONObject input) {
        try {
            switch (name) {
                case "get_status": return ok(status(), null);
                case "apply_preset": return applyPreset(input);
                case "update_settings": return updateSettings(input);
                case "list_apps": return listApps(input);
                case "select_app": return selectApp(input);
                case "open_page": return openPage(input);
                case "set_vr_boost": return BuildConfig.QUEST ? setVrBoost(input) : fail("not available");
                default: return fail("unknown tool " + name);
            }
        } catch (JSONException e) {
            return fail("internal error: " + e.getMessage());
        }
    }

    private static AiClient.ToolOutcome ok(JSONObject json, String summary) {
        return new AiClient.ToolOutcome(json.toString(), summary, false);
    }

    private static AiClient.ToolOutcome fail(String message) {
        return new AiClient.ToolOutcome(JSONObject.quote(message), null, true);
    }

    JSONObject status() throws JSONException {
        Prefs p = host.prefs();
        JSONObject device = new JSONObject()
                .put("model", Build.MANUFACTURER + " " + Build.MODEL)
                .put("soc", Build.SOC_MODEL)
                .put("snapdragon_8_elite", Prefs.isSnapdragon8Elite())
                .put("android", Build.VERSION.RELEASE)
                .put("display_refresh_hz", Math.round(host.displayRefreshRate()));
        JSONObject s = new JSONObject()
                .put("mode", p.mode() == Prefs.MODE_SHIZUKU ? "shizuku" : "screen_capture")
                .put("generator", GENERATORS[Prefs.clamp(p.backend(), 0, GENERATORS.length - 1)])
                .put("multiplier", p.multiplier())
                .put("render_scale_percent", p.renderScalePercent())
                .put("upscaler", UPSCALER_IDS[p.upscaler()])
                .put("anti_aliasing", AA_IDS[p.aa()])
                .put("sharpness_percent", p.sharpnessPercent())
                .put("vivid_colors_percent", p.vibrancePercent())
                .put("crosshair", CROSSHAIR_IDS[p.crosshair()])
                .put("free_memory_on_launch", p.freeMemory())
                .put("lsfg_flow_scale_percent", p.lsfgFlowPercent())
                .put("lsfg_performance_mode", p.lsfgPerformance())
                .put("fp16", p.allowFp16())
                .put("builtin_quality", QUALITIES[p.builtinQuality()])
                .put("zerofg_flow_percent", ZEROFG_FLOWS[p.zerofgFlow()])
                .put("adaptive_pacing", p.adaptive())
                .put("performance_overlay", p.showHud())
                .put("vsync_align", p.vsyncAlign())
                .put("pre_rotation", p.preRotate())
                .put("shizuku_orientation", ORIENTATIONS[p.orientation()])
                .put("restart_game_on_launch", p.restartApp())
                .put("processor", PROCESSORS[p.processor()])
                .put("protect_game_fps", p.protectGame())
                .put("theme", p.theme() == Prefs.THEME_AMOLED ? "amoled" : "liquid_glass")
                .put("background_color", p.backgroundStyle() == Prefs.BG_AURORA ? "aurora"
                        : String.format("#%06X", p.backgroundColor() & 0xFFFFFF))
                .put("active_preset", p.preset() >= 0 && p.preset() < PRESET_IDS.length
                        ? PRESET_IDS[p.preset()] : "custom");
        JSONObject o = new JSONObject()
                .put("device", device)
                .put("settings", s)
                .put("selected_app", p.targetPackage().isEmpty() ? JSONObject.NULL
                        : new JSONObject().put("label", p.targetLabel()).put("package", p.targetPackage()))
                .put("lsfg_imported", host.lsfgImported())
                .put("running", MainActivity.sessionRunning())
                .put("setup", host.setupStatus());
        if (BuildConfig.QUEST) {
            o.put("headset", Build.MODEL);
            if (p.targetVr() && host.vrBoost() != null) {
                VrProfile vp = host.vrBoost().profile(p.targetPackage());
                o.put("selected_app_type", "vr_game").put("vr_boost", vp.toJson().put("summary", vp.summary()));
            } else if (!p.targetPackage().isEmpty()) {
                o.put("selected_app_type", "flat_app");
            }
        }
        String report = Hud.lastReport;
        if (report != null) {
            long ageS = (System.currentTimeMillis() - Hud.lastReportAt) / 1000;
            o.put("performance", new JSONObject().put("overlay_text", report).put("seconds_ago", ageS)
                    .put("note", "format: game fps -> output fps, generator xN, GPU ms per real frame, capture size, status"));
        } else {
            o.put("performance", "no stats yet (shown once a session ran with the performance overlay on)");
        }
        return o;
    }

    private AiClient.ToolOutcome applyPreset(JSONObject in) throws JSONException {
        String id = in.optString("preset", "");
        for (int i = 0; i < PRESET_IDS.length; i++) {
            if (PRESET_IDS[i].equals(id)) {
                host.prefs().applyPreset(i);
                host.settingsChanged();
                return ok(new JSONObject().put("ok", true).put("applied", id),
                        "Applied preset: " + Prefs.PRESET_NAMES[i]);
            }
        }
        return fail("unknown preset '" + id + "', use one of " + String.join(", ", PRESET_IDS));
    }

    private AiClient.ToolOutcome updateSettings(JSONObject in) throws JSONException {
        Prefs p = host.prefs();
        List<String> changed = new ArrayList<>();
        JSONArray rejected = new JSONArray();
        boolean tuning = false;
        Iterator<String> keys = in.keys();
        while (keys.hasNext()) {
            String k = keys.next();
            Object v = in.get(k);
            String err = null;
            switch (k) {
                case "mode": {
                    int m = indexOf(new String[] {"screen_capture", "shizuku"}, v);
                    if (m < 0) err = "expected screen_capture or shizuku";
                    else { p.putInt("mode", m == 1 ? Prefs.MODE_SHIZUKU : Prefs.MODE_PROJECTION); changed.add("mode " + v); }
                    break;
                }
                case "generator": {
                    int g = indexOf(GENERATORS, v);
                    if (g < 0) err = "expected auto, lsfg, builtin, zerofg, ghost, extrapolate or pan";
                    else { p.putInt("backend", g); changed.add("generator " + v); tuning = true; }
                    break;
                }
                case "multiplier": err = putRange(p, "multiplier", v, 2, 6, changed, "multiplier %dx"); tuning |= err == null; break;
                case "render_scale_percent": err = putRange(p, "renderScale", v, 50, 100, changed, "resolution %d%%"); tuning |= err == null; break;
                case "upscaler": {
                    int u = indexOf(UPSCALER_IDS, v);
                    if (u < 0) err = "expected bilinear, fsr1, sgsr, lanczos or gsr2";
                    else if (!Prefs.upscalerSupported(u, p.processor()))
                        err = v + " can't run here: it needs the GPU or CPU+GPU processor and Vulkan 1.1";
                    else { p.putInt("upscaler", u); changed.add("upscaler " + v); tuning = true; }
                    break;
                }
                case "anti_aliasing": {
                    int a = indexOf(AA_IDS, v);
                    if (a < 0) err = "expected off, fxaa or taa";
                    else { p.putInt("aa", a); changed.add("anti-aliasing " + v); tuning = true; }
                    break;
                }
                case "vivid_colors_percent": err = putRange(p, "vibrance", v, 0, 100, changed, "vivid colours %d%%"); tuning |= err == null; break;
                case "crosshair": {
                    int c = indexOf(CROSSHAIR_IDS, v);
                    if (c < 0) err = "expected off, cross, dot or circle";
                    else { p.putInt("crosshair", c); changed.add("crosshair " + v); }
                    break;
                }
                case "free_memory_on_launch": err = putBool(p, "freeMemory", v, changed, "free memory on launch"); break;
                case "sharpness_percent": err = putRange(p, "sharpness", v, 0, 100, changed, "sharpness %d%%"); tuning |= err == null; break;
                case "lsfg_flow_scale_percent": err = putRange(p, "lsfgFlow", v, 25, 100, changed, "flow scale %d%%"); tuning |= err == null; break;
                case "lsfg_performance_mode": err = putBool(p, "lsfgPerf", v, changed, "LSFG performance mode"); tuning |= err == null; break;
                case "fp16": err = putBool(p, "fp16", v, changed, "FP16"); tuning |= err == null; break;
                case "zerofg_flow_percent": {
                    int f = indexOf(ZEROFG_FLOWS, v);
                    if (f < 0) err = "expected auto, 50, 25 or 12";
                    else { p.putInt("zerofgFlow", f); changed.add("ZeroFG flow " + v); tuning = true; }
                    break;
                }
                case "builtin_quality": {
                    int q = indexOf(QUALITIES, v);
                    if (q < 0) err = "expected fast, balanced or quality";
                    else { p.putInt("builtinQuality", q); changed.add("built-in quality " + v); tuning = true; }
                    break;
                }
                case "adaptive_pacing": err = putBool(p, "adaptive", v, changed, "adaptive pacing"); tuning |= err == null; break;
                case "performance_overlay": err = putBool(p, "hud", v, changed, "performance overlay"); break;
                case "vsync_align": err = putBool(p, "vsync", v, changed, "vsync alignment"); tuning |= err == null; break;
                case "pre_rotation": err = putBool(p, "preRotate", v, changed, "pre-rotation"); tuning |= err == null; break;
                case "shizuku_orientation": {
                    int o = indexOf(ORIENTATIONS, v);
                    if (o < 0) err = "expected landscape, portrait or current";
                    else { p.putInt("orientation", o); changed.add("orientation " + v); }
                    break;
                }
                case "restart_game_on_launch": err = putBool(p, "restartApp", v, changed, "restart on launch"); break;
                case "processor": {
                    int pr = indexOf(PROCESSORS, v);
                    if (pr < 0) err = "expected gpu, lsfg_cpu, cpu_gpu or cpu";
                    else { p.putInt("processor", pr); changed.add("processor " + v); tuning = true; }
                    break;
                }
                case "protect_game_fps": err = putBool(p, "protectGame", v, changed, "protect game FPS"); tuning |= err == null; break;
                case "background_color": {
                    if (!(v instanceof String)) {
                        err = "expected \"aurora\" or a hex colour like #EF4444";
                    } else if ("aurora".equalsIgnoreCase(((String) v).trim())) {
                        p.setBackground(Prefs.BG_AURORA, p.backgroundColor());
                        changed.add("background Aurora");
                    } else {
                        Integer c = MainActivity.parseHex((String) v);
                        if (c == null) {
                            err = "expected \"aurora\" or a hex colour like #EF4444";
                        } else {
                            p.setBackground(Prefs.BG_CUSTOM, c);
                            changed.add(String.format("background #%06X", c & 0xFFFFFF));
                        }
                    }
                    break;
                }
                default: err = "unknown setting";
            }
            if (err != null) rejected.put(new JSONObject().put("setting", k).put("error", err));
        }
        if (tuning) p.markCustom();
        if (!changed.isEmpty()) host.settingsChanged();
        JSONObject res = new JSONObject().put("ok", rejected.length() == 0).put("changed", new JSONArray(changed));
        if (rejected.length() > 0) res.put("rejected", rejected);
        String summary = changed.isEmpty() ? null : "Changed " + String.join(", ", changed);
        return new AiClient.ToolOutcome(res.toString(), summary, changed.isEmpty() && rejected.length() > 0);
    }

    private static int indexOf(String[] values, Object v) {
        if (!(v instanceof String)) return -1;
        for (int i = 0; i < values.length; i++) if (values[i].equalsIgnoreCase((String) v)) return i;
        return -1;
    }

    private static String putRange(Prefs p, String key, Object v, int lo, int hi, List<String> changed, String fmt) {
        if (!(v instanceof Number)) return "expected an integer " + lo + "-" + hi;
        double d = ((Number) v).doubleValue();
        if (d < lo || d > hi || d != Math.rint(d)) return "must be an integer from " + lo + " to " + hi;
        p.putInt(key, (int) d);
        changed.add(String.format(Locale.US, fmt, (int) d));
        return null;
    }

    private static String putBool(Prefs p, String key, Object v, List<String> changed, String label) {
        if (!(v instanceof Boolean)) return "expected true or false";
        p.putBool(key, (Boolean) v);
        changed.add(label + ((Boolean) v ? " on" : " off"));
        return null;
    }

    private AiClient.ToolOutcome listApps(JSONObject in) throws JSONException {
        List<AppLibrary.App> apps = host.apps();
        if (apps == null) return fail("the app list is still loading, try again in a moment");
        String q = in.optString("query", "").trim().toLowerCase(Locale.ROOT);
        boolean games = in.optBoolean("games_only", false);
        JSONArray out = new JSONArray();
        int total = 0;
        for (AppLibrary.App a : apps) {
            if (games && !a.game) continue;
            if (!q.isEmpty() && !a.label.toLowerCase(Locale.ROOT).contains(q)
                    && !a.pkg.toLowerCase(Locale.ROOT).contains(q)) continue;
            total++;
            if (out.length() < 80) {
                JSONObject e = new JSONObject().put("label", a.label).put("package", a.pkg).put("game", a.game);
                if (BuildConfig.QUEST) e.put("vr", a.vr);
                out.put(e);
            }
        }
        return ok(new JSONObject().put("apps", out).put("total", total), null);
    }

    private AiClient.ToolOutcome selectApp(JSONObject in) throws JSONException {
        String pkg = in.optString("package", "");
        List<AppLibrary.App> apps = host.apps();
        if (apps == null) return fail("the app list is still loading, try again in a moment");
        for (AppLibrary.App a : apps) {
            if (a.pkg.equals(pkg)) {
                host.selectApp(a);
                return ok(new JSONObject().put("ok", true).put("selected", a.label), "Selected " + a.label);
            }
        }
        return fail("no launchable app with package '" + pkg + "' - use list_apps to find it");
    }

    private AiClient.ToolOutcome setVrBoost(JSONObject in) throws JSONException {
        Prefs p = host.prefs();
        if (!p.targetVr()) return fail("no VR game is selected - select one with select_app first (vr: true)");
        VrBoost vb = host.vrBoost();
        VrProfile prof = vb.profile(p.targetPackage());
        if (in.has("preset")) {
            int idx = indexOf(VrProfile.PRESET_IDS, in.get("preset"));
            if (idx < 0) return fail("unknown preset, use one of " + String.join(", ", VrProfile.PRESET_IDS));
            prof = VrProfile.preset(idx);
        }
        JSONArray rejected = new JSONArray();
        if (in.has("refresh_hz")) {
            int v = in.optInt("refresh_hz", -1);
            if (v == 0 || v == 72 || v == 90 || v == 120) prof.refreshHz = v;
            else rejected.put("refresh_hz must be 0, 72, 90 or 120");
        }
        if (in.has("resolution_percent")) {
            int v = in.optInt("resolution_percent", -1);
            if (v == 0 || (v >= 50 && v <= 150)) prof.resolutionPct = v;
            else rejected.put("resolution_percent must be 0 or 50-150");
        }
        if (in.has("foveation_level")) {
            int v = in.optInt("foveation_level", -2);
            if (v >= -1 && v <= 4) prof.foveation = v;
            else rejected.put("foveation_level must be -1 to 4");
        }
        if (in.has("dynamic_foveation")) {
            int v = in.optInt("dynamic_foveation", -2);
            if (v >= -1 && v <= 1) prof.dynamicFoveation = v;
            else rejected.put("dynamic_foveation must be -1, 0 or 1");
        }
        if (in.has("cpu_level")) {
            int v = in.optInt("cpu_level", -2);
            if (v >= -1 && v <= 5) prof.cpuLevel = v;
            else rejected.put("cpu_level must be -1 to 5");
        }
        if (in.has("gpu_level")) {
            int v = in.optInt("gpu_level", -2);
            if (v >= -1 && v <= 5) prof.gpuLevel = v;
            else rejected.put("gpu_level must be -1 to 5");
        }
        prof.sanitize();
        vb.save(p.targetPackage(), prof);
        host.settingsChanged();
        JSONObject res = new JSONObject().put("ok", rejected.length() == 0).put("profile", prof.summary());
        if (rejected.length() > 0) res.put("rejected", rejected);
        return new AiClient.ToolOutcome(res.toString(), "VR Boost for " + p.targetLabel() + ": " + prof.summary(), false);
    }

    private AiClient.ToolOutcome openPage(JSONObject in) throws JSONException {
        String page = in.optString("page", "");
        if (indexOf(PAGES, page) < 0) return fail("unknown page");
        host.openPage(page.toLowerCase(Locale.ROOT));
        return ok(new JSONObject().put("ok", true), "Opened " + page);
    }
}
