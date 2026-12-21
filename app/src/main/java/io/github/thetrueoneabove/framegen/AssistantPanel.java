// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.animation.ValueAnimator;
import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.Editable;
import android.text.InputType;
import android.text.SpannableStringBuilder;
import android.text.Spanned;
import android.text.TextUtils;
import android.text.TextWatcher;
import android.text.style.BulletSpan;
import android.text.style.ForegroundColorSpan;
import android.text.style.RelativeSizeSpan;
import android.text.style.StyleSpan;
import android.text.style.TypefaceSpan;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

import com.google.android.material.button.MaterialButton;
import com.google.android.material.textfield.MaterialAutoCompleteTextView;
import com.google.android.material.textfield.TextInputEditText;
import com.google.android.material.textfield.TextInputLayout;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * The assistant: a floating liquid-glass sheet anchored to the bottom-left button. It refracts the
 * page behind it (it lives in the {@link GlassHost} overlay layer), hosts the chat and the
 * provider / API key settings.
 */
final class AssistantPanel implements AiSession.Listener {
    private static final ExecutorService IO = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "assistant-io");
        t.setDaemon(true);
        return t;
    });
    private static final String[] SUGGESTIONS = {
        "Optimize Hyperframe for my phone",
        "Why is my frame rate low?",
        "Which mode should I use, Shizuku or screen capture?",
        "What still needs to be set up?",
    };

    private final Activity act;
    private final FrameLayout overlay;
    private final UiKit ui;
    private final AiSettings settings;
    private final AiTools tools;
    private final AiSession session = AiSession.INSTANCE;
    private final boolean amoled;

    private View scrim;
    private LinearLayout sheet;
    private TextView subtitle;
    private FrameLayout body;
    private ScrollView chatScroll;
    private LinearLayout chatColumn;
    private View emptyState;
    private LinearLayout typing;
    private ValueAnimator typingAnim;
    private View composer;
    private EditText input;
    private FrameLayout sendButton;
    private ImageView sendIcon;
    private ScrollView settingsView;
    private int rendered;
    private boolean open;
    private boolean showingSettings;

    // settings form
    private MaterialAutoCompleteTextView providerField;
    private TextInputLayout keyLayout;
    private TextInputEditText keyField;
    private TextInputLayout baseLayout;
    private TextInputEditText baseField;
    private TextInputLayout modelLayout;
    private MaterialAutoCompleteTextView modelField;
    private TextView formStatus;
    private MaterialButton removeKey;
    private AiProvider formProvider;
    private boolean fillingForm;
    private int formRequest;

    AssistantPanel(Activity act, FrameLayout overlay, AiTools.Host host) {
        this.act = act;
        this.overlay = overlay;
        this.ui = new UiKit(act);
        this.settings = new AiSettings(act);
        this.tools = new AiTools(host);
        this.amoled = Glass.amoled(act);
        build();
        session.attach(this, tools);
        render(true);
    }

    boolean isOpen() {
        return open;
    }

    void destroy() {
        session.detach(this);
        stopTyping();
    }

    // --- structure ------------------------------------------------------------------------------

    private void build() {
        overlay.removeAllViews();
        scrim = new View(act);
        scrim.setBackgroundColor(amoled ? 0xCC000000 : 0x8C02040A);
        scrim.setOnClickListener(v -> close());
        overlay.addView(scrim, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));

        sheet = new LinearLayout(act);
        sheet.setOrientation(LinearLayout.VERTICAL);
        sheet.setBackground(Glass.panel(act, 28, Glass.Style.FLOATING));
        sheet.setClipToOutline(true);
        sheet.setClickable(true); // don't let taps fall through to the scrim
        overlay.addView(sheet, sheetParams());

        sheet.addView(header());
        View line = new View(act);
        line.setBackgroundColor(act.getColor(R.color.fg_divider));
        sheet.addView(line, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 1));

        body = new FrameLayout(act);
        sheet.addView(body, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        buildChat();
        buildSettings();

        composer = composer();
        sheet.addView(composer);
    }

    private FrameLayout.LayoutParams sheetParams() {
        android.content.res.Configuration cfg = act.getResources().getConfiguration();
        boolean wide = cfg.screenWidthDp > cfg.screenHeightDp;
        FrameLayout.LayoutParams lp;
        if (wide) {
            int w = ui.px(Math.min(460, cfg.screenWidthDp * 0.55f));
            lp = new FrameLayout.LayoutParams(w, ViewGroup.LayoutParams.MATCH_PARENT, Gravity.BOTTOM | Gravity.START);
            lp.setMargins(ui.px(12), ui.px(12), ui.px(12), ui.px(12));
        } else {
            lp = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT,
                    Gravity.BOTTOM);
            lp.setMargins(ui.px(10), ui.px(Math.max(56, cfg.screenHeightDp * 0.1f)), ui.px(10), ui.px(10));
        }
        return lp;
    }

    private View header() {
        LinearLayout h = new LinearLayout(act);
        h.setOrientation(LinearLayout.HORIZONTAL);
        h.setGravity(Gravity.CENTER_VERTICAL);
        h.setPadding(ui.px(16), ui.px(12), ui.px(6), ui.px(12));

        FrameLayout badge = new FrameLayout(act);
        GradientDrawable circle = new GradientDrawable();
        circle.setShape(GradientDrawable.OVAL);
        circle.setColor(0x2E5CC8FF);
        badge.setBackground(circle);
        ImageView spark = new ImageView(act);
        spark.setImageResource(R.drawable.ic_sparkle);
        ui.tint(spark, R.color.fg_accent);
        badge.addView(spark, new FrameLayout.LayoutParams(ui.px(18), ui.px(18), Gravity.CENTER));
        h.addView(badge, new LinearLayout.LayoutParams(ui.px(36), ui.px(36)));

        LinearLayout texts = new LinearLayout(act);
        texts.setOrientation(LinearLayout.VERTICAL);
        texts.addView(ui.text(act.getString(R.string.assistant), R.style.FgCardTitle));
        subtitle = ui.text("", R.style.FgCaption);
        subtitle.setSingleLine(true);
        subtitle.setEllipsize(TextUtils.TruncateAt.END);
        texts.addView(subtitle);
        LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
        tlp.setMarginStart(ui.px(12));
        h.addView(texts, tlp);

        h.addView(iconButton(R.drawable.ic_refresh, "New chat", v -> session.clear()));
        h.addView(iconButton(R.drawable.ic_key, "AI provider and API key", v -> showSettings(!showingSettings, true)));
        h.addView(iconButton(R.drawable.ic_close, "Close", v -> close()));
        return h;
    }

    private ImageView iconButton(int icon, String description, View.OnClickListener l) {
        ImageView b = new ImageView(act);
        b.setImageResource(icon);
        ui.tint(b, R.color.fg_text_2);
        b.setPadding(ui.px(10), ui.px(10), ui.px(10), ui.px(10));
        TypedValue tv = new TypedValue();
        act.getTheme().resolveAttribute(android.R.attr.selectableItemBackgroundBorderless, tv, true);
        b.setBackgroundResource(tv.resourceId);
        b.setContentDescription(description);
        b.setTooltipText(description);
        b.setOnClickListener(l);
        b.setLayoutParams(new LinearLayout.LayoutParams(ui.target(42), ui.target(42)));
        return b;
    }

    // --- chat -----------------------------------------------------------------------------------

    private void buildChat() {
        chatScroll = new ScrollView(act);
        chatScroll.setVerticalScrollBarEnabled(false);
        chatScroll.setClipToPadding(false);
        chatColumn = new LinearLayout(act);
        chatColumn.setOrientation(LinearLayout.VERTICAL);
        chatColumn.setPadding(ui.px(18), ui.px(8), ui.px(18), ui.px(12));
        chatScroll.addView(chatColumn, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        body.addView(chatScroll, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));

        typing = new LinearLayout(act);
        typing.setOrientation(LinearLayout.HORIZONTAL);
        typing.setPadding(0, ui.px(14), 0, ui.px(6));
        for (int i = 0; i < 3; i++) {
            View dot = new View(act);
            GradientDrawable d = new GradientDrawable();
            d.setShape(GradientDrawable.OVAL);
            d.setColor(act.getColor(R.color.fg_text_2));
            dot.setBackground(d);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ui.px(7), ui.px(7));
            lp.setMarginEnd(ui.px(5));
            typing.addView(dot, lp);
        }

        emptyState = emptyState();
        body.addView(emptyState, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));
    }

    private View emptyState() {
        ScrollView sv = new ScrollView(act);
        sv.setVerticalScrollBarEnabled(false);
        sv.setFillViewport(true);
        LinearLayout col = new LinearLayout(act);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setGravity(Gravity.CENTER);
        col.setPadding(ui.px(20), ui.px(16), ui.px(20), ui.px(16));
        sv.addView(col, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));

        FrameLayout badge = new FrameLayout(act);
        GradientDrawable circle = new GradientDrawable();
        circle.setShape(GradientDrawable.OVAL);
        circle.setColor(0x245CC8FF);
        badge.setBackground(circle);
        ImageView spark = new ImageView(act);
        spark.setImageResource(R.drawable.ic_sparkle);
        ui.tint(spark, R.color.fg_accent);
        badge.addView(spark, new FrameLayout.LayoutParams(ui.px(28), ui.px(28), Gravity.CENTER));
        col.addView(badge, new LinearLayout.LayoutParams(ui.px(56), ui.px(56)));

        TextView title = ui.text("How can I help?", R.style.FgTitle);
        title.setGravity(Gravity.CENTER);
        title.setPadding(0, ui.px(14), 0, ui.px(4));
        col.addView(title);
        TextView body = ui.text("I can check your setup, explain settings and tune Hyperframe for your games.",
                R.style.FgBody);
        body.setGravity(Gravity.CENTER);
        body.setPadding(0, 0, 0, ui.px(18));
        col.addView(body);

        for (String s : SUGGESTIONS) {
            TextView chip = new TextView(act);
            chip.setText(s);
            chip.setTextColor(act.getColor(R.color.fg_text));
            chip.setTextSize(TypedValue.COMPLEX_UNIT_SP, UiKit.sp(14));
            chip.setGravity(Gravity.CENTER_VERTICAL);
            chip.setMinHeight(ui.target(44));
            chip.setPadding(ui.px(16), ui.px(10), ui.px(16), ui.px(10));
            chip.setBackground(Glass.panel(act, 22, Glass.Style.CONTROL));
            chip.setForeground(ripple());
            chip.setOnClickListener(v -> submit(s));
            Glass.pressable(chip);
            LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.WRAP_CONTENT);
            lp.bottomMargin = ui.px(8);
            col.addView(chip, lp);
        }
        return sv;
    }

    private android.graphics.drawable.Drawable ripple() {
        TypedValue tv = new TypedValue();
        act.getTheme().resolveAttribute(android.R.attr.selectableItemBackground, tv, true);
        return act.getDrawable(tv.resourceId);
    }

    private View composer() {
        LinearLayout row = new LinearLayout(act);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.BOTTOM);
        row.setPadding(ui.px(12), ui.px(6), ui.px(12), ui.px(12));

        FrameLayout box = new FrameLayout(act);
        box.setBackground(Glass.panel(act, 22, Glass.Style.CONTROL));
        input = new EditText(act);
        input.setBackground(null);
        input.setHint("Message the assistant");
        input.setHintTextColor(act.getColor(R.color.fg_text_3));
        input.setTextColor(act.getColor(R.color.fg_text));
        input.setTextSize(TypedValue.COMPLEX_UNIT_SP, UiKit.sp(15));
        input.setMaxLines(5);
        input.setMinHeight(ui.target(44));
        input.setGravity(Gravity.CENTER_VERTICAL);
        input.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        input.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        input.setPadding(ui.px(16), ui.px(10), ui.px(16), ui.px(10));
        input.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {}

            @Override
            public void afterTextChanged(Editable s) {
                updateSendButton();
            }
        });
        box.addView(input, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        row.addView(box, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1));

        sendButton = new FrameLayout(act);
        sendButton.setBackground(Glass.panel(act, 22, Glass.Style.PRIMARY));
        sendButton.setForeground(ripple());
        sendButton.setClipToOutline(true);
        sendIcon = new ImageView(act);
        sendIcon.setImageResource(R.drawable.ic_send);
        ui.tint(sendIcon, R.color.fg_on_accent);
        sendButton.addView(sendIcon, new FrameLayout.LayoutParams(ui.px(20), ui.px(20), Gravity.CENTER));
        sendButton.setContentDescription("Send");
        sendButton.setOnClickListener(v -> {
            if (session.busy()) session.cancel();
            else submit(input.getText().toString());
        });
        Glass.pressable(sendButton);
        LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(ui.target(44), ui.target(44));
        slp.setMarginStart(ui.px(8));
        row.addView(sendButton, slp);
        return row;
    }

    private void updateSendButton() {
        boolean busy = session.busy();
        sendIcon.setImageResource(busy ? R.drawable.ic_stop : R.drawable.ic_send);
        sendButton.setContentDescription(busy ? "Stop" : "Send");
        boolean enabled = busy || input.getText().toString().trim().length() > 0;
        sendButton.setEnabled(enabled);
        sendButton.animate().alpha(enabled ? 1f : 0.45f).setDuration(150).start();
    }

    private void submit(String raw) {
        String text = raw == null ? "" : raw.trim();
        if (text.isEmpty() || session.busy()) return;
        if (!settings.configured()) {
            showSettings(true, true);
            setFormStatus("Connect an AI provider first.", false);
            return;
        }
        input.setText("");
        session.send(settings.config(), text);
    }

    @Override
    public void onSessionChanged() {
        render(false);
    }

    private void render(boolean initial) {
        List<AiSession.Item> items = session.items;
        if (items.size() < rendered || initial) {
            chatColumn.removeAllViews();
            rendered = 0;
        }
        chatColumn.removeView(typing);
        boolean animate = !initial;
        while (rendered < items.size()) {
            View v = itemView(items.get(rendered));
            chatColumn.addView(v);
            if (animate) Glass.reveal(v, 0);
            rendered++;
        }
        if (session.busy()) {
            chatColumn.addView(typing);
            startTyping();
        } else {
            stopTyping();
        }
        boolean empty = items.isEmpty() && !session.busy();
        if (!showingSettings) crossfade(emptyState, chatScroll, empty, animate);
        updateSendButton();
        subtitle.setText(settings.summary());
        chatScroll.post(() -> chatScroll.smoothScrollTo(0, chatColumn.getHeight()));
    }

    private void crossfade(View a, View b, boolean showA, boolean animate) {
        View in = showA ? a : b, out = showA ? b : a;
        if (in.getVisibility() == View.VISIBLE && out.getVisibility() != View.VISIBLE) return;
        out.animate().cancel();
        in.animate().cancel();
        if (!animate || Glass.reduceMotion()) {
            out.setVisibility(View.GONE);
            in.setVisibility(View.VISIBLE);
            in.setAlpha(1f);
            return;
        }
        in.setVisibility(View.VISIBLE);
        in.setAlpha(0f);
        in.animate().alpha(1f).setDuration(200).setInterpolator(Glass.STANDARD).start();
        out.animate().alpha(0f).setDuration(120).withEndAction(() -> {
            out.setVisibility(View.GONE);
            out.setAlpha(1f);
        }).start();
    }

    private void startTyping() {
        if (typingAnim != null || Glass.reduceMotion()) return;
        typingAnim = ValueAnimator.ofFloat(0f, 1f);
        typingAnim.setDuration(1100);
        typingAnim.setRepeatCount(ValueAnimator.INFINITE);
        typingAnim.setInterpolator(new android.view.animation.LinearInterpolator());
        typingAnim.addUpdateListener(a -> {
            float t = (float) a.getAnimatedValue();
            for (int i = 0; i < typing.getChildCount(); i++) {
                float phase = (t - i * 0.18f + 1f) % 1f;
                float wave = (float) Math.max(0, Math.sin(phase * Math.PI));
                View d = typing.getChildAt(i);
                d.setAlpha(0.3f + 0.7f * wave);
                d.setTranslationY(-ui.px(3) * wave);
            }
        });
        typingAnim.start();
    }

    private void stopTyping() {
        if (typingAnim != null) typingAnim.cancel();
        typingAnim = null;
    }

    private View itemView(AiSession.Item item) {
        switch (item.kind) {
            case USER: {
                TextView t = new TextView(act);
                t.setText(item.text);
                t.setTextColor(act.getColor(R.color.fg_text));
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, UiKit.sp(15));
                t.setLineSpacing(0, 1.2f);
                t.setTextIsSelectable(true);
                GradientDrawable bubble = new GradientDrawable();
                float r = ui.px(20), s = ui.px(6);
                bubble.setCornerRadii(new float[] {r, r, r, r, s, s, r, r});
                bubble.setColor(amoled ? 0xFF0E2A3A : 0x405CC8FF);
                t.setBackground(bubble);
                t.setPadding(ui.px(14), ui.px(10), ui.px(14), ui.px(10));
                int max = sheet.getWidth() > 0 ? (int) (sheet.getWidth() * 0.78f) : ui.px(300);
                t.setMaxWidth(max);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
                lp.gravity = Gravity.END;
                lp.topMargin = ui.px(14);
                t.setLayoutParams(lp);
                return t;
            }
            case ASSISTANT: {
                TextView t = new TextView(act);
                t.setText(markdown(item.text));
                t.setTextColor(act.getColor(R.color.fg_text));
                t.setTextSize(TypedValue.COMPLEX_UNIT_SP, UiKit.sp(15));
                t.setLineSpacing(0, 1.28f);
                t.setTextIsSelectable(true);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
                lp.topMargin = ui.px(14);
                t.setLayoutParams(lp);
                return t;
            }
            case ACTION:
            case NOTE: {
                LinearLayout row = new LinearLayout(act);
                row.setOrientation(LinearLayout.HORIZONTAL);
                row.setGravity(Gravity.CENTER_VERTICAL);
                ImageView icon = new ImageView(act);
                boolean err = item.retry != null || item.auth || (item.kind == AiSession.Kind.ACTION && isErrorAction(item));
                icon.setImageResource(item.kind == AiSession.Kind.NOTE ? R.drawable.ic_stop
                        : err ? R.drawable.ic_error : R.drawable.ic_check_circle);
                ui.tint(icon, item.kind == AiSession.Kind.NOTE ? R.color.fg_text_3 : err ? R.color.fg_warn : R.color.fg_ok);
                row.addView(icon, new LinearLayout.LayoutParams(ui.px(16), ui.px(16)));
                TextView t = ui.text(item.text, R.style.FgBody);
                LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
                tlp.setMarginStart(ui.px(8));
                row.addView(t, tlp);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
                lp.topMargin = ui.px(10);
                row.setLayoutParams(lp);
                return row;
            }
            default: { // ERROR
                LinearLayout box = new LinearLayout(act);
                box.setOrientation(LinearLayout.VERTICAL);
                box.setPadding(ui.px(14), ui.px(12), ui.px(14), ui.px(6));
                GradientDrawable bg = new GradientDrawable();
                bg.setCornerRadius(ui.px(16));
                bg.setColor(0x1FF5B94A);
                bg.setStroke(Math.max(1, ui.px(0.75f)), 0x40F5B94A);
                box.setBackground(bg);
                LinearLayout row = new LinearLayout(act);
                row.setOrientation(LinearLayout.HORIZONTAL);
                ImageView icon = new ImageView(act);
                icon.setImageResource(R.drawable.ic_error);
                ui.tint(icon, R.color.fg_warn);
                LinearLayout.LayoutParams ilp = new LinearLayout.LayoutParams(ui.px(18), ui.px(18));
                ilp.topMargin = ui.px(1);
                row.addView(icon, ilp);
                TextView t = ui.text(item.text, R.style.FgBody);
                t.setTextColor(act.getColor(R.color.fg_text));
                LinearLayout.LayoutParams tlp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1);
                tlp.setMarginStart(ui.px(10));
                row.addView(t, tlp);
                box.addView(row);
                LinearLayout actions = new LinearLayout(act);
                actions.setOrientation(LinearLayout.HORIZONTAL);
                actions.setGravity(Gravity.END);
                if (item.auth) actions.addView(textButton("Settings", v -> showSettings(true, true)));
                if (item.retry != null) {
                    actions.addView(textButton("Retry", v -> {
                        if (settings.configured()) session.retry(item, settings.config());
                        else showSettings(true, true);
                    }));
                }
                box.addView(actions);
                LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                        ViewGroup.LayoutParams.WRAP_CONTENT);
                lp.topMargin = ui.px(14);
                box.setLayoutParams(lp);
                return box;
            }
        }
    }

    private static boolean isErrorAction(AiSession.Item item) {
        return item.auth;
    }

    private MaterialButton textButton(String text, View.OnClickListener l) {
        MaterialButton b = new MaterialButton(act, null, com.google.android.material.R.attr.materialButtonOutlinedStyle);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(act.getColor(R.color.fg_accent));
        b.setStrokeWidth(0);
        b.setBackgroundTintList(ColorStateList.valueOf(0));
        b.setOnClickListener(l);
        return b;
    }

    // --- minimal markdown -------------------------------------------------------------------

    private static final Pattern INLINE = Pattern.compile("\\*\\*(.+?)\\*\\*|__(.+?)__|`([^`]+)`");

    CharSequence markdown(String md) {
        SpannableStringBuilder sb = new SpannableStringBuilder();
        String[] lines = md.replace("\r", "").split("\n", -1);
        boolean code = false;
        int accent = act.getColor(R.color.fg_accent);
        for (String line : lines) {
            if (line.trim().startsWith("```")) {
                code = !code;
                continue;
            }
            int start = sb.length();
            if (code) {
                sb.append(line);
                sb.setSpan(new TypefaceSpan("monospace"), start, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                sb.setSpan(new RelativeSizeSpan(0.92f), start, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                sb.append('\n');
                continue;
            }
            String l = line;
            boolean heading = false, bullet = false;
            Matcher h = Pattern.compile("^#{1,6}\\s+(.*)$").matcher(l);
            Matcher b = Pattern.compile("^\\s*[-*•]\\s+(.*)$").matcher(l);
            if (h.matches()) {
                l = h.group(1);
                heading = true;
            } else if (b.matches()) {
                l = b.group(1);
                bullet = true;
            }
            appendInline(sb, l, accent);
            if (heading) {
                sb.setSpan(new StyleSpan(Typeface.BOLD), start, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            }
            if (bullet && sb.length() > start) {
                sb.setSpan(new BulletSpan(ui.px(10), act.getColor(R.color.fg_text_2), ui.px(2)), start, sb.length(),
                        Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            }
            sb.append('\n');
        }
        while (sb.length() > 0 && sb.charAt(sb.length() - 1) == '\n') sb.delete(sb.length() - 1, sb.length());
        return sb;
    }

    private static void appendInline(SpannableStringBuilder sb, String text, int accent) {
        Matcher m = INLINE.matcher(text);
        int last = 0;
        while (m.find()) {
            sb.append(text, last, m.start());
            int s = sb.length();
            if (m.group(3) != null) {
                sb.append(m.group(3));
                sb.setSpan(new TypefaceSpan("monospace"), s, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
                sb.setSpan(new ForegroundColorSpan(accent), s, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            } else {
                sb.append(m.group(1) != null ? m.group(1) : m.group(2));
                sb.setSpan(new StyleSpan(Typeface.BOLD), s, sb.length(), Spanned.SPAN_EXCLUSIVE_EXCLUSIVE);
            }
            last = m.end();
        }
        sb.append(text, last, text.length());
    }

    // --- provider settings --------------------------------------------------------------------

    private void buildSettings() {
        settingsView = new ScrollView(act);
        settingsView.setVerticalScrollBarEnabled(false);
        settingsView.setVisibility(View.GONE);
        LinearLayout col = new LinearLayout(act);
        col.setOrientation(LinearLayout.VERTICAL);
        col.setPadding(ui.px(18), ui.px(14), ui.px(18), ui.px(18));
        settingsView.addView(col, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        body.addView(settingsView, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.MATCH_PARENT));

        col.addView(ui.text("AI provider", R.style.FgTitle));
        TextView intro = ui.text("Use your own API key from Anthropic, OpenAI, Google Gemini, OpenRouter, Groq, "
                + "Mistral, DeepSeek, xAI, Together, or any OpenAI-compatible server such as Ollama. "
                + "Paste a key and the provider is detected automatically.", R.style.FgBody);
        intro.setPadding(0, ui.px(4), 0, ui.px(14));
        col.addView(intro);

        TextInputLayout providerLayout = new TextInputLayout(act, null,
                com.google.android.material.R.attr.textInputOutlinedExposedDropdownMenuStyle);
        providerLayout.setHint("Provider");
        providerField = new MaterialAutoCompleteTextView(providerLayout.getContext());
        providerField.setInputType(InputType.TYPE_NULL);
        providerField.setSimpleItems(AiProvider.names());
        providerLayout.addView(providerField, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        providerField.setOnItemClickListener((parent, view, position, id) -> {
            AiProvider p = AiProvider.ALL[position];
            if (p != formProvider) fillForm(p, true);
        });
        col.addView(providerLayout, fieldParams());

        keyLayout = new TextInputLayout(act, null, com.google.android.material.R.attr.textInputOutlinedStyle);
        keyLayout.setHint("API key");
        keyLayout.setEndIconMode(TextInputLayout.END_ICON_PASSWORD_TOGGLE);
        keyField = new TextInputEditText(keyLayout.getContext());
        keyField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        keyField.setSingleLine(true);
        keyField.setTypeface(Typeface.DEFAULT); // password fields default to monospace
        keyField.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI | EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING);
        keyLayout.addView(keyField, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        keyField.addTextChangedListener(new TextWatcher() {
            @Override
            public void beforeTextChanged(CharSequence s, int start, int count, int after) {}

            @Override
            public void onTextChanged(CharSequence s, int start, int before, int count) {}

            @Override
            public void afterTextChanged(Editable s) {
                if (fillingForm) return;
                keyLayout.setError(null);
                AiProvider detected = AiProvider.detect(s.toString());
                if (detected != null && detected != formProvider) {
                    String key = s.toString();
                    fillForm(detected, false);
                    fillingForm = true;
                    keyField.setText(key);
                    keyField.setSelection(key.length());
                    fillingForm = false;
                    keyLayout.setHelperText("Detected a " + detected.name + " key");
                }
            }
        });
        col.addView(keyLayout, fieldParams());

        baseLayout = new TextInputLayout(act, null, com.google.android.material.R.attr.textInputOutlinedStyle);
        baseLayout.setHint("Base URL");
        baseLayout.setPlaceholderText("https://example.com/v1");
        baseField = new TextInputEditText(baseLayout.getContext());
        baseField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        baseField.setSingleLine(true);
        baseLayout.addView(baseField, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        col.addView(baseLayout, fieldParams());

        modelLayout = new TextInputLayout(act, null, com.google.android.material.R.attr.textInputOutlinedStyle);
        modelLayout.setHint("Model");
        modelLayout.setEndIconMode(TextInputLayout.END_ICON_CUSTOM);
        modelLayout.setEndIconDrawable(R.drawable.ic_refresh);
        modelLayout.setEndIconContentDescription("Load the provider's models");
        modelLayout.setEndIconOnClickListener(v -> loadModels(false));
        modelField = new MaterialAutoCompleteTextView(modelLayout.getContext());
        modelField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        modelField.setSingleLine(true);
        modelField.setThreshold(1);
        modelField.setOnClickListener(v -> {
            if (modelField.getAdapter() != null && modelField.getAdapter().getCount() > 0) modelField.showDropDown();
        });
        modelLayout.addView(modelField, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT));
        col.addView(modelLayout, fieldParams());

        formStatus = ui.text("", R.style.FgCaption);
        formStatus.setPadding(ui.px(4), ui.px(2), ui.px(4), ui.px(10));
        col.addView(formStatus);

        LinearLayout buttons = new LinearLayout(act);
        buttons.setOrientation(LinearLayout.HORIZONTAL);
        MaterialButton save = ui.button("Save and connect", true, v -> saveForm());
        ui.addButton(buttons, save);
        removeKey = ui.button("Remove key", false, v -> {
            settings.setKey(formProvider, "");
            fillForm(formProvider, true);
            setFormStatus("Key removed.", false);
            subtitle.setText(settings.summary());
        });
        ui.addButton(buttons, removeKey);
        col.addView(buttons);

        TextView privacy = ui.text("Your key is encrypted with the Android Keystore and stays on this phone. "
                + "Chats are sent only to the provider you choose, together with Hyperframe's settings and "
                + "device model so it can give advice. Nothing is sent until you message the assistant.",
                R.style.FgCaption);
        privacy.setPadding(ui.px(4), ui.px(16), ui.px(4), 0);
        col.addView(privacy);
    }

    private LinearLayout.LayoutParams fieldParams() {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.bottomMargin = ui.px(10);
        return lp;
    }

    /** Shows a provider's stored values; {@code loadKey=false} keeps the key being typed. */
    private void fillForm(AiProvider p, boolean loadKey) {
        fillingForm = true;
        formProvider = p;
        formRequest++;
        providerField.setText(p.name, false);
        if (loadKey) keyField.setText(settings.key(p));
        keyLayout.setHint(p.keyRequired ? "API key" : "API key (optional)");
        keyLayout.setPlaceholderText(p.keyHint);
        keyLayout.setHelperText(null);
        keyLayout.setError(null);
        baseLayout.setVisibility(p == AiProvider.CUSTOM ? View.VISIBLE : View.GONE);
        baseField.setText(settings.baseUrl(p));
        baseLayout.setError(null);
        modelField.setText(settings.model(p));
        modelField.setSimpleItems(new String[0]);
        modelLayout.setError(null);
        removeKey.setVisibility(settings.key(p).isEmpty() ? View.GONE : View.VISIBLE);
        setFormStatus(p == AiProvider.CUSTOM ? "For Ollama use http://localhost:11434/v1, for LM Studio "
                + "http://localhost:1234/v1." : "Requests go to " + AiProvider.hostOf(p.baseUrl) + ".", false);
        fillingForm = false;
    }

    private void setFormStatus(String text, boolean error) {
        formStatus.setText(text);
        formStatus.setTextColor(act.getColor(error ? R.color.fg_warn : R.color.fg_text_3));
    }

    private AiClient.Config formConfig() {
        AiProvider p = formProvider;
        String base = p == AiProvider.CUSTOM ? text(baseField) : p.baseUrl;
        return new AiClient.Config(p, text(keyField), text(modelField), base);
    }

    private static String text(TextView t) {
        return t.getText() == null ? "" : t.getText().toString().trim();
    }

    private boolean validateForm() {
        AiProvider p = formProvider;
        boolean ok = true;
        if (p.keyRequired && text(keyField).isEmpty()) {
            keyLayout.setError("Enter your " + p.name + " API key");
            ok = false;
        }
        if (p == AiProvider.CUSTOM) {
            String err = AiSettings.checkBaseUrl(text(baseField));
            baseLayout.setError(err);
            if (err != null) ok = false;
            if (text(modelField).isEmpty()) {
                modelLayout.setError("Enter a model name, or tap ↻ to load the list");
                ok = false;
            }
        }
        return ok;
    }

    private void saveForm() {
        if (!validateForm()) return;
        AiProvider p = formProvider;
        String model = text(modelField).isEmpty() ? p.defaultModel : text(modelField);
        boolean persisted = settings.setKey(p, text(keyField));
        settings.setModel(p, model);
        if (p == AiProvider.CUSTOM) settings.setBaseUrl(p, text(baseField));
        settings.setProvider(p);
        removeKey.setVisibility(text(keyField).isEmpty() ? View.GONE : View.VISIBLE);
        subtitle.setText(settings.summary());
        hideKeyboard();
        if (!persisted) setFormStatus("Saved for this session only (secure storage is unavailable).", true);
        loadModels(true);
    }

    /** Fetches the model list; after a save it also verifies the key and picks a usable model. */
    private void loadModels(boolean afterSave) {
        if (formProvider.keyRequired && text(keyField).isEmpty()) {
            keyLayout.setError("Enter your " + formProvider.name + " API key");
            return;
        }
        AiClient.Config cfg = formConfig();
        if (cfg.baseUrl.isEmpty()) {
            baseLayout.setError("Enter the server's base URL");
            return;
        }
        int request = ++formRequest;
        setFormStatus("Connecting to " + AiProvider.hostOf(cfg.baseUrl) + "…", false);
        IO.execute(() -> {
            List<String> models = null;
            String error = null;
            int status = 0;
            try {
                models = new AiClient().listModels(cfg);
            } catch (AiClient.AiException e) {
                error = e.getMessage();
                status = e.status;
            }
            List<String> m = models;
            String err = error;
            int code = status;
            act.runOnUiThread(() -> {
                if (request != formRequest || act.isDestroyed()) return;
                if (m == null) {
                    if (code == 401 || code == 403) {
                        keyLayout.setError("Key rejected");
                        setFormStatus(err, true);
                    } else {
                        setFormStatus((afterSave ? "Saved, but couldn't load the model list: " : "") + err, true);
                    }
                    return;
                }
                modelField.setSimpleItems(m.toArray(new String[0]));
                String current = text(modelField);
                String chosen = current;
                if (!m.isEmpty() && !m.contains(current)) chosen = formProvider.pickModel(new ArrayList<>(m));
                if (!chosen.equals(current)) {
                    modelField.setText(chosen, false);
                }
                if (afterSave) {
                    settings.setModel(formProvider, chosen);
                    subtitle.setText(settings.summary());
                    setFormStatus("Connected · using " + chosen + (m.size() > 1 ? " (" + m.size() + " models available)" : ""),
                            false);
                    sheet.postDelayed(() -> {
                        if (showingSettings && settings.configured()) showSettings(false, true);
                    }, 900);
                } else {
                    setFormStatus(m.size() + " models available. Pick one and save.", false);
                    if (m.size() > 0) modelField.showDropDown();
                }
            });
        });
    }

    private void showSettings(boolean show, boolean animate) {
        if (show) fillForm(settings.provider(), true);
        showingSettings = show;
        if (show) {
            if (animate) Glass.reveal(settingsView, 0);
            chatScroll.setVisibility(View.GONE);
            emptyState.setVisibility(View.GONE);
            settingsView.setVisibility(View.VISIBLE);
        } else {
            settingsView.setVisibility(View.GONE);
            boolean empty = session.items.isEmpty() && !session.busy();
            emptyState.setVisibility(empty ? View.VISIBLE : View.GONE);
            chatScroll.setVisibility(empty ? View.GONE : View.VISIBLE);
            if (animate) Glass.reveal(empty ? emptyState : chatScroll, 0);
        }
        composer.setVisibility(show ? View.GONE : View.VISIBLE);
        if (!show) hideKeyboard();
    }

    // --- open / close -----------------------------------------------------------------------------

    void open(boolean animate) {
        if (open) return;
        open = true;
        overlay.setVisibility(View.VISIBLE);
        overlay.bringToFront();
        sheet.setLayoutParams(sheetParams());
        if (!settings.configured()) showSettings(true, false);
        else if (showingSettings) showSettings(false, false);
        subtitle.setText(settings.summary());
        if (!animate || Glass.reduceMotion()) {
            scrim.setAlpha(1f);
            sheet.setAlpha(1f);
            sheet.setScaleX(1f);
            sheet.setScaleY(1f);
            sheet.setTranslationY(0f);
            return;
        }
        scrim.setAlpha(0f);
        scrim.animate().alpha(1f).setDuration(220).setInterpolator(Glass.STANDARD).start();
        sheet.setAlpha(0f);
        // grow out of the button that opened it (bottom-left orb in landscape, header in portrait)
        sheet.post(() -> {
            if (!open) return;
            float[] p = pivot();
            sheet.setPivotX(p[0]);
            sheet.setPivotY(p[1]);
            sheet.setScaleX(0.9f);
            sheet.setScaleY(0.9f);
            sheet.setTranslationY(ui.px(p[1] < sheet.getHeight() / 2f ? -20 : 20));
            sheet.animate().alpha(1f).scaleX(1f).scaleY(1f).translationY(0f).setDuration(420)
                    .setInterpolator(Glass.EMPHASIZED_DECELERATE).start();
        });
    }

    private View anchor;

    /** The button that opens the assistant: the sheet grows from and shrinks into it. */
    void setAnchor(View v) {
        anchor = v;
    }

    /** Anchor centre in the sheet's own coordinates (bottom-left corner without an anchor). */
    private float[] pivot() {
        float w = sheet.getWidth(), h = sheet.getHeight();
        if (anchor == null || !anchor.isShown()) return new float[] {0f, h};
        int[] a = new int[2], b = new int[2];
        anchor.getLocationInWindow(a);
        sheet.getLocationInWindow(b);
        // getLocationInWindow includes the current translation; undo it
        float x = a[0] + anchor.getWidth() / 2f - (b[0] - sheet.getTranslationX());
        float y = a[1] + anchor.getHeight() / 2f - (b[1] - sheet.getTranslationY());
        return new float[] {Math.max(0f, Math.min(w, x)), Math.max(0f, Math.min(h, y))};
    }

    void close() {
        if (!open) return;
        open = false;
        hideKeyboard();
        if (Glass.reduceMotion()) {
            overlay.setVisibility(View.GONE);
            return;
        }
        scrim.animate().alpha(0f).setDuration(200).setInterpolator(Glass.STANDARD).start();
        float[] p = pivot();
        sheet.setPivotX(p[0]);
        sheet.setPivotY(p[1]);
        sheet.animate().alpha(0f).scaleX(0.93f).scaleY(0.93f)
                .translationY(ui.px(p[1] < sheet.getHeight() / 2f ? -14 : 14)).setDuration(220)
                .setInterpolator(Glass.EMPHASIZED_ACCELERATE)
                .withEndAction(() -> {
                    if (!open) overlay.setVisibility(View.GONE);
                }).start();
    }

    private void hideKeyboard() {
        InputMethodManager imm = act.getSystemService(InputMethodManager.class);
        if (imm != null) imm.hideSoftInputFromWindow(overlay.getWindowToken(), 0);
    }

    /** Keeps the sheet above the system bars and the keyboard. */
    void setInsets(int left, int top, int right, int bottom) {
        overlay.setPadding(left, top, right, bottom);
    }
}
