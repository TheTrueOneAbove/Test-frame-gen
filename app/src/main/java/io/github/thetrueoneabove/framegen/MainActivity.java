// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Insets;
import android.graphics.Typeface;
import android.media.projection.MediaProjectionConfig;
import android.media.projection.MediaProjectionManager;
import android.net.Uri;
import android.os.Bundle;
import android.provider.Settings;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

import rikka.shizuku.Shizuku;

public final class MainActivity extends Activity {
    private static final int REQ_PROJECTION = 1;
    private static final int REQ_DLL = 2;
    private static final int REQ_NOTIFICATIONS = 3;

    private Prefs prefs;
    private LinearLayout content;
    private TextView permissionsText;
    private LinearLayout permissionButtons;
    private TextView dllText;
    private TextView targetText;
    private Button startButton;
    private View shizukuSection;
    private float dp;

    private final Shizuku.OnRequestPermissionResultListener shizukuListener =
            (code, result) -> runOnUiThread(this::refresh);
    private final Shizuku.OnBinderReceivedListener binderListener = () -> runOnUiThread(this::refresh);
    private final Shizuku.OnBinderDeadListener binderDeadListener = () -> runOnUiThread(this::refresh);

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        prefs = new Prefs(this);
        dp = getResources().getDisplayMetrics().density;
        buildUi();
        Shizuku.addRequestPermissionResultListener(shizukuListener);
        Shizuku.addBinderReceivedListenerSticky(binderListener);
        Shizuku.addBinderDeadListener(binderDeadListener);
        if (checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATIONS);
        }
    }

    @Override
    protected void onDestroy() {
        Shizuku.removeRequestPermissionResultListener(shizukuListener);
        Shizuku.removeBinderReceivedListener(binderListener);
        Shizuku.removeBinderDeadListener(binderDeadListener);
        super.onDestroy();
    }

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
    }

    // --- UI construction -----------------------------------------------------

    private int px(float v) {
        return Math.round(v * dp);
    }

    private TextView header(String text) {
        TextView t = new TextView(this);
        t.setText(text);
        t.setTypeface(Typeface.DEFAULT_BOLD);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        t.setPadding(0, px(20), 0, px(6));
        content.addView(t);
        return t;
    }

    private TextView note(String text) {
        TextView t = new TextView(this);
        t.setText(text);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, 13);
        t.setAlpha(0.8f);
        t.setPadding(0, px(2), 0, px(6));
        content.addView(t);
        return t;
    }

    private Button button(ViewGroup parent, String text, View.OnClickListener l) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setOnClickListener(l);
        parent.addView(b, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        return b;
    }

    private LinearLayout row() {
        LinearLayout r = new LinearLayout(this);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setGravity(Gravity.CENTER_VERTICAL);
        content.addView(r);
        return r;
    }

    private Switch toggle(String text, String key, boolean value) {
        Switch s = new Switch(this);
        s.setText(text);
        s.setChecked(value);
        s.setPadding(0, px(6), 0, px(6));
        s.setOnCheckedChangeListener((b, checked) -> {
            prefs.putBool(key, checked);
            pushSettings();
        });
        content.addView(s);
        return s;
    }

    private Spinner choice(String label, String[] items, int selected, IntConsumer onSelect) {
        TextView t = new TextView(this);
        t.setText(label);
        t.setPadding(0, px(8), 0, 0);
        content.addView(t);
        Spinner sp = new Spinner(this);
        ArrayAdapter<String> ad = new ArrayAdapter<>(this, android.R.layout.simple_spinner_item, items);
        ad.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        sp.setAdapter(ad);
        sp.setSelection(selected);
        sp.setOnItemSelectedListener(new AdapterView.OnItemSelectedListener() {
            @Override
            public void onItemSelected(AdapterView<?> parent, View view, int position, long id) {
                onSelect.accept(position);
                pushSettings();
            }

            @Override
            public void onNothingSelected(AdapterView<?> parent) {}
        });
        content.addView(sp);
        return sp;
    }

    private interface IntConsumer {
        void accept(int v);
    }

    private interface Formatter {
        String format(int v);
    }

    private void slider(String label, int min, int max, int value, Formatter fmt, IntConsumer onChange) {
        TextView t = new TextView(this);
        t.setPadding(0, px(8), 0, 0);
        t.setText(label + ": " + fmt.format(value));
        content.addView(t);
        SeekBar sb = new SeekBar(this);
        sb.setMin(min);
        sb.setMax(max);
        sb.setProgress(value);
        sb.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                t.setText(label + ": " + fmt.format(progress));
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {}

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {
                onChange.accept(seekBar.getProgress());
                pushSettings();
            }
        });
        content.addView(sb);
    }

    private void buildUi() {
        ScrollView scroll = new ScrollView(this);
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(px(20), px(12), px(20), px(32));
        scroll.addView(content);
        scroll.setOnApplyWindowInsetsListener((v, insets) -> {
            Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return WindowInsets.CONSUMED;
        });
        setContentView(scroll);

        TextView title = new TextView(this);
        title.setText("FrameGen");
        title.setTypeface(Typeface.DEFAULT_BOLD);
        title.setTextSize(TypedValue.COMPLEX_UNIT_SP, 26);
        content.addView(title);
        note("Frame generation for Android games. Uses Lossless Scaling's LSFG when you import your own "
                + "Lossless.dll, otherwise FrameGen's built-in motion-compensated interpolation.");

        startButton = new Button(this);
        startButton.setAllCaps(false);
        startButton.setTextSize(TypedValue.COMPLEX_UNIT_SP, 17);
        startButton.setOnClickListener(v -> onStartStop());
        content.addView(startButton, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        // mode
        header("Capture mode");
        RadioGroup modes = new RadioGroup(this);
        RadioButton projection = new RadioButton(this);
        projection.setId(View.generateViewId());
        projection.setText("Screen capture (no root needed)");
        RadioButton shizuku = new RadioButton(this);
        shizuku.setId(View.generateViewId());
        shizuku.setText("Shizuku virtual display (lowest latency)");
        modes.addView(projection);
        modes.addView(shizuku);
        modes.check(prefs.mode() == Prefs.MODE_SHIZUKU ? shizuku.getId() : projection.getId());
        modes.setOnCheckedChangeListener((g, id) -> {
            prefs.putInt("mode", id == shizuku.getId() ? Prefs.MODE_SHIZUKU : Prefs.MODE_PROJECTION);
            refresh();
        });
        content.addView(modes);
        note("Screen capture: start, choose \"A single app\" in the Android dialog and pick your game. "
                + "Shizuku: the game runs on a private virtual display and FrameGen shows it full screen "
                + "(no capture dialog, no overlay). Touches and the back gesture are forwarded.");

        // permissions
        header("Setup");
        permissionsText = note("");
        permissionButtons = new LinearLayout(this);
        permissionButtons.setOrientation(LinearLayout.VERTICAL);
        content.addView(permissionButtons);

        // Shizuku-only settings
        LinearLayout shz = new LinearLayout(this);
        shz.setOrientation(LinearLayout.VERTICAL);
        shizukuSection = shz;
        LinearLayout saved = content;
        content = shz;
        header("Game (Shizuku mode)");
        targetText = note("");
        button(content, "Choose game", v -> AppPicker.show(this, (pkg, act, label) -> {
            prefs.setTarget(pkg, act, label);
            refresh();
        }));
        choice("Orientation", new String[] {"Landscape", "Portrait", "Keep current"}, prefs.orientation(),
                v -> prefs.putInt("orientation", v));
        toggle("Restart the game when launching (needed if it is already open)", "restartApp",
                prefs.restartApp());
        content = saved;
        content.addView(shz);

        // LSFG
        header("Lossless Scaling (optional)");
        dllText = note("");
        LinearLayout dllRow = row();
        button(dllRow, "Import Lossless.dll", v -> pickDll());
        button(dllRow, "Remove", v -> {
            boolean deleted = new File(getFilesDir(), "lsfg_shaders.bin").delete();
            if (deleted) Toast.makeText(this, "LSFG shaders removed", Toast.LENGTH_SHORT).show();
            refresh();
            pushSettings();
        });
        note("Use the Lossless.dll from your own copy of Lossless Scaling (Steam: "
                + "steamapps/common/Lossless Scaling/Lossless.dll). FrameGen extracts the shaders into "
                + "its private storage and deletes its copy of the DLL. Nothing is downloaded or shared.");

        // frame generation settings
        header("Frame generation");
        choice("Generator", new String[] {"Auto (LSFG if imported, else built-in)", "LSFG only (falls back if unavailable)",
                "Built-in only"}, prefs.backend(), v -> prefs.putInt("backend", v));
        choice("Multiplier", new String[] {"2x", "3x", "4x", "5x", "6x"}, prefs.multiplier() - 2,
                v -> prefs.putInt("multiplier", v + 2));
        slider("Capture resolution", 50, 100, prefs.renderScalePercent(), v -> v + "%",
                v -> prefs.putInt("renderScale", v));
        note("Lower capture resolution makes everything cheaper. In Shizuku mode it also lowers the game's "
                + "own render resolution.");
        toggle("Adaptive: never queue more frames than the display can show", "adaptive", prefs.adaptive());
        toggle("Show fps overlay", "hud", prefs.showHud());

        header("LSFG");
        slider("Flow scale", 25, 100, prefs.lsfgFlowPercent(), v -> v + "%", v -> prefs.putInt("lsfgFlow", v));
        toggle("Performance mode (recommended on phones)", "lsfgPerf", prefs.lsfgPerformance());
        toggle("FP16 shaders when supported", "fp16", prefs.allowFp16());

        header("Built-in generator");
        choice("Quality", new String[] {"Fast", "Balanced", "Quality"}, prefs.builtinQuality(),
                v -> prefs.putInt("builtinQuality", v));

        header("Advanced");
        toggle("Align presentation to vsync", "vsync", prefs.vsyncAlign());
        toggle("Swapchain pre-rotation (turn off if the picture is rotated wrongly)", "preRotate",
                prefs.preRotate());
        note("FrameGen " + BuildConfig.VERSION_NAME + " - GPL-3.0. LSFG backend ported from lsfg-vk "
                + "(PancakeTAS and contributors); Lossless Scaling by THS.");
    }

    // --- state -----------------------------------------------------------------

    private void refresh() {
        boolean shizukuMode = prefs.mode() == Prefs.MODE_SHIZUKU;
        boolean running = CaptureService.isRunning();
        startButton.setText(running ? "Stop frame generation" : "Start frame generation");
        shizukuSection.setVisibility(shizukuMode ? View.VISIBLE : View.GONE);

        // validated when imported; a cheap existence check is enough here
        boolean shaders = new File(getFilesDir(), "lsfg_shaders.bin").isFile();
        dllText.setText(shaders ? "LSFG shaders imported - LSFG will be used."
                : "Not imported - the built-in generator will be used.");
        targetText.setText(prefs.targetPackage().isEmpty() ? "No game selected"
                : prefs.targetLabel() + " (" + prefs.targetPackage() + ")");

        StringBuilder sb = new StringBuilder();
        permissionButtons.removeAllViews();
        boolean notif = checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS)
                == PackageManager.PERMISSION_GRANTED;
        boolean overlay = Settings.canDrawOverlays(this);
        boolean a11y = FgAccessibilityService.isEnabled(this);
        boolean shzAvail = ShizukuHelper.available();
        boolean shzGranted = ShizukuHelper.granted();

        if (shizukuMode) {
            sb.append(shzGranted ? "✔ Shizuku ready\n"
                    : shzAvail ? "✖ Shizuku needs permission\n"
                    : "✖ Shizuku is not running (install and start it first)\n");
            if (shzAvail && !shzGranted) button(permissionButtons, "Grant Shizuku access", v -> ShizukuHelper.request());
        } else {
            sb.append(a11y ? "✔ Accessibility overlay on (full opacity, touches pass through)\n"
                    : "✖ Accessibility overlay off (recommended)\n");
            sb.append(overlay ? "✔ Display over other apps allowed\n"
                    : "✖ Display over other apps not allowed\n");
            if (!a11y) {
                if (shzGranted) {
                    button(permissionButtons, "Enable accessibility overlay via Shizuku", v -> enableA11yViaShizuku());
                }
                button(permissionButtons, "Open accessibility settings", v -> openA11ySettings());
            }
            if (!overlay) {
                button(permissionButtons, "Allow display over other apps", v -> startActivity(new Intent(
                        Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:" + getPackageName()))));
            }
            if (!a11y && !overlay) sb.append("One of the two is required.\n");
        }
        sb.append(notif ? "✔ Notifications allowed" : "✖ Notifications off (the Stop control lives there)");
        if (!notif) {
            button(permissionButtons, "Allow notifications", v -> requestPermissions(
                    new String[] {Manifest.permission.POST_NOTIFICATIONS}, REQ_NOTIFICATIONS));
        }
        permissionsText.setText(sb.toString());
    }

    private void pushSettings() {
        if (CaptureService.isRunning()) {
            startService(new Intent(this, CaptureService.class).setAction(CaptureService.ACTION_APPLY));
        }
    }

    private void openA11ySettings() {
        new AlertDialog.Builder(this)
                .setTitle("Accessibility overlay")
                .setMessage("Turn on \"" + getString(R.string.a11y_label) + "\" on the next screen.\n\n"
                        + "If Android says the setting is restricted (sideloaded app): open App info for "
                        + "FrameGen, tap the ⋮ menu and choose \"Allow restricted settings\", then try again.")
                .setPositiveButton("Open settings", (d, w) ->
                        startActivity(new Intent(Settings.ACTION_ACCESSIBILITY_SETTINGS)))
                .setNeutralButton("App info", (d, w) -> startActivity(new Intent(
                        Settings.ACTION_APPLICATION_DETAILS_SETTINGS, Uri.parse("package:" + getPackageName()))))
                .setNegativeButton(android.R.string.cancel, null)
                .show();
    }

    private void enableA11yViaShizuku() {
        Toast.makeText(this, "Enabling via Shizuku...", Toast.LENGTH_SHORT).show();
        ShizukuOneShot.run(this, s -> s.enableAccessibility(
                FgAccessibilityService.component(this).flattenToString(), getPackageName()),
                result -> {
                    Toast.makeText(this, result == null ? "Accessibility overlay enabled" : result,
                            Toast.LENGTH_LONG).show();
                    refresh();
                });
    }

    // --- start / stop ----------------------------------------------------------

    private void onStartStop() {
        if (CaptureService.isRunning()) {
            startService(new Intent(this, CaptureService.class).setAction(CaptureService.ACTION_STOP));
            startButton.postDelayed(this::refresh, 300);
            return;
        }
        if (prefs.mode() == Prefs.MODE_SHIZUKU) {
            if (!ShizukuHelper.granted()) {
                Toast.makeText(this, "Shizuku is not ready (see Setup)", Toast.LENGTH_LONG).show();
                return;
            }
            if (prefs.targetPackage().isEmpty() || prefs.targetActivity().isEmpty()) {
                Toast.makeText(this, "Choose the game first", Toast.LENGTH_LONG).show();
                return;
            }
            startActivity(new Intent(this, VirtualDisplayActivity.class));
            return;
        }
        if (!FgAccessibilityService.isEnabled(this) && !Settings.canDrawOverlays(this)) {
            Toast.makeText(this, "Enable the accessibility overlay or allow display over other apps first",
                    Toast.LENGTH_LONG).show();
            return;
        }
        Toast.makeText(this, "Choose \"A single app\" and pick your game", Toast.LENGTH_LONG).show();
        MediaProjectionManager mpm = getSystemService(MediaProjectionManager.class);
        startActivityForResult(mpm.createScreenCaptureIntent(MediaProjectionConfig.createConfigForUserChoice()),
                REQ_PROJECTION);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode == REQ_PROJECTION) {
            if (resultCode != RESULT_OK || data == null) {
                Toast.makeText(this, "Screen capture was not allowed", Toast.LENGTH_SHORT).show();
                return;
            }
            Intent svc = new Intent(this, CaptureService.class)
                    .setAction(CaptureService.ACTION_START)
                    .putExtra(CaptureService.EXTRA_RESULT_CODE, resultCode)
                    .putExtra(CaptureService.EXTRA_RESULT_DATA, data);
            startForegroundService(svc);
            startButton.postDelayed(this::refresh, 500);
        } else if (requestCode == REQ_DLL && resultCode == RESULT_OK && data != null && data.getData() != null) {
            importDll(data.getData());
        }
    }

    // --- Lossless.dll import ----------------------------------------------------

    private void pickDll() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT)
                .addCategory(Intent.CATEGORY_OPENABLE)
                .setType("*/*");
        startActivityForResult(i, REQ_DLL);
    }

    private void importDll(Uri uri) {
        Toast.makeText(this, "Importing Lossless.dll...", Toast.LENGTH_SHORT).show();
        new Thread(() -> {
            File tmp = new File(getCacheDir(), "Lossless.dll");
            String error;
            try (InputStream in = getContentResolver().openInputStream(uri);
                 OutputStream out = new FileOutputStream(tmp)) {
                if (in == null) throw new java.io.IOException("cannot open file");
                byte[] buf = new byte[1 << 16];
                int n;
                long total = 0;
                while ((n = in.read(buf)) > 0) {
                    out.write(buf, 0, n);
                    total += n;
                    if (total > (512L << 20)) throw new java.io.IOException("file is too large");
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
                if (result == null) {
                    Toast.makeText(this, "LSFG shaders imported", Toast.LENGTH_LONG).show();
                } else {
                    new AlertDialog.Builder(this).setTitle("Import failed")
                            .setMessage(TextUtils.isEmpty(result) ? "Unknown error" : result)
                            .setPositiveButton(android.R.string.ok, null).show();
                }
                refresh();
                pushSettings();
            });
        }, "dll-import").start();
    }
}
