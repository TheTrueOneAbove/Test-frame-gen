// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import androidx.activity.result.ActivityResultLauncher;
import androidx.activity.result.PickVisualMediaRequest;
import androidx.activity.result.contract.ActivityResultContracts;
import android.Manifest;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Color;
import android.graphics.Insets;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.TransitionDrawable;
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
import android.view.Display;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsAnimation;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import androidx.activity.OnBackPressedCallback;
import androidx.annotation.NonNull;
import androidx.appcompat.app.AppCompatActivity;
import androidx.core.widget.ImageViewCompat;
import androidx.recyclerview.widget.GridLayoutManager;
import androidx.recyclerview.widget.RecyclerView;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.dialog.MaterialAlertDialogBuilder;
import com.google.android.material.navigation.NavigationBarView;
import com.google.android.material.progressindicator.LinearProgressIndicator;
import com.google.android.material.materialswitch.MaterialSwitch;
import com.google.android.material.snackbar.Snackbar;

import org.json.JSONException;
import org.json.JSONObject;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

import rikka.shizuku.Shizuku;

/** Home screen: app library, launch panel, settings pages and the assistant. */
public final class MainActivity extends AppCompatActivity implements AiTools.Host {
    private DeviceCard deviceCard;
    // system photo picker: no storage permission, the app only sees the one picture chosen
    private final ActivityResultLauncher<PickVisualMediaRequest> chipPicker = registerForActivityResult(
            new ActivityResultContracts.PickVisualMedia(), uri -> {
                if (uri != null && deviceCard != null) deviceCard.setChipImage(uri);
            });
    private static final int REQ_PROJECTION = 1;
    private static final int REQ_DLL = 2;
    private static final int REQ_NOTIFICATIONS = 3;
    private static final String REPO_URL = "https://github.com/TheTrueOneAbove/Test-frame-gen";
    private static final String[] MULTIPLIERS = {"2×", "3×", "4×", "5×", "6×"};

    private final Handler handler = new Handler(Looper.getMainLooper());
    private Prefs prefs;
    private UiKit ui;
    private GlassHost host;
    private View root;
    private FrameLayout pageContainer;
    /** landscape on Quest: Material rail; everywhere else the glass navigation */
    private NavigationBarView rail;
    private GlassNavBar glassNav;
    /** portrait: the floating dock (launch bar + navigation) over the page */
    private View dock;
    private int pageBottom;
    private View launchOptions;
    private boolean launchExpanded;
    private final Map<Integer, View> pages = new HashMap<>();
    private int currentPage = R.id.nav_library;
    private Glass.LiquidBackground background;
    private AssistantPanel assistant;
    private boolean syncing;

    // header
    private TextView headerStatus;
    private String shownStatus;

    // launch panel
    private ImageView selIcon;
    private TextView selName;
    private TextView selDetail;
    private MaterialButton launchButton;
    private Boolean launchShowsStop;
    private TextView launchHint;
    private TextView lastSession;
    private GlassSegmented modeGroup;
    private GlassSegmented multiplierGroup;
    private TimingChart timingChart;

    // library
    private List<AppLibrary.App> apps;
    private AppLibrary.Adapter adapter;
    private TextView libraryCount;
    private TextView libraryEmpty;
    private GlassSegmented filterGroup;
    private GlassSegmented upscalerGroup;

    // LSFG page
    private UiKit.Row lsfgRow;
    private LinearProgressIndicator lsfgProgress;
    private MaterialButton lsfgRemove;
    private boolean importing;

    // setup page
    private UiKit.Row a11yRow, overlayRow, notifRow, shizukuRow;

    // tuning page
    private MaterialSwitch hudSwitch;
    private final List<View> presetRows = new ArrayList<>();
    private final List<Integer> presetIds = new ArrayList<>();

    // VR Boost page (Hyperframe VR)
    private LinearLayout vrBoostColumn;
    private String vrBoostShownFor;
    private VrBoost vrBoost;
    private final List<View> vrPresetRows = new ArrayList<>();
    private TextView vrSummary;

    private final Shizuku.OnRequestPermissionResultListener shizukuListener =
            (code, result) -> runOnUiThread(this::refresh);
    private final Shizuku.OnBinderReceivedListener binderListener = () -> runOnUiThread(this::refresh);
    private final Shizuku.OnBinderDeadListener binderDeadListener = () -> runOnUiThread(this::refresh);

    private final OnBackPressedCallback closeAssistant = new OnBackPressedCallback(false) {
        @Override
        public void handleOnBackPressed() {
            setEnabled(false);
            if (assistant != null && assistant.isOpen()) {
                assistant.close();
            } else {
                // closed some other way (X, scrim): let Back do its normal job
                getOnBackPressedDispatcher().onBackPressed();
            }
        }
    };

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        prefs = new Prefs(this);
        if (prefs.theme() == Prefs.THEME_AMOLED) setTheme(R.style.AppTheme_Amoled);
        super.onCreate(savedInstanceState);
        boolean presetJustApplied = prefs.applyDefaultPresetOnce();
        // hover feedback wherever there is a pointer: Quest rays / hands, DeX mouse
        Glass.setPointerUi(BuildConfig.QUEST || DexSupport.desktop(this));
        ui = new UiKit(this);
        setContentView(R.layout.activity_main);

        host = findViewById(R.id.host);
        root = findViewById(R.id.root);
        background = new Glass.LiquidBackground(this);
        host.setBackdrop(background);

        FrameLayout overlay = findViewById(R.id.overlay);
        assistant = new AssistantPanel(this, overlay, this);
        getOnBackPressedDispatcher().addCallback(this, closeAssistant);
        setupInsets(overlay);

        setupHeader();
        pageContainer = findViewById(R.id.page_container);
        View nav = findViewById(R.id.nav_rail);
        if (nav instanceof GlassNavBar) {
            glassNav = (GlassNavBar) nav;
            glassNav.setListener((id, again) -> {
                if (again) scrollPageToTop(id);
                else showPage(id, true);
            });
        } else {
            rail = (NavigationBarView) nav;
            rail.setOnItemSelectedListener(item -> {
                showPage(item.getItemId(), true);
                return true;
            });
            rail.setOnItemReselectedListener(item -> scrollPageToTop(item.getItemId()));
        }
        dock = findViewById(R.id.dock);
        if (dock != null) {
            glassNav.setBackground(Glass.panel(this, 34, Glass.Style.FLOATING));
            liftSheet(glassNav);
            dock.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
                // the page runs to the screen's bottom edge, so it needs the dock's full height
                int h = b - t + ui.px(8);
                if (h != pageBottom) {
                    pageBottom = h;
                    for (View pg : pages.values()) applyPageBottom(pg);
                }
            });
        }

        View aiButton = findViewById(R.id.btn_ai);
        aiButton.setBackground(Glass.panel(this, 28, Glass.Style.ORB));
        aiButton.setClipToOutline(true);
        aiButton.setForeground(rippleDrawable());
        Glass.pressable(aiButton);
        aiButton.setOnClickListener(v -> openAssistant(true));
        assistant.setAnchor(aiButton);
        aiButton.setTooltipText(getString(R.string.assistant));

        setupLaunchPanel();
        loadApps();
        if (savedInstanceState != null) currentPage = savedInstanceState.getInt("page", R.id.nav_library);
        showPage(currentPage, false);
        if (glassNav != null) glassNav.showSelected(currentPage, false);
        else rail.setSelectedItemId(currentPage);
        if (savedInstanceState != null && savedInstanceState.getBoolean("assistant", false)) {
            root.post(() -> openAssistant(false));
        }

        if (FrameGenApp.zerofgCrashed) {
            FrameGenApp.zerofgCrashed = false;
            root.post(() -> snack("ZeroFG didn't shut down cleanly last time, so it was switched off. "
                    + "Pick it again to retry, or check Settings > Logs."));
        }
        if (presetJustApplied) {
            root.post(() -> snack("Applied optimized settings: " + Prefs.PRESET_NAMES[Math.max(0, prefs.preset())]));
        }

        Shizuku.addRequestPermissionResultListener(shizukuListener);
        Shizuku.addBinderReceivedListenerSticky(binderListener);
        Shizuku.addBinderDeadListener(binderDeadListener);
        if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED
                && !prefs.raw().getBoolean("notifAsked", false)) {
            prefs.putBool("notifAsked", true);
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATIONS);
        }
    }

    private void setupInsets(FrameLayout overlay) {
        int[] bars = new int[4];
        host.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets b = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            Insets ime = insets.getInsets(WindowInsets.Type.ime());
            bars[0] = b.left;
            bars[1] = b.top;
            bars[2] = b.right;
            bars[3] = b.bottom;
            if (dock != null) {
                // the page runs under the dock to the bottom edge; the dock keeps clear of the bars
                root.setPadding(b.left, b.top, b.right, 0);
                dock.setPadding(ui.px(12) + b.left, 0, ui.px(12) + b.right, ui.px(10) + b.bottom);
            } else {
                root.setPadding(b.left, b.top, b.right, b.bottom);
            }
            assistant.setInsets(b.left, b.top, b.right, Math.max(b.bottom, ime.bottom));
            return WindowInsets.CONSUMED;
        });
        // follow the keyboard frame by frame while it slides in and out
        overlay.setWindowInsetsAnimationCallback(new WindowInsetsAnimation.Callback(
                WindowInsetsAnimation.Callback.DISPATCH_MODE_STOP) {
            @NonNull
            @Override
            public WindowInsets onProgress(@NonNull WindowInsets insets,
                                           @NonNull List<WindowInsetsAnimation> running) {
                int ime = insets.getInsets(WindowInsets.Type.ime()).bottom;
                assistant.setInsets(bars[0], bars[1], bars[2], Math.max(bars[3], ime));
                return insets;
            }
        });
    }

    private Drawable rippleDrawable() {
        android.util.TypedValue tv = new android.util.TypedValue();
        getTheme().resolveAttribute(android.R.attr.selectableItemBackground, tv, true);
        return getDrawable(tv.resourceId);
    }

    private void openAssistant(boolean animate) {
        assistant.open(animate);
        closeAssistant.setEnabled(true);
    }

    @Override
    protected void onSaveInstanceState(@NonNull Bundle out) {
        super.onSaveInstanceState(out);
        out.putInt("page", currentPage);
        out.putBoolean("assistant", assistant != null && assistant.isOpen());
    }

    @Override
    protected void onDestroy() {
        Shizuku.removeRequestPermissionResultListener(shizukuListener);
        Shizuku.removeBinderReceivedListener(binderListener);
        Shizuku.removeBinderDeadListener(binderDeadListener);
        handler.removeCallbacksAndMessages(null);
        if (assistant != null) assistant.destroy();
        background.stop();
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        background.start();
        if (hudSwitch != null) hudSwitch.setChecked(prefs.showHud()); // may have been toggled in game
        refresh();
    }

    @Override
    protected void onPause() {
        background.stop();
        super.onPause();
    }

    // --- header -------------------------------------------------------------------------------

    private void setupHeader() {
        headerStatus = findViewById(R.id.header_status);
        headerStatus.setBackground(Glass.panel(this, 16, Glass.Style.CONTROL));
        headerStatus.setForeground(rippleDrawable());
        headerStatus.setOnClickListener(v -> go(R.id.nav_setup));
    }

    // --- navigation ---------------------------------------------------------------------------

    private void showPage(int id, boolean animate) {
        int oldId = currentPage;
        View old = pages.get(currentPage);
        currentPage = id;
        View page = pages.get(id);
        boolean fresh = page == null;
        if (fresh) {
            page = buildPage(id);
            pages.put(id, page);
            pageContainer.addView(page, new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        }
        for (View p : pages.values()) {
            if (p == page || p == old) continue;
            p.animate().cancel();
            p.setVisibility(View.GONE);
            p.setAlpha(1f);
        }
        if (old == page || old == null || !animate || Glass.reduceMotion()) {
            if (old != null && old != page) old.setVisibility(View.GONE);
            page.animate().cancel();
            page.setAlpha(1f);
            page.setTranslationX(0f);
            page.setTranslationY(0f);
            page.setVisibility(View.VISIBLE);
        } else {
            // shared axis: the new page comes from the side of its destination in the navigation
            boolean horizontal = glassNav != null && dock != null;
            float dir = navIndex(id) >= navIndex(oldId) ? 1f : -1f;
            float shift = ui.px(horizontal ? 28 : 22) * dir;
            View out = old;
            out.animate().cancel();
            out.animate().alpha(0f).translationX(horizontal ? -shift * 0.6f : 0f)
                    .translationY(horizontal ? 0f : -shift * 0.6f).setDuration(220)
                    .setInterpolator(Glass.STANDARD).withLayer()
                    .withEndAction(() -> {
                        out.setVisibility(View.GONE);
                        out.setAlpha(1f);
                        out.setTranslationX(0f);
                        out.setTranslationY(0f);
                    }).start();
            page.animate().cancel();
            page.setVisibility(View.VISIBLE);
            page.setAlpha(0f);
            page.setTranslationX(horizontal ? shift : 0f);
            page.setTranslationY(horizontal ? 0f : shift);
            page.animate().alpha(1f).translationX(0f).translationY(0f).setStartDelay(0).setDuration(440)
                    .setInterpolator(Glass.EMPHASIZED_DECELERATE).withLayer().start();
            if (fresh) revealPage(page, 110);
        }
        refresh();
    }

    private int navIndex(int id) {
        int[] order = {R.id.nav_library, R.id.nav_vrboost, R.id.nav_generator, R.id.nav_lsfg, R.id.nav_setup,
            R.id.nav_about};
        for (int i = 0; i < order.length; i++) if (order[i] == id) return i;
        return 0;
    }

    /** Sections of a freshly built settings page float in one after another. */
    private void revealPage(View page, long delay) {
        if (Glass.reduceMotion() || !(page instanceof ViewGroup)) return;
        View scroll = ((ViewGroup) page).getChildAt(0);
        if (!(scroll instanceof ScrollView)) return;
        ViewGroup col = (ViewGroup) ((ScrollView) scroll).getChildAt(0);
        int n = Math.min(col.getChildCount(), 12);
        for (int i = 0; i < n; i++) Glass.reveal(col.getChildAt(i), delay + i * 28L);
    }

    /** The page scrolls under the floating dock: room at the end so its last item clears it. */
    private void applyPageBottom(View page) {
        if (dock == null || !(page instanceof ViewGroup) || ((ViewGroup) page).getChildCount() == 0) return;
        View c = ((ViewGroup) page).getChildAt(0);
        if (c instanceof ScrollView) {
            c.setPadding(c.getPaddingLeft(), c.getPaddingTop(), c.getPaddingRight(), pageBottom + ui.px(16));
        }
        RecyclerView grid = page.findViewById(R.id.app_grid);
        if (grid != null) grid.setPadding(grid.getPaddingLeft(), grid.getPaddingTop(), grid.getPaddingRight(), pageBottom);
    }

    private void scrollPageToTop(int id) {
        View page = pages.get(id);
        if (page instanceof ViewGroup && ((ViewGroup) page).getChildCount() > 0) {
            View c = ((ViewGroup) page).getChildAt(0);
            if (c instanceof ScrollView) ((ScrollView) c).smoothScrollTo(0, 0);
        }
        if (id == R.id.nav_library && page != null) {
            RecyclerView grid = page.findViewById(R.id.app_grid);
            if (grid != null) grid.smoothScrollToPosition(0);
        }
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
            buildSetup(ui.page(holder));
        } else if (id == R.id.nav_vrboost) {
            vrBoostColumn = ui.page(holder);
            buildVrBoost(vrBoostColumn);
        } else {
            buildAbout(ui.page(holder));
        }
        applyPageBottom(holder);
        return holder;
    }

    private void go(int id) {
        if (glassNav != null) glassNav.setSelectedItemId(id);
        else rail.setSelectedItemId(id);
    }

    /** Opaque sheets sit above the table with a soft shadow; clear glass casts none. */
    private void liftSheet(View v) {
        if (prefs.liquidGlass() && prefs.theme() == Prefs.THEME_GLASS) return;
        v.setElevation(ui.px(6));
        v.setOutlineAmbientShadowColor(0xFF000000);
        v.setOutlineSpotShadowColor(0xFF000000);
    }

    // --- launch panel -------------------------------------------------------------------------

    private void setupLaunchPanel() {
        View launchPanel = findViewById(R.id.launch_panel);
        launchPanel.setBackground(Glass.panel(this, 26, dock != null ? Glass.Style.FLOATING : Glass.Style.CARD));
        if (dock != null) liftSheet(launchPanel);
        launchOptions = findViewById(R.id.launch_options);
        View expand = findViewById(R.id.launch_expand);
        if (expand != null) {
            GradientDrawable mask = new GradientDrawable();
            mask.setColor(Color.WHITE);
            mask.setCornerRadius(ui.px(18));
            expand.setForeground(new android.graphics.drawable.RippleDrawable(
                    ColorStateList.valueOf(0x1FFFFFFF), null, mask));
            expand.setOnClickListener(v -> setLaunchExpanded(!launchExpanded, true));
        }
        selIcon = findViewById(R.id.sel_icon);
        selName = findViewById(R.id.sel_name);
        selDetail = findViewById(R.id.sel_detail);
        launchButton = findViewById(R.id.btn_launch);
        launchHint = findViewById(R.id.launch_hint);
        modeGroup = new GlassSegmented(this, new String[] {getString(R.string.mode_capture),
            getString(R.string.mode_shizuku)}, prefs.mode() == Prefs.MODE_SHIZUKU ? 1 : 0);
        modeGroup.setId(R.id.mode_group);
        ((FrameLayout) findViewById(R.id.mode_slot)).addView(modeGroup, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        if (BuildConfig.QUEST) {
            // Shizuku only: nothing can be drawn over other apps on Quest
            modeGroup.setVisibility(View.GONE);
            View modeLabel = findViewById(R.id.label_mode);
            if (modeLabel != null) modeLabel.setVisibility(View.GONE);
        }
        modeGroup.setOnSelect(v -> {
            if (syncing) return;
            prefs.putInt("mode", v == 1 ? Prefs.MODE_SHIZUKU : Prefs.MODE_PROJECTION);
            refresh();
        });

        multiplierGroup = ui.toggleGroup(MULTIPLIERS, prefs.multiplier() - 2, v -> {
            if (syncing || v + 2 == prefs.multiplier()) return;
            prefs.putInt("multiplier", v + 2);
            timingChart.setMultiplier(v + 2, true);
            prefs.markCustom();
            updatePresetRows();
            pushSettings();
            refresh();
        });
        FrameLayout slot = findViewById(R.id.multiplier_slot);
        LinearLayout multCol = new LinearLayout(this);
        multCol.setOrientation(LinearLayout.VERTICAL);
        multCol.addView(multiplierGroup);
        timingChart = new TimingChart(this);
        timingChart.setMultiplier(prefs.multiplier(), false);
        LinearLayout.LayoutParams chartLp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        chartLp.topMargin = ui.px(6);
        multCol.addView(timingChart, chartLp);
        slot.addView(multCol, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        Glass.pressable(launchButton);
        launchButton.setOnClickListener(v -> onLaunch());
        showSelection();
    }

    /** Portrait dock: shows or hides mode and multiplier under the launch bar. */
    private void setLaunchExpanded(boolean on, boolean animate) {
        if (launchOptions == null) return;
        launchExpanded = on;
        if (animate && !Glass.reduceMotion()) {
            android.transition.AutoTransition t = new android.transition.AutoTransition();
            t.setOrdering(android.transition.TransitionSet.ORDERING_TOGETHER);
            t.setDuration(360);
            t.setInterpolator(Glass.EMPHASIZED);
            t.excludeTarget(root, true);
            t.excludeChildren(root, true);
            android.transition.TransitionManager.beginDelayedTransition(host, t);
        }
        launchOptions.setVisibility(on ? View.VISIBLE : View.GONE);
        View chevron = findViewById(R.id.launch_chevron);
        if (chevron != null) {
            float to = on ? 90f : -90f;
            if (animate && !Glass.reduceMotion()) {
                chevron.animate().rotation(to).setDuration(360).setInterpolator(Glass.EMPHASIZED).start();
            } else {
                chevron.setRotation(to);
            }
        }
        View expand = findViewById(R.id.launch_expand);
        if (expand != null) {
            expand.setContentDescription(on ? "Hide launch options" : "Show launch options");
        }
    }

    /** Re-reads mode and multiplier into the launch panel without firing listeners. */
    private void syncLaunchPanel() {
        syncing = true;
        modeGroup.select(prefs.mode() == Prefs.MODE_SHIZUKU ? 1 : 0, true, false);
        multiplierGroup.select(prefs.multiplier() - 2, true, false);
        timingChart.setMultiplier(prefs.multiplier(), true);
        syncing = false;
    }

    private void showSelection() {
        String pkg = prefs.targetPackage();
        if (pkg.isEmpty()) {
            selIcon.setImageResource(R.drawable.ic_nav_library);
            ImageViewCompat.setImageTintList(selIcon, ColorStateList.valueOf(getColor(R.color.fg_text_3)));
            GradientDrawable bg = new GradientDrawable();
            bg.setCornerRadius(ui.px(12));
            bg.setColor(0x14FFFFFF);
            selIcon.setBackground(bg);
            int pad = ui.px(10);
            selIcon.setPadding(pad, pad, pad, pad);
            selName.setText("No game selected");
            selDetail.setText("Choose one from the library");
        } else {
            ImageViewCompat.setImageTintList(selIcon, null); // the real icon colours
            selIcon.setBackground(null);
            selIcon.setPadding(0, 0, 0, 0);
            AppLibrary.icon(selIcon, pkg);
            selName.setText(prefs.targetLabel());
            selDetail.setText(BuildConfig.QUEST ? (prefs.targetVr() ? "VR game · VR Boost" : "Flat app · frame generation")
                    : pkg);
            if (!Glass.reduceMotion() && selIcon.isLaidOut()) {
                selIcon.setScaleX(0.8f);
                selIcon.setScaleY(0.8f);
                selIcon.setAlpha(0.4f);
                selIcon.animate().scaleX(1f).scaleY(1f).alpha(1f).setDuration(520)
                        .setInterpolator(Glass.SPRING).start();
            }
        }
        // VR games are not frame-generated: no multiplier for them
        boolean vr = prefs.targetVr();
        View multLabel = findViewById(R.id.label_multiplier);
        if (multLabel != null) multLabel.setVisibility(vr ? View.GONE : View.VISIBLE);
        if (multiplierGroup != null) multiplierGroup.setVisibility(vr ? View.GONE : View.VISIBLE);
        if (timingChart != null) timingChart.setVisibility(vr ? View.GONE : View.VISIBLE);
        if (vrBoostColumn != null && vrBoostShownFor != null && !vrBoostShownFor.equals(pkg)) rebuildVrBoost();
    }

    private String generatorName() {
        if (prefs.processor() == NativeEngine.PROCESSOR_HYBRID) return "CPU + GPU";
        if (prefs.processor() == NativeEngine.PROCESSOR_CPU) return "CPU";
        if (prefs.processor() == NativeEngine.PROCESSOR_LSFG_CPU) return lsfgImported() ? "LSFG + CPU" : "CPU + GPU";
        switch (prefs.backend()) {
            case NativeEngine.BACKEND_LSFG: return "LSFG";
            case NativeEngine.BACKEND_BUILTIN: return "Built-in";
            case NativeEngine.BACKEND_ZEROFG: return "ZeroFG";
            case NativeEngine.BACKEND_GHOST: return "Ghost";
            case NativeEngine.BACKEND_EXTRAP: return "Extrapolate";
            case NativeEngine.BACKEND_PAN: return "Pan";
            default: return lsfgImported() ? "LSFG" : "Built-in";
        }
    }

    private void updateLaunchButton(boolean running) {
        if (launchShowsStop != null && launchShowsStop == running) return;
        boolean first = launchShowsStop == null;
        launchShowsStop = running;
        Drawable next = Glass.panel(this, 26, running ? Glass.Style.DANGER : Glass.Style.PRIMARY);
        Drawable prev = launchButton.getBackground();
        if (first || prev == null || Glass.reduceMotion()) {
            launchButton.setBackground(next);
        } else {
            TransitionDrawable t = new TransitionDrawable(new Drawable[] {prev, next});
            t.setCrossFadeEnabled(true);
            launchButton.setBackground(t);
            t.startTransition(220);
        }
        int fg = getColor(running ? R.color.fg_bad : R.color.fg_on_accent);
        launchButton.setText(running ? R.string.stop : R.string.launch);
        launchButton.setTextColor(fg);
        launchButton.setIconResource(running ? R.drawable.ic_stop : R.drawable.ic_play);
        launchButton.setIconTint(ColorStateList.valueOf(fg));
    }

    // --- library ------------------------------------------------------------------------------

    private void loadApps() {
        AppLibrary.load(this, list -> {
            if (isDestroyed()) return;
            apps = list;
            if (adapter != null) onAppsLoaded();
        });
    }

    private void setupLibrary(View page) {
        RecyclerView grid = page.findViewById(R.id.app_grid);
        libraryCount = page.findViewById(R.id.library_count);
        libraryEmpty = page.findViewById(R.id.library_empty);
        page.findViewById(R.id.search_box).setBackground(Glass.panel(this, 22, Glass.Style.CONTROL));
        GridLayoutManager glm = new GridLayoutManager(this, 4);
        grid.setLayoutManager(glm);
        grid.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int span = Math.max(3, (r - l) / ui.target(96));
            if (glm.getSpanCount() != span) glm.setSpanCount(span);
        });
        adapter = new AppLibrary.Adapter(app -> {
            pickTarget(app);
        });
        adapter.setSelected(prefs.targetPackage());
        grid.setAdapter(adapter);

        EditText search = page.findViewById(R.id.search);
        View clear = page.findViewById(R.id.search_clear);
        clear.setOnClickListener(v -> search.setText(""));
        search.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                clear.setVisibility(s.length() > 0 ? View.VISIBLE : View.GONE);
                adapter.setQuery(s.toString());
                updateLibraryCount();
            }

            @Override
            public void afterTextChanged(Editable s) {}
        });
        String[] tabs = BuildConfig.QUEST ? new String[] {"VR games", "Flat apps"} : new String[] {"Games", "All apps"};
        filterGroup = ui.toggleGroup(tabs, 0, v -> {
            if (syncing) return;
            prefs.putBool("gamesOnly", v == 0);
            adapter.setGamesOnly(v == 0);
            updateLibraryCount();
        });
        ((FrameLayout) page.findViewById(R.id.filter_slot)).addView(filterGroup);
        libraryCount.setText("Loading apps…");
        if (apps != null) onAppsLoaded();
    }

    private void onAppsLoaded() {
        boolean firstFill = adapter.getItemCount() == 0;
        adapter.setApps(recentFirst());
        RecyclerView grid = libraryCount == null ? null
                : ((View) libraryCount.getParent()).findViewById(R.id.app_grid);
        if (firstFill && grid != null && !Glass.reduceMotion()) {
            // the library fills in tile by tile
            android.view.animation.AnimationSet a = new android.view.animation.AnimationSet(true);
            a.addAnimation(new android.view.animation.AlphaAnimation(0f, 1f));
            a.addAnimation(new android.view.animation.ScaleAnimation(0.88f, 1f, 0.88f, 1f,
                    android.view.animation.Animation.RELATIVE_TO_SELF, 0.5f,
                    android.view.animation.Animation.RELATIVE_TO_SELF, 0.5f));
            a.setDuration(360);
            a.setInterpolator(Glass.EMPHASIZED_DECELERATE);
            android.view.animation.LayoutAnimationController c = new android.view.animation.LayoutAnimationController(a, 0.06f);
            grid.setLayoutAnimation(c);
            grid.scheduleLayoutAnimation();
        }
        boolean gamesOnly = prefs.raw().getBoolean("gamesOnly", true) && (adapter.hasGames() || BuildConfig.QUEST);
        syncing = true;
        filterGroup.select(gamesOnly ? 0 : 1, false, false);
        syncing = false;
        filterGroup.setVisibility(adapter.hasGames() || BuildConfig.QUEST ? View.VISIBLE : View.GONE);
        adapter.setGamesOnly(gamesOnly);
        updateLibraryCount();
    }

    private void updateLibraryCount() {
        if (apps == null || adapter == null) return;
        int n = adapter.shownCount();
        boolean games = adapter.gamesOnly();
        if (BuildConfig.QUEST) {
            libraryCount.setText(n + (games ? (n == 1 ? " VR game" : " VR games") : (n == 1 ? " flat app" : " flat apps")));
            libraryEmpty.setVisibility(n == 0 ? View.VISIBLE : View.GONE);
            libraryEmpty.setText(games ? "No VR games found." : "No flat apps match your search.");
            return;
        }
        libraryCount.setText(n + (games ? (n == 1 ? " game" : " games") : (n == 1 ? " app" : " apps"))
                + (prefs.recents().isEmpty() ? "" : " · recently played first"));
        libraryEmpty.setVisibility(n == 0 ? View.VISIBLE : View.GONE);
        libraryEmpty.setText(games ? "No games found.\nShow all apps to pick any app."
                : "No apps match your search.");
    }

    // --- tuning page --------------------------------------------------------------------------

    private void buildTuning(LinearLayout p) {
        ui.pageHeader(p, "Tuning", "Changes apply immediately, even while a game is running.");
        lastSession = ui.footnote(p, "");
        showLastSession();

        LinearLayout pre = ui.section(p, "Preset");
        boolean elite = Prefs.isSnapdragon8Elite();
        presetRows.clear();
        presetIds.clear();
        for (int i = 0; i < Prefs.PRESET_NAMES.length; i++) {
            if (!Prefs.presetVisible(i)) continue;
            final int preset = i;
            presetIds.add(i);
            UiKit.Row r = ui.row(pre, R.drawable.ic_check_circle, Prefs.PRESET_NAMES[i], Prefs.PRESET_DETAILS[i],
                    v -> applyPreset(preset));
            if ((i == Prefs.PRESET_ELITE && elite) || (i == Prefs.PRESET_QUEST && BuildConfig.QUEST))
                r.trailing.addView(ui.badge("Recommended", R.color.fg_accent));
            r.view.setTag(r);
            presetRows.add(r.view);
        }
        updatePresetRows();
        ui.footnote(p, "This device: " + Prefs.deviceName() + ". Changing any setting below switches to a "
                + "custom configuration.");

        LinearLayout per = ui.section(p, "Per game");
        ui.toggle(per, "Remember settings per game", "Each game keeps its own mode and tuning, and gets them back "
                + "when you pick it. A game you haven't tuned yet starts from the current settings",
                prefs.perGame(), v -> prefs.putBool("perGame", v));

        LinearLayout dev = ui.section(p, "This device");
        deviceCard = new DeviceCard(this, ui, prefs::processor);
        dev.addView(deviceCard);
        LinearLayout chipRow = ui.buttonRow(dev);
        ui.addButton(chipRow, ui.button("Pick chip image", false, v -> chipPicker.launch(
                new PickVisualMediaRequest.Builder()
                        .setMediaType(ActivityResultContracts.PickVisualMedia.ImageOnly.INSTANCE).build())));
        ui.addButton(chipRow, ui.button("Use drawn chip", false, v -> deviceCard.setChipImage(null)));

        LinearLayout proc = ui.section(p, "Processor");
        TextView[] procNote = new TextView[1];
        // shown order -> NativeEngine.PROCESSOR_*
        final int[] procOrder = {NativeEngine.PROCESSOR_GPU, NativeEngine.PROCESSOR_LSFG_CPU,
            NativeEngine.PROCESSOR_HYBRID, NativeEngine.PROCESSOR_CPU};
        int procShown = 0;
        for (int i = 0; i < procOrder.length; i++) if (procOrder[i] == prefs.processor()) procShown = i;
        ui.segmented(proc, "Run frame generation on", new String[] {"GPU", "LSFG+CPU", "CPU+GPU", "CPU"}, procShown, i -> {
            int v = procOrder[i];
            if (v == prefs.processor()) return;
            prefs.putInt("processor", v);
            customized();
            procNote[0].setText(processorNote(v));
            lockUpscalers();
            pushSettings();
            refresh();
            if (sessionRunning()) snack("The processor change applies on the next launch");
        });
        procNote[0] = ui.paragraph(proc, processorNote(prefs.processor()));
        procNote[0].setPadding(ui.px(16), 0, ui.px(16), ui.px(12));
        ui.toggle(proc, "Protect game FPS", "If frame generation costs the game frames, ease off automatically "
                + "and give the game priority on the GPU. Cost: none; it only lowers the generator's GPU use", prefs.protectGame(), v -> setBool("protectGame", v));
        if (!BuildConfig.QUEST) {
            ui.toggle(proc, "Max GPU clocks (root)", "Keeps the GPU at full speed while frame generation runs, "
                    + "so frames don't wait for it to ramp up. Uses more battery and heat. Needs root through "
                    + "Sui or Shizuku started with root. Cost: no extra GPU work, more power and heat", prefs.raw().getBoolean("gpuBoost", false), v -> {
                prefs.putBool("gpuBoost", v);
                if (v && !ShizukuHelper.root()) snack("Needs root: install Sui, or start Shizuku with root");
                if (v && sessionRunning()) snack("Applies on the next launch");
            });
        }

        LinearLayout gen = ui.section(p, "Frame generation");
        // Extrapolate and Pan are Ghost with "Low latency" / "Camera motion only" on: more segments truncate on phones
        final MaterialSwitch[] lowLatency = new MaterialSwitch[1];
        final MaterialSwitch[] panOnly = new MaterialSwitch[1];
        final TextView[] genNote = new TextView[1];
        final View[] zeroFlow = new View[2];
        final boolean extrap = prefs.backend() == NativeEngine.BACKEND_EXTRAP;
        final boolean pan = prefs.backend() == NativeEngine.BACKEND_PAN;
        final int shownGen = extrap || pan ? NativeEngine.BACKEND_GHOST : prefs.backend();
        final GlassSegmented genPick = ui.segmented(gen, "Generator",
                new String[] {"Auto", "LSFG", "Built-in", "ZeroFG", "Ghost"}, shownGen, v -> {
            boolean ghost = v == NativeEngine.BACKEND_GHOST;
            if (!ghost) { lowLatency[0].setChecked(false); panOnly[0].setChecked(false); }
            prefs.putInt("backend", !ghost ? v : lowLatency[0].isChecked() ? NativeEngine.BACKEND_EXTRAP
                    : panOnly[0].isChecked() ? NativeEngine.BACKEND_PAN : v);
            genNote[0].setText(generatorNote(v));
            for (View z : zeroFlow) z.setVisibility(v == NativeEngine.BACKEND_ZEROFG ? View.VISIBLE : View.GONE);
            rowOf(lowLatency[0], gen).setVisibility(ghost ? View.VISIBLE : View.GONE);
            rowOf(panOnly[0], gen).setVisibility(ghost ? View.VISIBLE : View.GONE);
            customized();
            pushSettings();
            refresh();
        });
        genNote[0] = ui.paragraph(gen, generatorNote(shownGen));
        genNote[0].setPadding(ui.px(16), 0, ui.px(16), ui.px(12));
        zeroFlow[0] = rowOf(ui.segmented(gen, "Flow scale", new String[] {"Auto", "50%", "25%", "12%"},
                prefs.zerofgFlow(), v -> setInt("zerofgFlow", v)), gen);
        zeroFlow[1] = ui.paragraph(gen, "Size of the motion search compared with the captured picture. The picture itself "
                + "keeps its full resolution.\n"
                + "Auto: about 25%, and 12% while your phone is hot.\n"
                + "50%: finest motion, GPU very high, much more work than 25%. 25%: GPU high. "
                + "12%: GPU high, somewhat less work than 25%, with softer edges on moving objects. CPU very low for all.");
        for (View z : zeroFlow) z.setVisibility(shownGen == NativeEngine.BACKEND_ZEROFG ? View.VISIBLE : View.GONE);
        // only offered under Ghost, so switching it never changes the generator behind the user's back
        lowLatency[0] = ui.toggle(gen, "Low latency", "Show new frames right away instead of holding one back. "
                + "Adds no delay, with more artifacts on sudden motion. Cost: the same GPU as Ghost", extrap, v -> {
            if (v == (prefs.backend() == NativeEngine.BACKEND_EXTRAP)) return; // programmatic change
            prefs.putInt("backend", v ? NativeEngine.BACKEND_EXTRAP : NativeEngine.BACKEND_GHOST);
            if (v) panOnly[0].setChecked(false); // one Ghost variant at a time
            customized();
            pushSettings();
            refresh();
        });
        panOnly[0] = ui.toggle(gen, "Camera motion only", "Track one motion for the whole picture. The cheapest "
                + "option and sharp on pans and scrolling; objects moving on their own may stutter. "
                + "Cost: GPU low, CPU very low", pan, v -> {
            if (v == (prefs.backend() == NativeEngine.BACKEND_PAN)) return; // programmatic change
            prefs.putInt("backend", v ? NativeEngine.BACKEND_PAN : NativeEngine.BACKEND_GHOST);
            if (v) lowLatency[0].setChecked(false);
            customized();
            pushSettings();
            refresh();
        });
        rowOf(lowLatency[0], gen).setVisibility(shownGen == NativeEngine.BACKEND_GHOST ? View.VISIBLE : View.GONE);
        rowOf(panOnly[0], gen).setVisibility(shownGen == NativeEngine.BACKEND_GHOST ? View.VISIBLE : View.GONE);
        ui.toggle(gen, "Adaptive pacing", "Never queue more frames than the display can show. Cost: none; it can save GPU work",
                prefs.adaptive(), v -> setBool("adaptive", v));
        hudSwitch = ui.toggle(gen, "Performance overlay", "Frame rate, generator and GPU time on screen. "
                + "The notification and the in-game menu can hide it too. Cost: GPU tiny (one small overlay draw), CPU tiny",
                prefs.showHud(), v -> setBool("hud", v));
        ui.toggle(gen, "Performance graph", "Last minute of fps and battery temperature under the overlay. "
                + "Needs the performance overlay. Cost: GPU tiny, CPU tiny (one temperature read per second)", prefs.showGraph(), v -> setBool("hudGraph", v));

        LinearLayout aim = ui.section(p, "Crosshair");
        ui.segmented(aim, "Style", Crosshair.STYLES, prefs.crosshair(), v -> setLook("crosshair", v));
        ui.segmented(aim, "Colour", Crosshair.COLORS, prefs.crosshairColor(), v -> setLook("crosshairColor", v));
        ui.slider(aim, "Size", "Cost: GPU tiny (one small overlay draw), CPU none. Some competitive games forbid "
                + "crosshair overlays: check the rules of yours first.", 12, 64, 2, prefs.crosshairSize(), v -> v + " dp",
                v -> setLook("crosshairSize", v));

        LinearLayout cap = ui.section(p, "Capture");
        ui.slider(cap, "Resolution", "Lower is cheaper. In Shizuku mode this is also the game's render "
                + "resolution. Applies on the next launch. Cost: every GPU and CPU step scales with the pixel count, "
                + "so 70% is about half the work of 100%.", 50, 100, 5, prefs.renderScalePercent(), v -> v + "%",
                v -> {
                    prefs.putInt("renderScale", v);
                    customized();
                    pushSettings();
                });

        LinearLayout up = ui.section(p, "Upscaling");
        upscalerGroup = ui.segmented(up, "Upscaler", Prefs.UPSCALERS, prefs.upscaler(), v -> setInt("upscaler", v));
        lockUpscalers();
        ui.paragraph(up, "For frames captured below your screen resolution. Works on GPU and CPU + GPU processors. "
                + "All upscalers run on the GPU at screen size; CPU cost is none.\n"
                + "Bilinear: plain stretch. GPU none.\n"
                + "FSR 1: AMD's edge-adaptive upscaler. GPU low (12 texture reads per pixel).\n"
                + "SGSR: Qualcomm's Game Super Resolution 1, sharp. GPU lowest of the sharp ones on Adreno "
                + "(one pass, about 4 reads per pixel).\n"
                + "Lanczos: classic sharp filter. GPU low to medium (16 reads per pixel).\n"
                + "GSR 2: Qualcomm's temporal upscaler, fed by our own motion estimate. Best at 50% "
                + "Resolution and in motion; at 67% it is about equal to SGSR and slightly softer. GPU medium: "
                + "one copy at capture size, then one pass with about 18 reads per pixel, and two "
                + "screen-size history images in memory. With generators other than Built-in it also runs a "
                + "quarter-size motion estimate. Can ghost on fast motion.");
        ui.segmented(up, "Anti-aliasing", Prefs.AA_MODES, prefs.aa(), v -> setInt("aa", v));
        ui.paragraph(up, "Smooths jagged edges before upscaling, at capture size. FXAA: GPU low (one pass), CPU none. "
                + "TAA: GPU low (one pass plus one history image), CPU none; calms shimmer on slow scenes, "
                + "but without the game's motion data it can soften fast motion. GSR 2 already "
                + "blends frames, so TAA adds little there.");
        ui.slider(up, "Sharpness", "Contrast-adaptive sharpening (RCAS) after upscaling. 0% turns it off. Cost: GPU low (5 reads per "
                + "pixel, merged into the final draw), CPU none.", 0, 100, 5,
                prefs.sharpnessPercent(), v -> v + "%", v -> {
                    prefs.putInt("sharpness", v);
                    customized();
                    pushSettings();
                });
        ui.slider(up, "Vivid colours", "Makes dull colours stronger and leaves already vivid ones mostly alone. 0% turns it off. "
                + "Not applied with the CPU processor. Cost: GPU tiny (a few operations in the final draw), CPU none.", 0, 100, 5,
                prefs.vibrancePercent(), v -> v + "%", v -> {
                    prefs.putInt("vibrance", v);
                    customized();
                    pushSettings();
                });
        ui.footnote(p, "Pair an upscaler with a lower Resolution: in Shizuku mode the game then renders "
                + "fewer pixels and the upscaler rebuilds the detail for the screen. In overlay mode the game "
                + "still renders at full resolution, so there an upscaler only costs detail: keep Resolution "
                + "at 100%. The overlay names the upscaler while it runs. FSR 2/3/4, DLSS and XeSS need the "
                + "game's own motion vectors and depth, which a captured frame doesn't have. GSR 2 here "
                + "uses an estimate of the motion instead, with no depth.");

        LinearLayout lsfg = ui.section(p, "LSFG");
        ui.slider(lsfg, "Flow scale", "Resolution of the motion estimation. Lower is faster. Cost: GPU, the biggest part of LSFG (about half "
                + "of LSFG 4's GPU time at 50%); the GPU work shrinks with the square of this value. CPU none.", 25, 100, 5,
                prefs.lsfgFlowPercent(), v -> v + "%", v -> {
                    prefs.putInt("lsfgFlow", v);
                    customized();
                    pushSettings();
                });
        ui.toggle(lsfg, "LSFG 4 model", "Newer model from Lossless Scaling 3.3+. Falls back to 3.1 if your DLL or GPU lacks it. Cost: GPU "
                + "higher than 3.1. The log shows its GPU ms per stage every 10 s",
                prefs.lsfgModel4(), v -> setBool("lsfg4", v));
        ui.toggle(lsfg, "Performance mode", "Lighter shader set, recommended on phones. Cost: GPU, much lower than quality mode",
                prefs.lsfgPerformance(), v -> setBool("lsfgPerf", v));
        ui.toggle(lsfg, "FP16 shaders", "Half-precision maths in LSFG where it does not change the picture. Turn off if LSFG shows artifacts. Cost: lowers GPU time",
                prefs.allowFp16(), v -> setBool("fp16", v));

        LinearLayout builtin = ui.section(p, "Built-in generator");
        ui.segmented(builtin, "Motion quality", new String[] {"Fast", "Balanced", "Quality"},
                prefs.builtinQuality(), v -> {
                    prefs.putInt("builtinQuality", v);
                    customized();
                    pushSettings();
                });
        ui.paragraph(builtin, "Fast: GPU lowest, coarse motion. Balanced: GPU low. Quality: GPU medium, finer "
                + "motion search. On CPU processors the same steps cost CPU time instead of GPU time.");

        LinearLayout shz = ui.section(p, "Shizuku mode");
        ui.segmented(shz, "Orientation", new String[] {"Landscape", "Portrait", "Current"},
                prefs.orientation(), v -> prefs.putInt("orientation", v));
        ui.toggle(shz, "Restart the game on launch", "Needed when the game is already open",
                prefs.restartApp(), v -> prefs.putBool("restartApp", v));
        ui.toggle(shz, "Free memory on launch", "Closes cached background apps 5 seconds after the game starts. Helps when "
                + "memory is short, otherwise the gain is small; those apps open slower next time. Cost: GPU none, CPU a "
                + "short burst once", prefs.freeMemory(), v -> prefs.putBool("freeMemory", v));
        if (!BuildConfig.QUEST) {
            ui.toggle(shz, "Mouse clicks as touch", "Samsung DeX or a Bluetooth mouse: left click and drag "
                    + "touch the game, right click is back, the wheel scrolls. Turn off for games with "
                    + "their own mouse support", prefs.mouseAsTouch(), v -> prefs.putBool("mouseAsTouch", v));
        }

        LinearLayout adv = ui.section(p, "Display");
        ui.toggle(adv, "Align to vsync", "Present mid-refresh for even frame pacing",
                prefs.vsyncAlign(), v -> setBool("vsync", v));
        ui.toggle(adv, "Swapchain pre-rotation", "Turn off if the picture appears rotated",
                prefs.preRotate(), v -> setBool("preRotate", v));
        if (!BuildConfig.QUEST) buildMonitors(p);

        LinearLayout look = ui.section(p, "Appearance");
        ui.segmented(look, "Theme", new String[] {"Light table", "AMOLED black"}, prefs.theme(), v -> {
            if (v == prefs.theme()) return;
            prefs.putInt("theme", v);
            recreate();
        });
        if (prefs.theme() == Prefs.THEME_GLASS) {
            ui.toggle(look, "Liquid glass", Glass.lensSupported()
                            ? "The dock and floating buttons become clear glass that bends the page scrolling under them"
                            : "This phone can't run the glass shader",
                    prefs.liquidGlass(), v -> {
                        prefs.putBool("liquidGlass", v);
                        recreate();
                    });
            buildBackgroundPicker(look);
        } else {
            ui.paragraph(look, "Lamp colour and liquid glass are available with the Light table theme.");
        }

        LinearLayout logs = ui.section(p, "Logs");
        ui.paragraph(logs, "What the app and the GPU engine did, this session and the one before. "
                + "Share it when reporting a problem.");
        LinearLayout logRow = ui.buttonRow(logs);
        ui.addButton(logRow, ui.button("View", true, v -> showLogs()));
        ui.addButton(logRow, ui.button("Copy", false, v -> {
            getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("Hyperframe log", AppLog.read()));
            snack("Log copied");
        }));
        ui.addButton(logRow, ui.button("Share", false, v -> startActivity(Intent.createChooser(
                new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, AppLog.read()),
                "Share log"))));
    }

    private void showLogs() {
        TextView tv = new TextView(this);
        tv.setText(AppLog.read());
        tv.setTypeface(android.graphics.Typeface.MONOSPACE);
        tv.setTextSize(11);
        tv.setTextIsSelectable(true);
        tv.setPadding(ui.px(16), ui.px(8), ui.px(16), ui.px(8));
        ScrollView sv = new ScrollView(this);
        sv.addView(tv);
        sv.post(() -> sv.fullScroll(View.FOCUS_DOWN)); // newest lines last
        new MaterialAlertDialogBuilder(this).setTitle("Logs").setView(sv)
                .setPositiveButton("Close", null).show();
    }

    // --- background colour ----------------------------------------------------------------

    private static final int[] BG_PRESETS = {0xFF3B82F6, 0xFF8B5CF6, 0xFFEC4899, 0xFFEF4444, 0xFFF97316,
        0xFFEAB308, 0xFF22C55E, 0xFF14B8A6, 0xFF06B6D4, 0xFFE5E7EB};
    private final List<UiKit.Swatch> bgSwatches = new ArrayList<>();
    private ColorSlider hueSlider, satSlider, valSlider;
    private EditText hexField;
    private final float[] bgHsv = new float[3];
    private boolean bgSyncing;

    private void buildBackgroundPicker(LinearLayout group) {
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setPadding(ui.px(16), ui.px(14), ui.px(16), ui.px(14));
        group.addView(box);
        box.addView(ui.text("Lamp colour", R.style.FgRowTitle));
        TextView sub = ui.text("The light under the table. Warm is the default; any colour tints the glow.",
                R.style.FgBody);
        sub.setPadding(0, ui.px(2), 0, ui.px(10));
        box.addView(sub);

        android.widget.HorizontalScrollView hs = new android.widget.HorizontalScrollView(this);
        hs.setHorizontalScrollBarEnabled(false);
        hs.setClipToPadding(false);
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(android.view.Gravity.CENTER_VERTICAL);
        hs.addView(row);
        box.addView(hs);
        bgSwatches.clear();
        UiKit.Swatch aurora = ui.swatch(0, "Warm lamp", v -> chooseBackground(Prefs.BG_AURORA, prefs.backgroundColor()));
        row.addView(aurora);
        bgSwatches.add(aurora);
        for (int c : BG_PRESETS) {
            UiKit.Swatch sw = ui.swatch(c, String.format("#%06X", c & 0xFFFFFF),
                    v -> chooseBackground(Prefs.BG_CUSTOM, c));
            row.addView(sw);
            bgSwatches.add(sw);
        }

        Color.colorToHSV(prefs.backgroundColor(), bgHsv);
        hueSlider = colorSliderRow(box, "Hue");
        satSlider = colorSliderRow(box, "Saturation");
        valSlider = colorSliderRow(box, "Brightness");
        hueSlider.setColors(new int[] {0xFFFF0000, 0xFFFFFF00, 0xFF00FF00, 0xFF00FFFF, 0xFF0000FF, 0xFFFF00FF,
            0xFFFF0000});
        hueSlider.setListener((v, done) -> {
            bgHsv[0] = v * 360f;
            onSliderColor(done);
        });
        satSlider.setListener((v, done) -> {
            bgHsv[1] = v;
            onSliderColor(done);
        });
        valSlider.setListener((v, done) -> {
            bgHsv[2] = v;
            onSliderColor(done);
        });

        LinearLayout hexRow = new LinearLayout(this);
        hexRow.setOrientation(LinearLayout.HORIZONTAL);
        hexRow.setGravity(android.view.Gravity.CENTER_VERTICAL);
        hexRow.setPadding(0, ui.px(6), 0, 0);
        TextView hexLabel = ui.text("Hex", R.style.FgBody);
        hexRow.addView(hexLabel, new LinearLayout.LayoutParams(ui.px(84), ViewGroup.LayoutParams.WRAP_CONTENT));
        hexField = new EditText(this);
        hexField.setBackground(Glass.panel(this, 14, Glass.Style.CONTROL));
        hexField.setPadding(ui.px(14), ui.px(8), ui.px(14), ui.px(8));
        hexField.setTextColor(getColor(R.color.fg_text));
        hexField.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 15);
        hexField.setSingleLine(true);
        hexField.setFontFeatureSettings("tnum");
        hexField.setInputType(android.text.InputType.TYPE_CLASS_TEXT
                | android.text.InputType.TYPE_TEXT_FLAG_CAP_CHARACTERS
                | android.text.InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        hexField.setImeOptions(android.view.inputmethod.EditorInfo.IME_ACTION_DONE
                | android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        hexField.setFilters(new android.text.InputFilter[] {new android.text.InputFilter.LengthFilter(7)});
        hexField.setContentDescription("Lamp colour as a hex code");
        hexField.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence q, int a, int b, int c) {}

            @Override
            public void onTextChanged(CharSequence q, int a, int b, int c) {}

            @Override
            public void afterTextChanged(Editable e) {
                if (bgSyncing) return;
                Integer c = parseHex(e.toString());
                if (c != null) chooseBackground(Prefs.BG_CUSTOM, c);
            }
        });
        hexRow.addView(hexField, new LinearLayout.LayoutParams(ui.px(130), ViewGroup.LayoutParams.WRAP_CONTENT));
        box.addView(hexRow);
        syncBackgroundControls();
    }

    private ColorSlider colorSliderRow(LinearLayout box, String label) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(android.view.Gravity.CENTER_VERTICAL);
        row.setPadding(0, ui.px(4), 0, 0);
        row.addView(ui.text(label, R.style.FgBody), new LinearLayout.LayoutParams(ui.px(84),
                ViewGroup.LayoutParams.WRAP_CONTENT));
        ColorSlider s = new ColorSlider(this);
        s.setContentDescription("Lamp " + label.toLowerCase(java.util.Locale.ROOT));
        row.addView(s, new LinearLayout.LayoutParams(0, ui.px(40), 1));
        box.addView(row);
        return s;
    }

    static Integer parseHex(String text) {
        String t = text == null ? "" : text.trim();
        if (t.startsWith("#")) t = t.substring(1);
        if (!t.matches("[0-9a-fA-F]{6}")) return null;
        return 0xFF000000 | Integer.parseInt(t, 16);
    }

    private void onSliderColor(boolean done) {
        int c = Color.HSVToColor(bgHsv);
        background.setPalette(c);
        if (done) prefs.setBackground(Prefs.BG_CUSTOM, c);
        syncBackgroundControls(c, Prefs.BG_CUSTOM, false);
    }

    /** Applies a background choice live and saves it. */
    private void chooseBackground(int style, int color) {
        prefs.setBackground(style, color);
        background.setPalette(style == Prefs.BG_CUSTOM ? color : 0);
        if (style == Prefs.BG_CUSTOM) Color.colorToHSV(color, bgHsv);
        syncBackgroundControls();
    }

    private void syncBackgroundControls() {
        syncBackgroundControls(prefs.backgroundColor(), prefs.backgroundStyle(), true);
    }

    /** Updates swatches, slider gradients and positions and the hex text without feedback loops. */
    private void syncBackgroundControls(int color, int style, boolean moveSliders) {
        if (hueSlider == null) return;
        for (int i = 0; i < bgSwatches.size(); i++) {
            boolean sel = i == 0 ? style == Prefs.BG_AURORA
                    : style == Prefs.BG_CUSTOM && (BG_PRESETS[i - 1] | 0xFF000000) == (color | 0xFF000000);
            bgSwatches.get(i).setChosen(sel);
        }
        float h = bgHsv[0], sat = bgHsv[1];
        satSlider.setColors(new int[] {Color.HSVToColor(new float[] {h, 0f, Math.max(0.35f, bgHsv[2])}),
            Color.HSVToColor(new float[] {h, 1f, Math.max(0.35f, bgHsv[2])})});
        valSlider.setColors(new int[] {Color.BLACK, Color.HSVToColor(new float[] {h, sat, 1f})});
        if (moveSliders) {
            hueSlider.setValue(h / 360f);
            satSlider.setValue(sat);
            valSlider.setValue(bgHsv[2]);
        }
        String hex = String.format("#%06X", color & 0xFFFFFF);
        if (hexField != null && !hexField.hasFocus() && !hex.contentEquals(hexField.getText())) {
            bgSyncing = true;
            hexField.setText(hex);
            bgSyncing = false;
        }
    }

    private static String generatorNote(int backend) {
        switch (backend) {
            case NativeEngine.BACKEND_LSFG:
                return "Lossless Scaling's generator, from your own Lossless.dll.\n"
                        + "Cost: GPU high, the most of any generator. About half of it is the motion "
                        + "estimation, so Flow scale and Performance mode are the big savings. CPU very low.";
            case NativeEngine.BACKEND_BUILTIN:
                return "Works on every device, with no files to import.\n"
                        + "Cost: GPU low to medium (set by Motion quality). CPU very low on the GPU processor; "
                        + "on CPU processors the motion search moves to the CPU.";
            case NativeEngine.BACKEND_ZEROFG:
                return "Needs a Vulkan 1.3 GPU and generates up to 4x. Without one, the built-in generator is used.\n"
                        + "Cost: GPU high (dense motion for every pixel). CPU very low.";
            case NativeEngine.BACKEND_GHOST:
                return "Tracks how each part of the picture moves and draws the frames in between. "
                        + "Runs on any GPU and generates up to 4x. If the game slows down, try Camera motion only "
                        + "or a lower Resolution.\n"
                        + "Cost: GPU medium (block matching on a small pyramid). Camera motion only: GPU low, "
                        + "the cheapest generator. Low latency: same as Ghost. CPU very low.";
            default:
                return "Uses LSFG when Lossless.dll is imported, otherwise the built-in generator.\n"
                        + "Cost: the same as the generator it picks.";
        }
    }

    /** The settings row (direct child of {@code group}) that holds {@code v}. */
    private static View rowOf(View v, ViewGroup group) {
        while (v.getParent() != group) v = (View) v.getParent();
        return v;
    }

    private static String processorNote(int processor) {
        switch (processor) {
            case NativeEngine.PROCESSOR_HYBRID:
                return "The CPU finds the motion; the GPU only draws each frame. Best for GPU-heavy games "
                        + "such as Minecraft with shaders. Uses the built-in generator.\n"
                        + "Cost: CPU medium to high (motion search on 4 threads: 3 workers + the render thread). "
                        + "GPU low (one warp and draw per generated frame).";
            case NativeEngine.PROCESSOR_CPU:
                return "Everything runs on the CPU cores, so Hyperframe uses no GPU time at all. Uses the "
                        + "built-in generator; lower the resolution if the CPU can't keep up.\n"
                        + "Cost: CPU high (motion search and drawing on 4 threads, plus a copy of every frame). "
                        + "GPU none. Expect more heat on the CPU cores.";
            case NativeEngine.PROCESSOR_LSFG_CPU:
                return "LSFG quality while the game has GPU to spare. When the game starts losing frames "
                        + "(Protect game FPS), the CPU takes over finding the motion and the GPU only draws "
                        + "the frames, then LSFG comes back once the game recovers. LSFG itself only runs on "
                        + "the GPU; without Lossless.dll this works like CPU + GPU.\n"
                        + "Cost: GPU high while LSFG runs, CPU very low. After handover: CPU medium to high "
                        + "(4 threads), GPU low.";
            default:
                return "Fastest generation and the only option for LSFG. Can slow down games that "
                        + "already use the whole GPU.\n"
                        + "Cost: GPU medium to high (motion search and drawing, depends on the generator). "
                        + "CPU very low (only records and submits GPU work).";
        }
    }

    /** Blurs SGSR and GSR 2 where they can't run (CPU processor, or no Vulkan 1.1). */
    private void lockUpscalers() {
        if (upscalerGroup == null) return;
        for (int u = 0; u < Prefs.UPSCALERS.length; u++)
            upscalerGroup.setOptionEnabled(u, Prefs.upscalerSupported(u, prefs.processor()));
    }

    private void setInt(String key, int v) {
        prefs.putInt(key, v);
        customized();
        pushSettings();
        refresh();
    }

    private void showLastSession() {
        if (lastSession == null) return; // the Tuning page is built when first opened
        lastSession.setText("Last session: " + prefs.lastSession());
        lastSession.setVisibility(prefs.lastSession().isEmpty() ? View.GONE : View.VISIBLE);
    }

    /** Drawn over the game, so it doesn't change the preset. */
    private void setLook(String key, int v) {
        prefs.putInt(key, v);
        pushSettings();
    }

    private void setBool(String key, boolean v) {
        prefs.putBool(key, v);
        if (!"hud".equals(key) && !"hudGraph".equals(key)) customized();
        pushSettings();
        refresh();
    }

    /** A manual tuning change leaves the active preset. */
    private void customized() {
        prefs.markCustom();
        updatePresetRows();
    }

    private void updatePresetRows() {
        for (int i = 0; i < presetRows.size(); i++) {
            UiKit.Row r = (UiKit.Row) presetRows.get(i).getTag();
            boolean sel = prefs.preset() == presetIds.get(i);
            boolean was = Boolean.TRUE.equals(r.icon.getTag());
            r.icon.setTag(sel);
            r.icon.setVisibility(View.VISIBLE);
            r.icon.setImageResource(sel ? R.drawable.ic_check_circle : R.drawable.ic_radio_off);
            ui.tint(r.icon, sel ? R.color.fg_accent : R.color.fg_text_3);
            if (sel && !was && r.icon.isLaidOut() && !Glass.reduceMotion()) {
                r.icon.setScaleX(0.5f);
                r.icon.setScaleY(0.5f);
                r.icon.animate().scaleX(1f).scaleY(1f).setDuration(560)
                        .setInterpolator(Glass.SPRING).start();
            }
        }
    }

    private void applyPreset(int preset) {
        prefs.applyPreset(preset);
        settingsChanged();
        snack("Preset applied: " + Prefs.PRESET_NAMES[preset]);
    }

    /** Rebuilds the tuning page in place (keeping its scroll position) after outside changes. */
    private void rebuildTuning() {
        View old = pages.get(R.id.nav_generator);
        if (old == null) return;
        int scrollY = 0;
        if (old instanceof ViewGroup && ((ViewGroup) old).getChildAt(0) instanceof ScrollView) {
            scrollY = ((ViewGroup) old).getChildAt(0).getScrollY();
        }
        boolean visible = old.getVisibility() == View.VISIBLE;
        int index = pageContainer.indexOfChild(old);
        pageContainer.removeView(old);
        View page = buildPage(R.id.nav_generator);
        page.setVisibility(visible ? View.VISIBLE : View.GONE);
        pages.put(R.id.nav_generator, page);
        pageContainer.addView(page, index, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        int y = scrollY;
        View scroll = ((ViewGroup) page).getChildAt(0);
        scroll.post(() -> scroll.scrollTo(0, y));
    }

    // --- LSFG page ----------------------------------------------------------------------------

    private void buildLsfg(LinearLayout p) {
        ui.pageHeader(p, "Lossless Scaling", "Optional: LSFG 3.1 or LSFG 4 frame generation from your own copy.");
        LinearLayout c = ui.section(p, "Lossless.dll");
        lsfgRow = ui.row(c, R.drawable.ic_error, "Not imported", null, null);
        lsfgProgress = new LinearProgressIndicator(this);
        lsfgProgress.setIndeterminate(true);
        lsfgProgress.setTrackCornerRadius(ui.px(2));
        lsfgProgress.setVisibility(View.GONE);
        LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        plp.setMargins(ui.px(16), 0, ui.px(16), ui.px(8));
        c.addView(lsfgProgress, plp);
        LinearLayout row = ui.buttonRow(c);
        MaterialButton imp = ui.button("Import Lossless.dll", true, v -> pickDll());
        imp.setIconResource(R.drawable.ic_upload);
        imp.setIconSize(ui.px(18));
        ui.addButton(row, imp);
        lsfgRemove = ui.button("Remove", false, v -> {
            if (new File(getFilesDir(), "lsfg_shaders.bin").delete()) snack("LSFG shaders removed");
            refresh();
            pushSettings();
        });
        ui.addButton(row, lsfgRemove);
        ui.footnote(p, "Find it in your Lossless Scaling install, e.g. Steam/steamapps/common/Lossless Scaling/"
                + "Lossless.dll. Hyperframe reads only the frame generation shaders (converting older Direct3D "
                + "versions to Vulkan once), keeps them in private storage and deletes its copy of the DLL.");

        LinearLayout info = ui.section(p, "Good to know");
        ui.row(info, R.drawable.ic_check_circle, "Stays on your phone",
                "The shaders are never uploaded or shared.", null);
        ui.row(info, R.drawable.ic_nav_lsfg, "Automatic fallback",
                "If your GPU can't run LSFG, Hyperframe tells you why and uses the built-in generator.", null);
        ui.row(info, R.drawable.ic_nav_tune, "Keep it fast",
                "Performance mode and a lower flow scale are much cheaper.", null);
    }

    // --- setup page ---------------------------------------------------------------------------

    private void buildSetup(LinearLayout p) {
        if (BuildConfig.QUEST) {
            ui.pageHeader(p, "Setup", "Hyperframe VR needs Shizuku for VR Boost and for frame generation.");
            LinearLayout shz = ui.section(p, "Shizuku");
            shizukuRow = ui.row(shz, R.drawable.ic_error, "Shizuku", null, null);
            LinearLayout how = ui.section(p, "How to start Shizuku on Quest");
            ui.row(how, 0, "1. Developer mode", "In the Meta Horizon app on your phone, open your headset's "
                    + "settings and turn on Developer mode, then restart the headset.", null);
            ui.row(how, 0, "2. Install Shizuku", "Sideload the Shizuku app (shizuku.rikka.app) onto the headset, "
                    + "like Hyperframe VR.", null);
            ui.row(how, 0, "3. Start it", "Connect the headset to a computer with a USB cable, allow USB "
                    + "debugging in the headset, and run the command Shizuku shows under \u201cStart via "
                    + "connected computer\u201d. Repeat this after every reboot.", null);
            ui.row(how, 0, "4. Allow Hyperframe VR", "Come back here and tap Grant.", null);
            ui.footnote(p, "Shizuku runs Hyperframe VR's helper with the same rights as a USB debugging connection: "
                    + "it creates the private display for flat games and sets the VR Boost values.");
            updateSetup();
            return;
        }
        ui.pageHeader(p, "Setup", "What each mode needs. Everything here is one-time.");
        LinearLayout cap = ui.section(p, "Screen capture mode");
        a11yRow = ui.row(cap, R.drawable.ic_error, "Accessibility overlay", null, null);
        overlayRow = ui.row(cap, R.drawable.ic_error, "Display over other apps", null, null);
        notifRow = ui.row(cap, R.drawable.ic_error, "Notifications", null, null);
        ui.footnote(p, "The accessibility overlay covers the game at full opacity while touches still reach it; "
                + "Hyperframe reads nothing through it. Without it the fallback overlay is limited to 80% opacity.");
        LinearLayout shz = ui.section(p, "Shizuku mode");
        shizukuRow = ui.row(shz, R.drawable.ic_error, "Shizuku", null, null);
        ui.footnote(p, "Shizuku mode runs the game on a private virtual display: no capture dialog, no overlay, "
                + "lowest latency. Shizuku can also switch on the accessibility overlay for you. Rooted? "
                + "Install the Sui module (Magisk or KernelSU) and skip the Shizuku app, or start Shizuku with root; "
                + "either unlocks the root options.");
        updateSetup();
    }

    private void updateSetup() {
        if (BuildConfig.QUEST && shizukuRow != null) {
            boolean avail = ShizukuHelper.available(), granted = ShizukuHelper.granted();
            setupRow(shizukuRow, granted, granted ? "Ready" : avail ? "Running · needs permission" : "Not running",
                    granted ? null : avail ? ui.button("Grant", true, v -> ShizukuHelper.request())
                            : ui.button("Get Shizuku", false, v -> openUrl("https://shizuku.rikka.app/")));
            return;
        }
        if (a11yRow == null) return;
        boolean a11y = FgAccessibilityService.isEnabled(this);
        boolean overlay = Settings.canDrawOverlays(this);
        boolean notif = checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED;
        boolean shzAvail = ShizukuHelper.available();
        boolean shzGranted = ShizukuHelper.granted();

        setupRow(a11yRow, a11y, a11y ? "On" : "Off · recommended for screen capture",
                a11y ? null : ui.button(shzGranted ? "Enable" : "Open settings", true,
                        v -> {
                            if (ShizukuHelper.granted()) enableA11yViaShizuku();
                            else openA11ySettings();
                        }));
        setupRow(overlayRow, overlay, overlay ? "Allowed" : "Not allowed · fallback overlay",
                overlay ? null : ui.button("Allow", false, v -> startActivity(new Intent(
                        Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName())))));
        setupRow(notifRow, notif, notif ? "Allowed · pause and stop controls" : "Off · pause and stop controls",
                notif ? null : ui.button("Allow", false, v -> requestNotifications()));
        String shzText = shzGranted ? (ShizukuHelper.root() ? "Ready · root" : "Ready")
                : shzAvail ? "Running · needs permission" : "Not running";
        setupRow(shizukuRow, shzGranted, shzText, shzGranted ? null : shzAvail
                ? ui.button("Grant", true, v -> ShizukuHelper.request())
                : ui.button("Get Shizuku", false, v -> openUrl("https://shizuku.rikka.app/")));
    }

    private void setupRow(UiKit.Row r, boolean ok, String status, MaterialButton action) {
        ui.setStatusIcon(r.icon, ok);
        r.setSubtitle(status);
        r.trailing.removeAllViews();
        if (action != null) r.trailing.addView(action, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ui.target(48)));
    }

    private void requestNotifications() {
        if (shouldShowRequestPermissionRationale(Manifest.permission.POST_NOTIFICATIONS)
                || !prefs.raw().getBoolean("notifAsked2", false)) {
            prefs.putBool("notifAsked2", true);
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATIONS);
        } else {
            startActivity(new Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS)
                    .putExtra(Settings.EXTRA_APP_PACKAGE, getPackageName()));
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, @NonNull String[] permissions,
                                           @NonNull int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        refresh();
    }

    // --- VR Boost (Hyperframe VR) -------------------------------------------------------------

    @Override
    public VrBoost vrBoost() {
        if (vrBoost == null) vrBoost = new VrBoost(this);
        return vrBoost;
    }

    /** The selected app if it is a VR game, else null. */
    private AppLibrary.App vrTarget() {
        if (!prefs.targetVr() || prefs.targetPackage().isEmpty()) return null;
        return new AppLibrary.App(prefs.targetPackage(), prefs.targetActivity(), prefs.targetLabel(), true, true);
    }

    private void buildVrBoost(LinearLayout p) {
        AppLibrary.App app = vrTarget();
        vrBoostShownFor = prefs.targetPackage();
        ui.pageHeader(p, "VR Boost", "Per-game settings that stop frame drops in VR games.");

        LinearLayout why = ui.section(p, null);
        ui.paragraph(why, "Quest doesn't let any app insert frames into a VR game, and Meta's own Space Warp "
                + "only works in games built for it. When a VR game drops frames, the headset already "
                + "re-projects your head movement; VR Boost removes the cause instead. It makes every frame "
                + "cheaper to render (resolution, foveated rendering) and lets the chip run faster (CPU and "
                + "GPU levels). Flat (2D) games get real frame generation: pick one under Flat apps.");

        LinearLayout game = ui.section(p, "Game");
        if (app == null) {
            UiKit.Row r = ui.row(game, R.drawable.ic_nav_library, "No VR game selected",
                    "Pick one under VR games in the library", v -> go(R.id.nav_library));
            r.trailing.addView(ui.chevron());
            return;
        }
        UiKit.Row g = ui.row(game, 0, app.label, app.pkg, v -> go(R.id.nav_library));
        g.trailing.addView(ui.chevron());
        VrProfile prof = vrBoost().profile(app.pkg);
        vrSummary = g.subtitle;
        g.setSubtitle(prof.summary());

        LinearLayout pre = ui.section(p, "Preset");
        vrPresetRows.clear();
        for (int i = 0; i < VrProfile.PRESET_NAMES.length; i++) {
            final int idx = i;
            UiKit.Row r = ui.row(pre, R.drawable.ic_radio_off, VrProfile.PRESET_NAMES[i], VrProfile.PRESET_DETAILS[i],
                    v -> {
                        vrBoost().save(app.pkg, VrProfile.preset(idx));
                        rebuildVrBoost();
                        refresh();
                    });
            if (i == 1) r.trailing.addView(ui.badge("Recommended", R.color.fg_accent));
            r.view.setTag(r);
            vrPresetRows.add(r.view);
        }
        updateVrPresetRows(prof);

        LinearLayout set = ui.section(p, "Settings");
        int[] rates = VrProfile.REFRESH_RATES;
        int rateIdx = 0;
        for (int i = 0; i < rates.length; i++) if (rates[i] == prof.refreshHz) rateIdx = i + 1;
        ui.segmented(set, "Refresh rate", new String[] {"Game", "72 Hz", "90 Hz", "120 Hz"}, rateIdx, v -> {
            prof.refreshHz = v == 0 ? 0 : rates[v - 1];
            vrChanged(app, prof);
        });
        ui.slider(set, "Render resolution", "Per eye. 100% = " + VrProfile.STOCK_W + " × " + VrProfile.STOCK_H
                        + ", the Quest 3 / 3S default. Lowering it is the biggest win against frame drops.",
                45, 150, 5, prof.resolutionPct == 0 ? 45 : prof.resolutionPct,
                v -> v <= 45 ? "Game" : v + "%", v -> {
                    prof.resolutionPct = v <= 45 ? 0 : v;
                    vrChanged(app, prof);
                });
        ui.segmented(set, "Foveated rendering", new String[] {"Game", "Off", "Low", "Med", "High", "Max"},
                prof.foveation + 1, v -> {
                    prof.foveation = v - 1;
                    vrChanged(app, prof);
                });
        ui.segmented(set, "Dynamic foveation", new String[] {"Game", "On", "Off"},
                prof.dynamicFoveation < 0 ? 0 : prof.dynamicFoveation == 1 ? 1 : 2, v -> {
                    prof.dynamicFoveation = v == 0 ? -1 : v == 1 ? 1 : 0;
                    vrChanged(app, prof);
                });
        ui.slider(set, "CPU level", "Higher runs the processor faster: warmer and more battery.", -1, 5, 1,
                prof.cpuLevel, v -> v < 0 ? "Game" : String.valueOf(v), v -> {
                    prof.cpuLevel = v;
                    vrChanged(app, prof);
                });
        ui.slider(set, "GPU level", "Higher runs the graphics faster: warmer and more battery.", -1, 5, 1,
                prof.gpuLevel, v -> v < 0 ? "Game" : String.valueOf(v), v -> {
                    prof.gpuLevel = v;
                    vrChanged(app, prof);
                });

        LinearLayout act = ui.section(p, "Apply");
        LinearLayout row = ui.buttonRow(act);
        MaterialButton go = ui.button("Boost & launch", true, v -> boostAndLaunch());
        go.setIconResource(R.drawable.ic_play);
        go.setIconSize(ui.px(18));
        ui.addButton(row, go);
        ui.addButton(row, ui.button("Reset headset", false, v -> {
            if (!ShizukuHelper.granted()) {
                snackWithSetup("Shizuku isn't ready");
                return;
            }
            VrBoost.reset(this, err -> snack(err == null ? "All VR games use their own settings again" : err));
        }));
        ui.addButton(row, ui.button("Check live values", false, v -> showLiveValues()));
        ui.footnote(p, "Settings take effect when the game starts, so Boost & launch restarts it. They stay "
                + "active for every VR game until you tap Reset headset or reboot the headset. CPU or GPU "
                + "level 4 and 5 make the headset warmer and drain the battery faster.");
    }

    /** Samsung DeX / external monitors: modes Android offers and a Shizuku refresh request. */
    private void buildMonitors(LinearLayout p) {
        LinearLayout mon = ui.section(p, "Monitor · Samsung DeX");
        java.util.List<android.view.Display> ext = DexSupport.externalDisplays(this);
        if (ext.isEmpty()) {
            ui.paragraph(mon, "Connect a monitor with Samsung DeX to see its refresh rates here. On DeX, "
                    + "Hyperframe opens the game in a resizable window, renders it for the monitor's "
                    + "resolution and takes mouse and keyboard input (Shizuku mode).");
            return;
        }
        boolean dex = DexSupport.isDexMode(this);
        for (android.view.Display d : ext) {
            final int id = d.getDisplayId();
            UiKit.Row r = ui.row(mon, 0, d.getName() + (dex ? " · DeX" : ""), DexSupport.describe(d), null);
            LinearLayout buttons = ui.buttonRow(mon);
            ui.addButton(buttons, ui.button("Request max refresh rate", true, v -> monitorCall(id, r, true)));
            ui.addButton(buttons, ui.button("Reset", false, v -> monitorCall(id, r, false)));
        }
        ui.footnote(p, "Uses Shizuku to ask Android for the monitor's fastest mode. One UI's DeX may still "
                + "keep an external monitor at 60 Hz - no app without root can override that. Frame "
                + "generation fills every refresh the monitor accepts, and adaptive pacing never sends "
                + "more frames than it shows.");
    }

    private void monitorCall(int displayId, UiKit.Row row, boolean request) {
        if (!ShizukuHelper.granted()) {
            snackWithSetup("Shizuku isn't ready");
            return;
        }
        snack(request ? "Asking Android for the fastest mode…" : "Removing the request…");
        ShizukuOneShot.run(this, s -> request ? DexSupport.requestMaxRefresh(this, s, displayId)
                : DexSupport.resetRefresh(s, displayId), msg -> {
            android.view.Display d = getSystemService(android.hardware.display.DisplayManager.class)
                    .getDisplay(displayId);
            if (d != null) row.subtitle.setText(DexSupport.describe(d));
            snack(msg);
        });
    }

    private void vrChanged(AppLibrary.App app, VrProfile prof) {
        prof.sanitize();
        vrBoost().save(app.pkg, prof);
        if (vrSummary != null) vrSummary.setText(prof.summary());
        updateVrPresetRows(prof);
        refresh();
    }

    private void updateVrPresetRows(VrProfile prof) {
        for (int i = 0; i < vrPresetRows.size(); i++) {
            UiKit.Row r = (UiKit.Row) vrPresetRows.get(i).getTag();
            boolean sel = VrProfile.preset(i).properties().equals(prof.properties());
            r.icon.setImageResource(sel ? R.drawable.ic_check_circle : R.drawable.ic_radio_off);
            ui.tint(r.icon, sel ? R.color.fg_accent : R.color.fg_text_3);
        }
    }

    private void rebuildVrBoost() {
        if (vrBoostColumn == null) return;
        View scroll = (View) vrBoostColumn.getParent();
        int y = scroll.getScrollY();
        vrBoostColumn.removeAllViews();
        buildVrBoost(vrBoostColumn);
        scroll.post(() -> scroll.scrollTo(0, y));
    }

    private void boostAndLaunch() {
        AppLibrary.App app = vrTarget();
        if (app == null) {
            snack("Pick a VR game in the library first");
            go(R.id.nav_library);
            return;
        }
        if (!ShizukuHelper.granted()) {
            snackWithSetup("Shizuku isn't ready");
            return;
        }
        VrProfile prof = vrBoost().profile(app.pkg);
        snack("Starting " + app.label + " · " + prof.summary());
        markPlayed();
        VrBoost.applyAndLaunch(this, app, prof, err -> {
            if (err != null) snack(err);
        });
    }

    private void showLiveValues() {
        if (!ShizukuHelper.granted()) {
            snackWithSetup("Shizuku isn't ready");
            return;
        }
        VrBoost.readLive(this, out -> {
            if (isDestroyed()) return;
            StringBuilder sb = new StringBuilder();
            for (String line : out == null ? new String[0] : out.split("\n")) {
                int eq = line.indexOf('=');
                if (eq <= 0) continue;
                String v = line.substring(eq + 1).trim();
                sb.append(line.substring(0, eq).replace("debug.oculus.", "")).append(": ")
                        .append(v.isEmpty() ? "game default" : v).append('\n');
            }
            new MaterialAlertDialogBuilder(this).setTitle("Headset values now")
                    .setMessage(sb.length() == 0 ? "Couldn't read the values" : sb.toString().trim())
                    .setPositiveButton(android.R.string.ok, null).show();
        });
    }

    // --- about page ---------------------------------------------------------------------------

    private void buildAbout(LinearLayout p) {
        ui.pageHeader(p, "About", getString(R.string.app_name) + " " + BuildConfig.VERSION_NAME);
        LinearLayout c = ui.section(p, null);
        ui.paragraph(c, "Frame generation for Android games: LSFG 3.1 or 4 from your own Lossless.dll, or a built-in "
                + "motion-compensated interpolator. One Vulkan device, zero-copy capture, vsync-aligned pacing.");
        UiKit.Row src = ui.row(c, R.drawable.ic_open_in_new, "Source code", "github.com/TheTrueOneAbove/Test-frame-gen",
                v -> openUrl(REPO_URL));
        src.trailing.addView(ui.chevron());
        ui.row(c, R.drawable.ic_nav_about, "License", "GNU General Public License v3.0", null);

        LinearLayout cr = ui.section(p, "Credits");
        ui.row(cr, 0, "lsfg-vk", "PancakeTAS and contributors · LSFG backend (GPL-3.0)", null);
        ui.row(cr, 0, "Lossless Scaling", "THS · shaders come from your own copy", null);
        ui.row(cr, 0, "ZeroFG", "ZeroFG Labs · ZeroFG generator (Apache-2.0 or GPL-2.0-or-later)", null);
        ui.row(cr, 0, "ghostframe", "Alim (Lyamon4) · Ghost and Extrapolate generators (MIT)", null);
        ui.row(cr, 0, "win-fg", "The412Banner · idea for Camera motion only (clean-room, no code used)", null);
        ui.row(cr, 0, "DXVK DXBC compiler", "Philip Rebohle and contributors (zlib)", null);
        ui.row(cr, 0, "LSFG-Android", "FrankBarretta · Android port reference", null);
        ui.row(cr, 0, "Shizuku", "RikkaApps", null);
        ui.row(cr, 0, "Material Symbols", "Google · icons (Apache 2.0)", null);

        LinearLayout pr = ui.section(p, "Privacy");
        ui.paragraph(pr, "Hyperframe has no accounts, ads or analytics. Only the assistant uses the internet, and "
                + "only when you send it a message: the chat, your Hyperframe settings and your device model go "
                + "to the AI provider you configured, with your own API key.");
    }

    // --- state --------------------------------------------------------------------------------

    @Override
    public boolean lsfgImported() {
        return new File(getFilesDir(), "lsfg_shaders.bin").isFile();
    }

    private void refresh() {
        if (launchButton == null) return;
        boolean shizukuMode = prefs.mode() == Prefs.MODE_SHIZUKU;
        boolean running = sessionRunning();
        showLastSession();
        boolean a11y = FgAccessibilityService.isEnabled(this);
        boolean overlay = Settings.canDrawOverlays(this);
        boolean shzGranted = ShizukuHelper.granted();

        updateLaunchButton(running);
        String gen = generatorName() + " " + prefs.multiplier() + "×";
        String hint;
        boolean ready;
        boolean vrTarget = prefs.targetVr() && !running;
        launchButton.setText(running ? getString(R.string.stop) : vrTarget ? "Boost & launch" : getString(R.string.launch));
        if (vrTarget) {
            ready = shzGranted;
            hint = shzGranted ? "VR Boost: " + vrBoost().profile(prefs.targetPackage()).summary()
                    : "Shizuku isn't ready · see Setup";
        } else if (running) {
            hint = "Running · " + gen;
            ready = true;
        } else if (shizukuMode) {
            ready = shzGranted;
            hint = shzGranted ? gen + " · " + prefs.renderScalePercent() + "% · virtual display"
                    : "Shizuku isn't ready · see Setup";
        } else {
            ready = a11y || overlay;
            hint = ready ? gen + " · " + prefs.renderScalePercent() + "% · choose “A single app” when asked"
                    : "Needs the accessibility overlay · see Setup";
        }
        launchHint.setText(hint);
        if (launchOptions != null && !prefs.targetPackage().isEmpty()) {
            // portrait launch bar: one line that says how it will run, or what is missing
            String modeName = BuildConfig.QUEST ? "" : (shizukuMode ? "Shizuku · " : "Capture · ");
            boolean fsr = prefs.upscaler() > 0 && prefs.renderScalePercent() < 100 && prefs.processor() != NativeEngine.PROCESSOR_CPU;
            String compact = running ? "Running · " + gen : vrTarget ? hint
                    : modeName + gen + " · " + prefs.renderScalePercent() + "%" + (fsr ? " + " + Prefs.UPSCALERS[prefs.upscaler()] : "");
            String missing = vrTarget || shizukuMode ? "Shizuku off · see Setup" : "Overlay off · see Setup";
            selDetail.setText(ready || running ? compact : missing);
            selDetail.setTextColor(getColor(ready || running ? R.color.fg_text_2 : R.color.fg_warn));
        }

        String status = running ? "Running" : ready ? "Ready" : "Setup needed";
        int dotColor = getColor(running || ready ? R.color.fg_ok : R.color.fg_warn);
        if (!status.equals(shownStatus)) {
            boolean first = shownStatus == null;
            shownStatus = status;
            Runnable apply = () -> {
                headerStatus.setText(status);
                Drawable dot = getDrawable(R.drawable.bg_dot);
                if (dot != null) {
                    dot = dot.mutate();
                    dot.setTint(dotColor);
                }
                headerStatus.setCompoundDrawablesRelativeWithIntrinsicBounds(dot, null, null, null);
            };
            if (first || Glass.reduceMotion()) {
                apply.run();
            } else {
                // cross-fade the chip, then pop it back in
                headerStatus.animate().cancel();
                headerStatus.animate().alpha(0f).scaleX(0.94f).scaleY(0.94f).setDuration(140)
                        .setInterpolator(Glass.EMPHASIZED_ACCELERATE).withEndAction(() -> {
                            apply.run();
                            headerStatus.animate().alpha(1f).scaleX(1f).scaleY(1f).setDuration(480)
                                    .setInterpolator(Glass.SPRING).start();
                        }).start();
            }
        }

        if (lsfgRow != null && !importing) {
            boolean imported = lsfgImported();
            ui.setStatusIcon(lsfgRow.icon, imported);
            lsfgRow.title.setText(imported ? "Imported" : "Not imported");
            lsfgRow.setSubtitle(imported ? "LSFG is available" : "The built-in generator is used");
            lsfgRemove.setVisibility(imported ? View.VISIBLE : View.GONE);
        }
        updateSetup();
    }

    private void pushSettings() {
        if (CaptureService.isRunning())
            startService(new Intent(this, CaptureService.class).setAction(CaptureService.ACTION_APPLY));
        VirtualDisplayActivity.applyLive();
    }

    static boolean sessionRunning() {
        return CaptureService.isRunning() || VirtualDisplayActivity.isRunning();
    }

    private Snackbar styled(String msg) {
        Snackbar s = Snackbar.make(root, msg, Snackbar.LENGTH_LONG)
                .setBackgroundTint(Glass.amoled(this) ? 0xFF121216 : 0xF2161C2E)
                .setTextColor(getColor(R.color.fg_text))
                .setActionTextColor(getColor(R.color.fg_accent));
        s.setAnimationMode(Snackbar.ANIMATION_MODE_FADE);
        if (dock != null) s.setAnchorView(dock); // above the floating dock, not over the navigation
        return s;
    }

    /**
     * DeX / monitor: open the game window on this display, as large as the display, rather than
     * in a small default freeform window. Null (= defaults) on phones.
     */
    private Bundle sessionLaunchOptions() {
        android.view.Display display = DexSupport.displayOf(this);
        if (display == null || !DexSupport.desktop(this)) return null;
        android.app.ActivityOptions o = android.app.ActivityOptions.makeBasic();
        o.setLaunchDisplayId(display.getDisplayId());
        android.graphics.Rect bounds = getWindowManager().getMaximumWindowMetrics().getBounds();
        o.setLaunchBounds(bounds);
        return o.toBundle();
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

    // --- assistant host -----------------------------------------------------------------------

    @Override
    public Prefs prefs() {
        return prefs;
    }

    @Override
    public List<AppLibrary.App> apps() {
        return apps;
    }

    @Override
    public void selectApp(AppLibrary.App app) {
        if (adapter != null) adapter.setSelected(app.pkg);
        pickTarget(app);
    }

    private void pickTarget(AppLibrary.App app) {
        boolean restored = prefs.setTarget(app.pkg, app.activity, app.label, app.vr);
        if (restored) {
            // not pushed: a session still running belongs to the previous game
            rebuildTuning();
            syncLaunchPanel();
            snack("Your settings for " + app.label + " are back");
        }
        showSelection();
        refresh();
    }

    /** Moves the launched game to the front of the library. */
    private void markPlayed() {
        prefs.addRecent(prefs.targetPackage());
        if (adapter == null || apps == null) return;
        adapter.setApps(recentFirst());
        updateLibraryCount();
    }

    private List<AppLibrary.App> recentFirst() {
        List<String> recents = prefs.recents();
        List<AppLibrary.App> sorted = new ArrayList<>(apps);
        sorted.sort(java.util.Comparator.comparingInt(a -> {
            int i = recents.indexOf(a.pkg);
            return i < 0 ? Integer.MAX_VALUE : i;
        }));
        return sorted;
    }

    @Override
    public void openPage(String page) {
        int id;
        switch (page) {
            case "tuning": id = R.id.nav_generator; break;
            case "lsfg": id = R.id.nav_lsfg; break;
            case "setup": id = R.id.nav_setup; break;
            case "about": id = R.id.nav_about; break;
            case "vr_boost": id = BuildConfig.QUEST ? R.id.nav_vrboost : R.id.nav_library; break;
            default: id = R.id.nav_library; break;
        }
        go(id);
    }

    @Override
    public void settingsChanged() {
        background.setPalette(prefs.backgroundStyle() == Prefs.BG_CUSTOM ? prefs.backgroundColor() : 0);
        rebuildTuning();
        rebuildVrBoost();
        syncLaunchPanel();
        pushSettings();
        refresh();
    }

    @Override
    public JSONObject setupStatus() throws JSONException {
        return new JSONObject()
                .put("shizuku_running", ShizukuHelper.available())
                .put("shizuku_permission", ShizukuHelper.granted())
                .put("accessibility_overlay", FgAccessibilityService.isEnabled(this))
                .put("display_over_other_apps", Settings.canDrawOverlays(this))
                .put("notifications", checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                        == PackageManager.PERMISSION_GRANTED);
    }

    @Override
    public float displayRefreshRate() {
        Display d = getDisplay();
        return d == null ? 60f : d.getRefreshRate();
    }

    // --- launch -------------------------------------------------------------------------------

    private void onLaunch() {
        if (sessionRunning()) {
            if (CaptureService.isRunning())
                startService(new Intent(this, CaptureService.class).setAction(CaptureService.ACTION_STOP));
            VirtualDisplayActivity.stopLive();
            handler.postDelayed(this::refresh, 300);
            return;
        }
        if (prefs.targetPackage().isEmpty() || prefs.targetActivity().isEmpty()) {
            snack("Pick a game from the library first");
            go(R.id.nav_library);
            return;
        }
        if (prefs.targetVr()) {
            boostAndLaunch();
            return;
        }
        if (prefs.mode() == Prefs.MODE_SHIZUKU) {
            if (!ShizukuHelper.granted()) {
                snackWithSetup("Shizuku isn't ready");
                return;
            }
            markPlayed();
            startActivity(new Intent(this, VirtualDisplayActivity.class), sessionLaunchOptions());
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
            markPlayed();
            // bring the chosen game to the front once capture is up
            handler.postDelayed(this::openTargetApp, 700);
            handler.postDelayed(this::refresh, 500);
        } else if (requestCode == REQ_DLL && resultCode == RESULT_OK && data != null && data.getData() != null) {
            importDll(data.getData());
        }
    }

    // --- accessibility helpers ----------------------------------------------------------------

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

    // --- Lossless.dll import ------------------------------------------------------------------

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
        if (lsfgRow != null) {
            lsfgRow.title.setText("Importing");
            lsfgRow.setSubtitle("Reading and converting the shaders…");
        }
        new Thread(() -> {
            File tmp = new File(getCacheDir(), "Lossless" + System.nanoTime() + ".dll"); // an import may outlive a rotation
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
                if (isDestroyed()) return;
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
