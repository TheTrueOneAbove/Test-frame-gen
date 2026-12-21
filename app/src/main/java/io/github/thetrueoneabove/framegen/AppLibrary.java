// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.Intent;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.content.pm.ResolveInfo;
import android.graphics.drawable.Drawable;
import android.os.Handler;
import android.os.Looper;
import android.util.LruCache;
import android.view.LayoutInflater;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import android.widget.TextView;

import androidx.annotation.NonNull;
import androidx.recyclerview.widget.DiffUtil;
import androidx.recyclerview.widget.RecyclerView;

import java.text.Collator;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.function.Consumer;

/** Launchable apps, their icons, and the grid adapter of the library page. */
final class AppLibrary {
    static final class App {
        final String pkg;
        final String activity;
        final String label;
        final boolean game;
        /** Immersive VR app (Meta Quest): tuned with VR Boost instead of frame generation. */
        final boolean vr;

        App(String pkg, String activity, String label, boolean game) {
            this(pkg, activity, label, game, false);
        }

        App(String pkg, String activity, String label, boolean game, boolean vr) {
            this.pkg = pkg;
            this.activity = activity;
            this.label = label;
            this.game = game;
            this.vr = vr;
        }
    }

    private static final ExecutorService IO = Executors.newFixedThreadPool(2);
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final LruCache<String, Drawable> ICONS = new LruCache<>(256);

    private AppLibrary() {}

    /** Loads launchable apps off the main thread. */
    static void load(Context context, Consumer<List<App>> done) {
        Context app = context.getApplicationContext();
        IO.execute(() -> {
            PackageManager pm = app.getPackageManager();
            List<App> apps = new ArrayList<>();
            java.util.Set<String> seen = new java.util.HashSet<>();
            if (BuildConfig.QUEST) {
                // immersive Quest apps launch through their own category, not LAUNCHER
                Intent vr = new Intent(Intent.ACTION_MAIN).addCategory(VrBoost.VR_CATEGORY);
                for (ResolveInfo ri : pm.queryIntentActivities(vr, PackageManager.ResolveInfoFlags.of(0))) {
                    if (ri.activityInfo == null || ri.activityInfo.packageName.equals(app.getPackageName())) continue;
                    if (!seen.add(ri.activityInfo.packageName)) continue;
                    apps.add(new App(ri.activityInfo.packageName, ri.activityInfo.name,
                            String.valueOf(ri.loadLabel(pm)), true, true));
                }
            }
            Intent main = new Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER);
            List<ResolveInfo> infos = pm.queryIntentActivities(main, PackageManager.ResolveInfoFlags.of(0));
            for (ResolveInfo ri : infos) {
                if (ri.activityInfo == null || ri.activityInfo.packageName.equals(app.getPackageName())) continue;
                if (!seen.add(ri.activityInfo.packageName)) continue;
                ApplicationInfo ai = ri.activityInfo.applicationInfo;
                boolean game = ai != null && (ai.category == ApplicationInfo.CATEGORY_GAME
                        || (ai.flags & ApplicationInfo.FLAG_IS_GAME) != 0);
                apps.add(new App(ri.activityInfo.packageName, ri.activityInfo.name,
                        String.valueOf(ri.loadLabel(pm)), game));
            }
            Collator collator = Collator.getInstance();
            apps.sort((a, b) -> collator.compare(a.label, b.label));
            MAIN.post(() -> done.accept(apps));
        });
    }

    /** Loads (or reuses) an app icon into an ImageView, guarding against recycled views. */
    static void icon(ImageView view, String pkg) {
        Drawable cached = ICONS.get(pkg);
        view.setTag(pkg);
        view.animate().cancel();
        view.setAlpha(1f);
        if (cached != null) {
            view.setImageDrawable(cached);
            return;
        }
        view.setImageDrawable(null);
        Context app = view.getContext().getApplicationContext();
        IO.execute(() -> {
            Drawable d;
            try {
                d = app.getPackageManager().getApplicationIcon(pkg);
            } catch (PackageManager.NameNotFoundException e) {
                return;
            }
            ICONS.put(pkg, d);
            Drawable icon = d;
            MAIN.post(() -> {
                if (!pkg.equals(view.getTag())) return;
                view.setImageDrawable(icon);
                if (!Glass.reduceMotion()) {
                    view.setAlpha(0f);
                    view.animate().alpha(1f).setDuration(220).start();
                }
            });
        });
    }

    /** Grid adapter with single selection and text / games filtering. */
    static final class Adapter extends RecyclerView.Adapter<Adapter.Holder> {
        interface Listener {
            void onSelected(App app);
        }

        private final List<App> all = new ArrayList<>();
        private final List<App> shown = new ArrayList<>();
        private final Listener listener;
        private String selected;
        private String query = "";
        private boolean gamesOnly;
        private static final Object SELECTION = new Object();

        Adapter(Listener listener) {
            this.listener = listener;
        }

        void setApps(List<App> apps) {
            all.clear();
            all.addAll(apps);
            refilter();
        }

        void setQuery(String q) {
            query = q == null ? "" : q.trim().toLowerCase(Locale.ROOT);
            refilter();
        }

        void setGamesOnly(boolean on) {
            gamesOnly = on;
            refilter();
        }

        boolean hasGames() {
            for (App a : all) if (BuildConfig.QUEST ? a.vr : a.game) return true;
            return false;
        }

        void setSelected(String pkg) {
            String old = selected;
            selected = pkg;
            if (gamesOnly) {
                refilter(); // a non-game selection stays visible in the games filter
            }
            notifySelection(old);
            notifySelection(pkg);
        }

        private void notifySelection(String pkg) {
            if (pkg == null) return;
            for (int i = 0; i < shown.size(); i++) {
                if (shown.get(i).pkg.equals(pkg)) notifyItemChanged(i, SELECTION);
            }
        }

        /** A search on the phone looks through every app, whatever the filter says. */
        boolean gamesOnly() {
            return gamesOnly && (BuildConfig.QUEST || query.isEmpty());
        }

        int shownCount() {
            return shown.size();
        }

        private void refilter() {
            List<App> next = new ArrayList<>();
            for (App a : all) {
                if (BuildConfig.QUEST) {
                    // Quest: the two tabs are VR games and flat apps (strictly separate)
                    if (gamesOnly != a.vr) continue;
                } else if (gamesOnly() && !a.game && !a.pkg.equals(selected)) continue;
                if (!query.isEmpty() && !a.label.toLowerCase(Locale.ROOT).contains(query)
                        && !a.pkg.toLowerCase(Locale.ROOT).contains(query)) continue;
                next.add(a);
            }
            List<App> prev = new ArrayList<>(shown);
            DiffUtil.DiffResult diff = DiffUtil.calculateDiff(new DiffUtil.Callback() {
                @Override
                public int getOldListSize() {
                    return prev.size();
                }

                @Override
                public int getNewListSize() {
                    return next.size();
                }

                @Override
                public boolean areItemsTheSame(int o, int n) {
                    return prev.get(o).pkg.equals(next.get(n).pkg)
                            && prev.get(o).activity.equals(next.get(n).activity);
                }

                @Override
                public boolean areContentsTheSame(int o, int n) {
                    return prev.get(o).label.equals(next.get(n).label);
                }
            }, false);
            shown.clear();
            shown.addAll(next);
            diff.dispatchUpdatesTo(this);
        }

        @NonNull
        @Override
        public Holder onCreateViewHolder(@NonNull ViewGroup parent, int viewType) {
            View v = LayoutInflater.from(parent.getContext()).inflate(R.layout.item_app, parent, false);
            v.setBackground(Glass.tile(parent.getContext()));
            android.graphics.drawable.GradientDrawable mask = new android.graphics.drawable.GradientDrawable();
            mask.setColor(0xFFFFFFFF);
            mask.setCornerRadius(22 * parent.getResources().getDisplayMetrics().density);
            v.setForeground(new android.graphics.drawable.RippleDrawable(
                    android.content.res.ColorStateList.valueOf(0x24FFFFFF), null, mask));
            Glass.pressable(v);
            return new Holder(v);
        }

        @Override
        public void onBindViewHolder(@NonNull Holder h, int position, @NonNull List<Object> payloads) {
            if (payloads.contains(SELECTION)) {
                boolean sel = shown.get(position).pkg.equals(selected);
                h.itemView.setSelected(sel);
                if (sel && !Glass.reduceMotion()) {
                    // the chosen game's icon springs up inside its lit tile
                    h.icon.animate().cancel();
                    h.icon.setScaleX(0.84f);
                    h.icon.setScaleY(0.84f);
                    h.icon.animate().scaleX(1f).scaleY(1f).setDuration(560)
                            .setInterpolator(Glass.SPRING).start();
                }
                return;
            }
            onBindViewHolder(h, position);
        }

        @Override
        public void onBindViewHolder(@NonNull Holder h, int position) {
            App a = shown.get(position);
            h.label.setText(a.label);
            icon(h.icon, a.pkg);
            h.itemView.setSelected(a.pkg.equals(selected));
            h.itemView.setOnClickListener(v -> {
                if (a.pkg.equals(selected)) return;
                setSelected(a.pkg);
                listener.onSelected(a);
            });
        }

        @Override
        public int getItemCount() {
            return shown.size();
        }

        static final class Holder extends RecyclerView.ViewHolder {
            final ImageView icon;
            final TextView label;

            Holder(View v) {
                super(v);
                icon = v.findViewById(R.id.app_icon);
                label = v.findViewById(R.id.app_label);
            }
        }
    }
}
