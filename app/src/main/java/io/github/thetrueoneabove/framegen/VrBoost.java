// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.app.Activity;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;

import org.json.JSONException;
import org.json.JSONObject;

import java.util.Map;

/**
 * VR Boost (FrameGen VR): per-game render settings for immersive Quest games, applied the
 * way the headset expects - stop the game, clear every override, set this game's values,
 * start the game. Quest offers no way for another app to add frames to an immersive VR game,
 * so this is how FrameGen VR stops frame drops there: by making each frame cheaper to render
 * (resolution, foveation) and letting the chip run faster (CPU/GPU levels).
 */
final class VrBoost {
    /** Launcher category of immersive Quest apps. */
    static final String VR_CATEGORY = "com.oculus.intent.category.VR";

    interface Done {
        /** null = success, else a message for the user. */
        void done(String error);
    }

    private final SharedPreferences sp;

    VrBoost(Context ctx) {
        sp = ctx.getSharedPreferences("vrboost", Context.MODE_PRIVATE);
    }

    VrProfile profile(String pkg) {
        String s = sp.getString("p_" + pkg, null);
        if (s == null) return VrProfile.preset(1); // "Stop frame drops" until the user changes it
        try {
            return VrProfile.fromJson(new JSONObject(s));
        } catch (JSONException e) {
            return VrProfile.preset(1);
        }
    }

    void save(String pkg, VrProfile p) {
        try {
            p.sanitize();
            sp.edit().putString("p_" + pkg, p.toJson().toString()).apply();
        } catch (JSONException ignored) {
            // cannot happen with plain numbers
        }
    }

    /** Commands for: clear all overrides, then set the profile's values. */
    static String[][] applyPlan(VrProfile p) {
        Map<String, String> props = p.properties();
        int n = VrProfile.KEYS.length + props.size();
        String[] keys = new String[n];
        String[] values = new String[n];
        int i = 0;
        for (String k : VrProfile.KEYS) {
            keys[i] = k;
            values[i++] = "";
        }
        for (Map.Entry<String, String> e : props.entrySet()) {
            keys[i] = e.getKey();
            values[i++] = e.getValue();
        }
        return new String[][] {keys, values};
    }

    /** Stops the game, applies its profile through Shizuku and starts it again. */
    static void applyAndLaunch(Activity act, AppLibrary.App app, VrProfile profile, Done done) {
        String[][] plan = applyPlan(profile);
        ShizukuOneShot.run(act, s -> {
            String e = s.forceStop(app.pkg); // the game reads the values when it starts
            if (e != null) return e;
            return s.setTuningProps(plan[0], plan[1]);
        }, err -> {
            if (err != null) {
                done.done(err);
                return;
            }
            done.done(launch(act, app));
        });
    }

    /** Clears every override: all games run with their own settings again. */
    static void reset(Activity act, Done done) {
        String[] empty = new String[VrProfile.KEYS.length];
        java.util.Arrays.fill(empty, "");
        ShizukuOneShot.run(act, s -> s.setTuningProps(VrProfile.KEYS, empty), done::done);
    }

    /** Reads the values the headset currently has ("key=value" lines), or an error. */
    static void readLive(Activity act, ShizukuOneShot.Result result) {
        ShizukuOneShot.run(act, s -> s.getTuningProps(VrProfile.KEYS), result);
    }

    static String launch(Activity act, AppLibrary.App app) {
        Intent i = new Intent(Intent.ACTION_MAIN)
                .setComponent(new ComponentName(app.pkg, app.activity))
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_RESET_TASK_IF_NEEDED);
        try {
            act.startActivity(i);
            return null;
        } catch (RuntimeException e) {
            return "Couldn't start " + app.label + ": " + e.getMessage();
        }
    }
}
