// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.Manifest;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Insets;
import android.graphics.drawable.Drawable;
import android.media.projection.MediaProjectionConfig;
import android.media.projection.MediaProjectionManager;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.Editable;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

import androidx.appcompat.app.AppCompatActivity;
import androidx.core.widget.ImageViewCompat;
import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.button.MaterialButtonToggleGroup;
import com.google.android.material.chip.Chip;
import com.google.android.material.chip.ChipDrawable;
import com.google.android.material.chip.ChipGroup;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.navigationrail.NavigationRailView;
import com.google.android.material.progressindicator.LinearProgressIndicator;
import com.google.android.material.snackbar.Snackbar;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.HashMap;
import java.util.Map;

import rikka.shizuku.Shizuku;

/** Launcher-style home: app library, launch panel and settings pages. */
public final class MainActivity extends AppCompatActivity {
    private static final int REQ_PROJECTION = 1;
    private static final int REQ_DLL = 2;
    private static final int REQ_NOTIFICATIONS = 3;
    private static final String REPO_URL = "https://github.com/TheTrueOneAbove/Test-frame-gen";

    private final Handler handler = new Handler(Looper.getMainLooper());
    private Prefs prefs;
    private UiKit ui;
    private View root;
    private FrameLayout pageContainer;
    private NavigationRailView rail;
    private final Map<Integer, View> pages = new HashMap<>();
    private int currentPage = R.id.nav_library;

    // launch panel
    private View launchPanel;
    private ImageView selIcon;
    private TextView selName;
    private TextView selDetail;
    private MaterialButton launchButton;
    private TextView launchHint;
    private MaterialButtonToggleGroup modeGroup;
    private ChipGroup multiplierChips;
    private TextView headerSubtitle;
    private LinearLayout statusPills;

    // library
    private AppLibrary.Adapter adapter;
    private TextView libraryCount;
    private TextView libraryEmpty;
    private Chip gamesChip;
    private boolean libraryLoaded;

    // LSFG page
    private TextView lsfgStatus;
    private LinearProgressIndicator lsfgProgress;
    private boolean importing;

    // setup page
    private LinearLayout setupColumn;

    // appearance / presets
    private Glass.LiquidBackground background;
    private final java.util.List<View> presetRows = new java.util.ArrayList<>();
    private boolean presetJustApplied;

    private final Shizuku.OnRequestPermissionResultListener shizukuListener =
            (code, result) -> runOnUiThread(this::refresh);
    private final Shizuku.OnBinderReceivedListener binderListener = () -> runOnUiThread(this::refresh);
    private final Shizuku.OnBinderDeadListener binderDeadListener = () -> runOnUiThread(this::refresh);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        prefs = new Prefs(this);
        if (prefs.theme() == Prefs.THEME_AMOLED) setTheme(R.style.AppTheme_Amoled);
        super.onCreate(savedInstanceState);
        presetJustApplied = prefs.applyDefaultPresetOnce();
        ui = new UiKit(this);
        setContentView(R.layout.activity_main);

        root = findViewById(R.id.root);
        background = new Glass.LiquidBackground(this);
        root.setBackground(background);
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return WindowInsets.CONSUMED;
        });

        headerSubtitle = findViewById(R.id.header_subtitle);
        statusPills = findViewById(R.id.status_pills);
        pageContainer = findViewById(R.id.page_container);
        rail = findViewById(R.id.nav_rail);
        rail.setOnItemSelectedListener(item -> {
            showPage(item.getItemId());
            return true;
        });

        setupLaunchPanel();
        if (savedInstanceState != null)
            currentPage = savedInstanceState.getInt("page", R.id.nav_library);
        rail.setSelectedItemId(currentPage);
        showPage(currentPage);

        if (presetJustApplied) {
            root.post(() -> snack("Applied optimized settings: "
                    + Prefs.PRESET_NAMES[Math.max(0, prefs.preset())]));
        }

        Shizuku.addRequestPermissionResultListener(shizukuListener);
        Shizuku.addBinderReceivedListenerSticky(binderListener);
        Shizuku.addBinderDeadListener(binderDeadListener);
        if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATIONS);
    }

    @Override
    protected void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putInt("page", currentPage);
    }

    @Override
    protected void onDestroy() {
        Shizuku.removeRequestPermissionResultListener(shizukuListener);
        Shizuku.removeBinderReceivedListener(binderListener);
        Shizuku.removeBinderDeadListener(binderDeadListener);
        handler.removeCallbacksAndMessages(null);
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        background.start();
        refresh();
    }

    @Override
    protected void onPause() {
        background.stop();
        super.onPause();
    }

    // --- navigation ------------------------------------------------------------

    private void showPage(int id) {
        currentPage = id;
        View page = pages.get(id);
        if (page == null) {
            page = buildPage(id);
            pages.put(id, page);
            pageContainer.addView(page, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
        for (View p : pages.values()) p.setVisibility(p == page ? View.VISIBLE : View.GONE);
        refresh();
    }

    private View buildPage(int id) {
        FrameLayout holder = new FrameLayout(this);
        if (id == R.id.nav_library) {
            getLayoutInflater().inflate(R.layout.page_library, holder, true);
            setupLibrary(holder);
        } else if (id == R.id.nav_generator) {
            buildTuning(ui.page(holder));
        } else if (id == R.id.nav_lsfg) {
            buildLsfg(ui.page(holder));
        } else if (id == R.id.nav_setup) {
            setupColumn = ui.page(holder);
        } else {
            buildAbout(ui.page(holder));
        }
        return holder;
    }

    private void go(int id) {
        rail.setSelectedItemId(id);
    }

    // --- launch panel ----------------------------------------------------------

    private void setupLaunchPanel() {
        launchPanel = findViewById(R.id.launch_panel);
        launchPanel.setBackground(Glass.panel(this, 26));
        launchPanel.setClipToOutline(true);
        selIcon = findViewById(R.id.sel_icon);
        selName = findViewById(R.id.sel_name);
        selDetail = findViewById(R.id.sel_detail);
        launchButton = findViewById(R.id.btn_launch);
        launchHint = findViewById(R.id.launch_hint);
        modeGroup = findViewById(R.id.mode_group);
        multiplierChips = findViewById(R.id.chips_multiplier);

        modeGroup.check(prefs.mode() == Prefs.MODE_SHIZUKU ? R.id.btn_mode_shizuku : R.id.btn_mode_capture);
        modeGroup.addOnButtonCheckedListener((g, id, checked) -> {
            if (!checked) return;
            prefs.putInt("mode", id == R.id.btn_mode_shizuku ? Prefs.MODE_SHIZUKU : Prefs.MODE_PROJECTION);
            refresh();
        });

        for (int m = 2; m <= 6; m++) {
            Chip chip = new Chip(this);
            chip.setChipDrawable(ChipDrawable.createFromAttributes(this, null, 0,
                    com.google.android.material.R.style.Widget_Material3_Chip_Filter));
            chip.setId(View.generateViewId());
            chip.setText(m + "x");
            chip.setTag(m);
            chip.setCheckable(true);
            chip.setCheckedIconVisible(false);
            int[][] states = {{android.R.attr.state_checked}, {}};
            boolean amoled = Glass.amoled(this);
            chip.setChipBackgroundColor(new ColorStateList(states,
                    new int[] {0x5534D3FF, amoled ? 0xFF0A0A0E : 0x1FFFFFFF}));
            chip.setChipStrokeColor(new ColorStateList(states,
                    new int[] {getColor(R.color.fg_accent), amoled ? 0xFF1C1C24 : 0x40FFFFFF}));
            chip.setChipStrokeWidth(ui.px(1));
            chip.setTextColor(getColor(R.color.fg_text));
            multiplierChips.addView(chip);
            if (m == prefs.multiplier()) chip.setChecked(true);
        }
        multiplierChips.setOnCheckedStateChangeListener((group, ids) -> {
            if (ids.isEmpty()) return;
            Chip c = group.findViewById(ids.get(0));
            if (c != null && c.getTag() instanceof Integer && (Integer) c.getTag() != prefs.multiplier()) {
                prefs.putInt("multiplier", (Integer) c.getTag());
                prefs.markCustom();
                updatePresetRows();
                pushSettings();
                refresh();
            }
        });
        launchButton.setOnClickListener(v -> onLaunch());
        showSelection();
    }

    private void showSelection() {
        String pkg = prefs.targetPackage();
        if (pkg.isEmpty()) {
            selIcon.setImageResource(R.drawable.ic_nav_library);
            ImageViewCompat.setImageTintList(selIcon, ColorStateList.valueOf(getColor(R.color.fg_text_2)));
            selName.setText("No app selected");
            selDetail.setText("Pick a game from the library");
        } else {
            ImageViewCompat.setImageTintList(selIcon, null); // show the real app icon colours
            AppLibrary.icon(selIcon, pkg);
            selName.setText(prefs.targetLabel());
            selDetail.setText(pkg);
        }
    }

    private String generatorName() {
        boolean shaders = lsfgImported();
        switch (prefs.backend()) {
            case NativeEngine.BACKEND_LSFG: return "LSFG";
            case NativeEngine.BACKEND_BUILTIN: return "Built-in";
            default: return shaders ? "LSFG" : "Built-in";
        }
    }

    // --- library ---------------------------------------------------------------

    private void setupLibrary(View page) {
        RecyclerView grid = page.findViewById(R.id.app_grid);
        libraryCount = page.findViewById(R.id.library_count);
        libraryEmpty = page.findViewById(R.id.library_empty);
        gamesChip = page.findViewById(R.id.chip_games);
        com.google.android.material.textfield.TextInputLayout searchLayout = page.findViewById(R.id.search_layout);
        searchLayout.setBoxBackgroundColor(Glass.amoled(this) ? 0xFF0A0A0E : 0x14FFFFFF);
        GridLayoutManager glm = new GridLayoutManager(this, 4);
        grid.setLayoutManager(glm);
        grid.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int span = Math.max(3, (r - l) / ui.px(100));
            if (glm.getSpanCount() != span) glm.setSpanCount(span);
        });
        adapter = new AppLibrary.Adapter(app -> {
            prefs.setTarget(app.pkg, app.activity, app.label);
            showSelection();
            refresh();
        });
        adapter.setSelected(prefs.targetPackage());
        grid.setAdapter(adapter);

        TextView search = page.findViewById(R.id.search);
        search.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                adapter.setQuery(s.toString());
                updateLibraryCount();
            }

            @Override
            public void afterTextChanged(Editable s) {}
        });
        gamesChip.setOnCheckedChangeListener((b, checked) -> {
            prefs.putBool("gamesOnly", checked);
            adapter.setGamesOnly(checked);
            updateLibraryCount();
        });

        libraryCount.setText("Loading apps…");
        AppLibrary.load(this, apps -> {
            if (isDestroyed()) return;
            adapter.setApps(apps);
            boolean gamesOnly = prefs.raw().getBoolean("gamesOnly", true) && adapter.hasGames();
            gamesChip.setChecked(gamesOnly);
            gamesChip.setVisibility(adapter.hasGames() ? View.VISIBLE : View.GONE);
            adapter.setGamesOnly(gamesOnly);
            libraryLoaded = true;
            updateLibraryCount();
        });
    }

    private void updateLibraryCount() {
        if (!libraryLoaded) return;
        int n = adapter.shownCount();
        libraryCount.setText(n + (gamesChip.isChecked() ? (n == 1 ? " game" : " games") : (n == 1 ? " app" : " apps")));
        libraryEmpty.setVisibility(n == 0 ? View.VISIBLE : View.GONE);
        libraryEmpty.setText(gamesChip.isChecked() ? "No games found.\nTurn off the Games filter to see every app."
                : "No apps match your search.");
    }

    // --- tuning page -------------------------------------------------------------

    private void buildTuning(LinearLayout p) {
        ui.pageTitle(p, "Tuning", "Changes apply right away, even while a game is running.");

        LinearLayout pre = ui.card(p, R.drawable.ic_nav_tune, "Optimized settings");
        boolean elite = Prefs.isSnapdragon8Elite();
        ui.body(pre, "This device: " + Prefs.deviceName()
                + (elite ? "\nSnapdragon 8 Elite detected \u2014 the 8 Elite preset is recommended." : ""))
                .setPadding(0, 0, 0, ui.px(8));
        presetRows.clear();
        for (int i = 0; i < Prefs.PRESET_NAMES.length; i++) {
            final int preset = i;
            LinearLayout row = new LinearLayout(this);
            row.setOrientation(LinearLayout.VERTICAL);
            row.setPadding(ui.px(14), ui.px(10), ui.px(14), ui.px(10));
            row.setBackground(Glass.tile(this));
            TextView name = new TextView(this);
            name.setText(Prefs.PRESET_NAMES[i] + (i == Prefs.PRESET_ELITE && elite ? "  \u2605 recommended" : ""));
            name.setTextAppearance(R.style.FgCardTitle);
            name.setTextSize(TypedValue.COMPLEX_UNIT_SP, 14);
            TextView det = new TextView(this);
            det.setText(Prefs.PRESET_DETAILS[i]);
            det.setTextAppearance(R.style.FgBody);
            det.setTextSize(TypedValue.COMPLEX_UNIT_SP, 12);
            row.addView(name);
            row.addView(det);
            row.setOnClickListener(v -> applyPreset(preset));
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.bottomMargin = ui.px(8);
            pre.addView(row, lp);
            presetRows.add(row);
        }
        updatePresetRows();

        LinearLayout look = ui.card(p, R.drawable.ic_frames, "Appearance");
        ui.segmented(look, null, new String[] {"Liquid glass", "AMOLED black"}, prefs.theme(), v -> {
            if (v == prefs.theme()) return;
            prefs.putInt("theme", v);
            recreate();
        });

        LinearLayout gen = ui.card(p, R.drawable.ic_frames, "Frame generation");
        ui.segmented(gen, "Generator", new String[] {"Auto", "LSFG", "Built-in"}, prefs.backend(), v -> {
            prefs.putInt("backend", v);
            customized();
            pushSettings();
            refresh();
        });
        ui.body(gen, "Auto uses LSFG when Lossless.dll is imported and the built-in generator otherwise.")
                .setPadding(0, ui.px(6), 0, ui.px(4));
        ui.toggle(gen, "Adaptive pacing", "Never queue more frames than the display can show",
                prefs.adaptive(), v -> setBool("adaptive", v));
        ui.toggle(gen, "Performance overlay", "fps, generator and frame time on screen",
                prefs.showHud(), v -> setBool("hud", v));

        LinearLayout cap = ui.card(p, R.drawable.ic_nav_library, "Capture");
        ui.slider(cap, "Capture resolution", 50, 100, 5, prefs.renderScalePercent(), v -> v + "%", v -> {
            prefs.putInt("renderScale", v);
            customized();
            pushSettings();
        });
        ui.body(cap, "Lower is cheaper. In Shizuku mode this is also the game's own render resolution. "
                + "Takes effect on the next launch.");

        LinearLayout lsfg = ui.card(p, R.drawable.ic_nav_lsfg, "LSFG");
        ui.slider(lsfg, "Flow scale", 25, 100, 5, prefs.lsfgFlowPercent(), v -> v + "%", v -> {
            prefs.putInt("lsfgFlow", v);
            customized();
            pushSettings();
        });
        ui.toggle(lsfg, "Performance mode", "Lighter shader set, recommended on phones",
                prefs.lsfgPerformance(), v -> setBool("lsfgPerf", v));
        ui.toggle(lsfg, "FP16 shaders", "Used when both the GPU and the DLL support them",
                prefs.allowFp16(), v -> setBool("fp16", v));

        LinearLayout builtin = ui.card(p, R.drawable.ic_nav_tune, "Built-in generator");
        ui.segmented(builtin, "Motion quality", new String[] {"Fast", "Balanced", "Quality"},
                prefs.builtinQuality(), v -> {
                    prefs.putInt("builtinQuality", v);
            customized();
                    pushSettings();
                });

        LinearLayout shz = ui.card(p, R.drawable.ic_nav_setup, "Shizuku mode");
        ui.segmented(shz, "Orientation", new String[] {"Landscape", "Portrait", "Current"},
                prefs.orientation(), v -> prefs.putInt("orientation", v));
        ui.toggle(shz, "Restart the game on launch", "Needed when the game is already open",
                prefs.restartApp(), v -> prefs.putBool("restartApp", v));

        LinearLayout adv = ui.card(p, R.drawable.ic_nav_about, "Advanced");
        ui.toggle(adv, "Align to vsync", "Submit frames mid-refresh for even pacing",
                prefs.vsyncAlign(), v -> setBool("vsync", v));
        ui.toggle(adv, "Swapchain pre-rotation", "Turn off if the picture appears rotated",
                prefs.preRotate(), v -> setBool("preRotate", v));
    }

    private void setBool(String key, boolean v) {
        prefs.putBool(key, v);
        if (!"hud".equals(key)) customized();
        pushSettings();
        refresh();
    }

    /** A manual tuning change leaves the active preset. */
    private void customized() {
        prefs.markCustom();
        updatePresetRows();
    }

    private void updatePresetRows() {
        for (int i = 0; i < presetRows.size(); i++) presetRows.get(i).setSelected(prefs.preset() == i);
    }

    private void applyPreset(int preset) {
        prefs.applyPreset(preset);
        // rebuild the tuning page so every control shows the new values
        View old = pages.remove(R.id.nav_generator);
        if (old != null) pageContainer.removeView(old);
        showPage(R.id.nav_generator);
        for (int i = 0; i < multiplierChips.getChildCount(); i++) {
            View c = multiplierChips.getChildAt(i);
            if (c instanceof Chip && Integer.valueOf(prefs.multiplier()).equals(c.getTag()))
                ((Chip) c).setChecked(true);
        }
        pushSettings();
        refresh();
        snack("Applied: " + Prefs.PRESET_NAMES[preset]);
    }

    // --- LSFG page ---------------------------------------------------------------

    private void buildLsfg(LinearLayout p) {
        ui.pageTitle(p, "Lossless Scaling", "Optional: LSFG 3.1 frame generation from your own copy.");
        LinearLayout c = ui.card(p, R.drawable.ic_nav_lsfg, "Lossless.dll");
        lsfgStatus = ui.status(c);
        lsfgProgress = new LinearProgressIndicator(this);
        lsfgProgress.setIndeterminate(true);
        lsfgProgress.setVisibility(View.GONE);
        c.addView(lsfgProgress);
        ui.body(c, "Pick Lossless.dll from your Lossless Scaling install "
                + "(Steam: steamapps/common/Lossless Scaling/Lossless.dll). FrameGen reads only the frame "
                + "generation shaders, converting older Direct3D (DXBC) versions to Vulkan once, keeps them in "
                + "private storage and deletes its copy of the DLL.");
        LinearLayout row = ui.buttonRow(c);
        ui.button(row, "Import Lossless.dll", true, v -> pickDll());
        ui.button(row, "Remove", false, v -> {
            if (new File(getFilesDir(), "lsfg_shaders.bin").delete())
                snack("LSFG shaders removed");
            refresh();
            pushSettings();
        });

        LinearLayout info = ui.card(p, R.drawable.ic_nav_about, "Good to know");
        ui.body(info, "• Nothing is downloaded or shared; the shaders never leave your phone.\n"
                + "• If your GPU can't run the LSFG shaders, FrameGen says why and uses the built-in "
                + "generator instead.\n• Performance mode and a lower flow scale are much cheaper.");
    }

    // --- setup page ---------------------------------------------------------------

    private void buildSetup() {
        if (setupColumn == null) return;
        LinearLayout p = setupColumn;
        p.removeAllViews();
        ui.pageTitle(p, "Setup", "What each mode needs. Everything here is one-time.");

        boolean a11y = FgAccessibilityService.isEnabled(this);
        boolean overlay = Settings.canDrawOverlays(this);
        boolean notif = checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED;
        boolean shzAvail = ShizukuHelper.available();
        boolean shzGranted = ShizukuHelper.granted();

        LinearLayout acc = ui.card(p, R.drawable.ic_nav_setup, "Accessibility overlay");
        ui.setStatus(ui.status(acc), a11y, a11y ? "On" : "Off (recommended for screen capture)");
        ui.body(acc, "Lets the overlay cover the game at full opacity while your touches still reach it. "
                + "FrameGen reads nothing through it.");
        if (!a11y) {
            LinearLayout r = ui.buttonRow(acc);
            if (shzGranted) ui.button(r, "Enable via Shizuku", true, v -> enableA11yViaShizuku());
            ui.button(r, "Open settings", !shzGranted, v -> openA11ySettings());
        }

        LinearLayout ov = ui.card(p, R.drawable.ic_nav_library, "Display over other apps");
        ui.setStatus(ui.status(ov), overlay, overlay ? "Allowed" : "Not allowed");
        ui.body(ov, "Fallback overlay when accessibility is off (80% opacity, the most Android allows "
                + "with touch pass-through).");
        if (!overlay) ui.button(ui.buttonRow(ov), "Allow", true, v -> startActivity(new Intent(
                Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName()))));

        LinearLayout shz = ui.card(p, R.drawable.ic_nav_tune, "Shizuku");
        ui.setStatus(ui.status(shz), shzGranted, shzGranted ? "Ready"
                : shzAvail ? "Needs permission" : "Not running");
        ui.body(shz, "Shizuku mode runs the game on a private virtual display: no capture dialog, no overlay, "
                + "lowest latency. Shizuku can also switch on the accessibility overlay for you.");
        if (shzAvail && !shzGranted) ui.button(ui.buttonRow(shz), "Grant access", true, v -> ShizukuHelper.request());
        if (!shzAvail) ui.button(ui.buttonRow(shz), "Get Shizuku", false, v -> openUrl("https://shizuku.rikka.app/"));

        LinearLayout n = ui.card(p, R.drawable.ic_nav_about, "Notifications");
        ui.setStatus(ui.status(n), notif, notif ? "Allowed" : "Off");
        ui.body(n, "The pause and stop controls for screen capture mode live in a notification.");
        if (!notif) ui.button(ui.buttonRow(n), "Allow", true, v -> requestPermissions(
                new String[] {Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATIONS));
    }

    // --- about page ----------------------------------------------------------------

    private void buildAbout(LinearLayout p) {
        ui.pageTitle(p, "About", "FrameGen " + BuildConfig.VERSION_NAME);
        LinearLayout c = ui.card(p, R.drawable.ic_frames, "FrameGen");
        ui.body(c, "Frame generation for Android games: LSFG 3.1 from your own Lossless.dll, or a built-in "
                + "motion-compensated interpolator. One Vulkan device, zero-copy capture, vsync-aligned pacing.");
        ui.button(ui.buttonRow(c), "Source code", false, v -> openUrl(REPO_URL));
        LinearLayout cr = ui.card(p, R.drawable.ic_nav_about, "Credits");
        ui.body(cr, "• lsfg-vk by PancakeTAS and contributors (LSFG backend, GPL-3.0)\n"
                + "• Lossless Scaling by THS (shaders come from your own copy)\n"
                + "• DXVK's DXBC compiler by Philip Rebohle and contributors (zlib)\n"
                + "• LSFG-Android by FrankBarretta (Android port reference)\n"
                + "• Shizuku by RikkaApps\n\nLicensed under the GNU GPL v3.0.");
    }

    // --- state ---------------------------------------------------------------------

    private boolean lsfgImported() {
        return new File(getFilesDir(), "lsfg_shaders.bin").isFile();
    }

    private void refresh() {
        if (launchButton == null) return;
        boolean shizukuMode = prefs.mode() == Prefs.MODE_SHIZUKU;
        boolean running = CaptureService.isRunning();
        boolean a11y = FgAccessibilityService.isEnabled(this);
        boolean overlay = Settings.canDrawOverlays(this);
        boolean shzGranted = ShizukuHelper.granted();

        launchPanel.setVisibility(currentPage == R.id.nav_library ? View.VISIBLE : View.GONE);
        if (running) {
            launchButton.setText(R.string.stop);
            launchButton.setBackgroundResource(R.drawable.bg_launch_stop);
            launchButton.setTextColor(getColor(R.color.fg_bad));
            launchButton.setIconResource(R.drawable.ic_stop);
            launchButton.setIconTint(ColorStateList.valueOf(getColor(R.color.fg_bad)));
        } else {
            launchButton.setText(R.string.launch);
            launchButton.setBackgroundResource(R.drawable.bg_launch);
            launchButton.setTextColor(getColor(R.color.fg_on_accent));
            launchButton.setIconResource(R.drawable.ic_play);
            launchButton.setIconTint(ColorStateList.valueOf(getColor(R.color.fg_on_accent)));
        }
        String gen = generatorName() + " x" + prefs.multiplier();
        String hint;
        if (running) {
            hint = "Frame generation is running (" + gen + ")";
        } else if (shizukuMode) {
            hint = shzGranted ? gen + " · game runs on a virtual display" : "Shizuku isn't ready — see Setup";
        } else if (!a11y && !overlay) {
            hint = "Needs the accessibility overlay — see Setup";
        } else {
            hint = gen + " · choose “A single app” when Android asks";
        }
        launchHint.setText(hint);
        headerSubtitle.setText((shizukuMode ? "Shizuku mode" : "Screen capture mode") + " · " + gen);

        statusPills.removeAllViews();
        addPill(lsfgImported() ? "LSFG ready" : "Built-in", lsfgImported());
        addPill(shizukuMode ? (shzGranted ? "Shizuku" : "Shizuku off") : (a11y ? "Overlay" : overlay ? "Overlay 80%" : "No overlay"),
                shizukuMode ? shzGranted : (a11y || overlay));
        if (running) addPill("Running", true);

        if (lsfgStatus != null && !importing) {
            boolean imported = lsfgImported();
            ui.setStatus(lsfgStatus, imported, imported ? "Imported — LSFG is available"
                    : "Not imported — the built-in generator is used");
        }
        if (currentPage == R.id.nav_setup) buildSetup();
    }

    private void addPill(String text, boolean ok) {
        TextView t = new TextView(this);
        t.setText(text);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 11);
        t.setTextColor(getColor(R.color.fg_text));
        t.setBackground(Glass.panel(this, 100));
        t.setGravity(Gravity.CENTER_VERTICAL);
        t.setPadding(ui.px(10), ui.px(5), ui.px(12), ui.px(5));
        Drawable dot = getDrawable(R.drawable.bg_dot);
        if (dot != null) {
            dot = dot.mutate();
            dot.setTint(getColor(ok ? R.color.fg_ok : R.color.fg_warn));
        }
        t.setCompoundDrawablesRelativeWithIntrinsicBounds(dot, null, null, null);
        t.setCompoundDrawablePadding(ui.px(6));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMarginStart(ui.px(6));
        statusPills.addView(t, lp);
    }

    private void pushSettings() {
        if (CaptureService.isRunning())
            startService(new Intent(this, CaptureService.class).setAction(CaptureService.ACTION_APPLY));
    }

    private Snackbar styled(String msg) {
        return Snackbar.make(root, msg, Snackbar.LENGTH_LONG)
                .setBackgroundTint(Glass.amoled(this) ? 0xFF121218 : 0xF21B2140)
                .setTextColor(getColor(R.color.fg_text))
                .setActionTextColor(getColor(R.color.fg_accent));
    }

    private void snack(String msg) {
        styled(msg).show();
    }

    private void snackWithSetup(String msg) {
        styled(msg).setAction("Setup", v -> go(R.id.nav_setup)).show();
    }

    private void openUrl(String url) {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(url)));
        } catch (RuntimeException e) {
            snack(url);
        }
    }

    // --- launch ----------------------------------------------------------------------

    private void onLaunch() {
        if (CaptureService.isRunning()) {
            startService(new Intent(this, CaptureService.class).setAction(CaptureService.ACTION_STOP));
            handler.postDelayed(this::refresh, 300);
            return;
        }
        if (prefs.targetPackage().isEmpty() || prefs.targetActivity().isEmpty()) {
            snack("Pick a game from the library first");
            go(R.id.nav_library);
            return;
        }
        if (prefs.mode() == Prefs.MODE_SHIZUKU) {
            if (!ShizukuHelper.granted()) {
                snackWithSetup("Shizuku isn't ready");
                return;
            }
            startActivity(new Intent(this, VirtualDisplayActivity.class));
            return;
        }
        if (!FgAccessibilityService.isEnabled(this) && !Settings.canDrawOverlays(this)) {
            snackWithSetup("Turn on the accessibility overlay first");
            return;
        }
        snack("Choose “A single app” and pick " + prefs.targetLabel());
        MediaProjectionManager mpm = getSystemService(MediaProjectionManager.class);
        startActivityForResult(mpm.createScreenCaptureIntent(MediaProjectionConfig.createConfigForUserChoice()),
                REQ_PROJECTION);
    }

    private void openTargetApp() {
        Intent launch = getPackageManager().getLaunchIntentForPackage(prefs.targetPackage());
        if (launch == null) return;
        launch.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        try {
            startActivity(launch);
        } catch (RuntimeException e) {
            snack("Couldn't open " + prefs.targetLabel());
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PROJECTION) {
            if (resultCode != RESULT_OK || data == null) {
                snack("Screen capture was not allowed");
                return;
            }
            startForegroundService(new Intent(this, CaptureService.class)
                    .setAction(CaptureService.ACTION_START)
                    .putExtra(CaptureService.EXTRA_RESULT_CODE, resultCode)
                    .putExtra(CaptureService.EXTRA_RESULT_DATA, data));
            // bring the chosen game to the front once capture is up
            handler.postDelayed(this::openTargetApp, 700);
            handler.postDelayed(this::refresh, 500);
        } else if (requestCode == REQ_DLL && resultCode == RESULT_OK && data != null && data.getData() != null) {
            importDll(data.getData());
        }
    }

    // --- accessibility helpers -----------------------------------------------------------

    private void openA11ySettings() {
        new MaterialAlertDialogBuilder(this)
                .setTitle("Accessibility overlay")
                .setMessage("Turn on “" + getString(R.string.a11y_label) + "” on the next screen.\n\n"
                        + "If Android says the setting is restricted (sideloaded app): open App info, tap "
                        + "⋮ and choose “Allow restricted settings”, then try again.")
                .setPositiveButton("Open settings", (d, w) ->
                        startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS)))
                .setNeutralButton("App info", (d, w) -> startActivity(new Intent(
                        Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName()))))
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private void enableA11yViaShizuku() {
        snack("Enabling via Shizuku…");
        ShizukuOneShot.run(this, s -> s.enableAccessibility(
                FgAccessibilityService.component(this).flattenToString(), getPackageName()),
                result -> {
                    snack(result == null ? "Accessibility overlay enabled" : result);
                    refresh();
                });
    }

    // --- Lossless.dll import ----------------------------------------------------------------

    private void pickDll() {
        if (importing) return;
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("*/*");
        startActivityForResult(i, REQ_DLL);
    }

    private void importDll(Uri uri) {
        importing = true;
        if (lsfgProgress != null) lsfgProgress.setVisibility(View.VISIBLE);
        if (lsfgStatus != null) ui.setStatus(lsfgStatus, true, "Importing and converting shaders…");
        new Thread(() -> {
            File tmp = new File(getCacheDir(), "Lossless.dll");
            String error;
            try (InputStream in = getContentResolver().openInputStream(uri);
                 OutputStream out = new FileOutputStream(tmp)) {
                if (in == null) throw new IOException("cannot open the file");
                byte[] buf = new byte[1 << 16];
                int n;
                long total = 0;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                    total += n;
                    if (total > (512L << 20)) throw new IOException("file is too large");
                }
                out.flush();
                error = NativeEngine.importDll(this, tmp.getAbsolutePath());
            } catch (Exception e) {
                error = e.getMessage();
            } finally {
                //noinspection ResultOfMethodCallIgnored
                tmp.delete();
            }
            final String result = error;
            runOnUiThread(() -> {
                importing = false;
                if (lsfgProgress != null) lsfgProgress.setVisibility(View.GONE);
                if (result == null) {
                    snack("LSFG shaders imported");
                } else {
                    new MaterialAlertDialogBuilder(this).setTitle("Import failed")
                            .setMessage(TextUtils.isEmpty(result) ? "Unknown error" : result)
                            .setPositiveButton(android.R.string.ok, null).show();
                }
                refresh();
                pushSettings();
            });
        }, "dll-import").start();
    }
}
