// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.SharedPreferences;

import java.util.Locale;

/** Chosen AI provider, model and endpoint per provider; API keys live in {@link SecretStore}. */
final class AiSettings {
    private final SharedPreferences sp;
    private final SecretStore secrets;

    AiSettings(Context ctx) {
        sp = ctx.getSharedPreferences("ai", Context.MODE_PRIVATE);
        secrets = new SecretStore(ctx);
    }

    AiProvider provider() {
        return AiProvider.byId(sp.getString("provider", AiProvider.ANTHROPIC.id));
    }

    void setProvider(AiProvider p) {
        sp.edit().putString("provider", p.id).apply();
    }

    String key(AiProvider p) {
        return secrets.get("key_" + p.id);
    }

    /** Returns false when the key could only be kept for this session (keystore unavailable). */
    boolean setKey(AiProvider p, String key) {
        return secrets.put("key_" + p.id, key == null ? "" : key.trim());
    }

    String model(AiProvider p) {
        return sp.getString("model_" + p.id, p.defaultModel);
    }

    void setModel(AiProvider p, String model) {
        sp.edit().putString("model_" + p.id, model == null ? "" : model.trim()).apply();
    }

    String baseUrl(AiProvider p) {
        return sp.getString("base_" + p.id, p.baseUrl);
    }

    void setBaseUrl(AiProvider p, String url) {
        sp.edit().putString("base_" + p.id, url == null ? "" : url.trim()).apply();
    }

    boolean configured() {
        AiProvider p = provider();
        return (!p.keyRequired || !key(p).isEmpty()) && !model(p).isEmpty() && !baseUrl(p).isEmpty();
    }

    AiClient.Config config() {
        AiProvider p = provider();
        return new AiClient.Config(p, key(p), model(p), baseUrl(p));
    }

    /**
     * Validates a base URL: https anywhere, plain http only to this device / the emulator host
     * (Android blocks other cleartext traffic). Returns an error message or null.
     */
    static String checkBaseUrl(String url) {
        String u = url == null ? "" : url.trim().toLowerCase(Locale.ROOT);
        if (u.isEmpty()) return "Enter the server's base URL";
        if (u.startsWith("https://")) return null;
        if (u.startsWith("http://localhost") || u.startsWith("http://127.0.0.1") || u.startsWith("http://10.0.2.2")) {
            return null;
        }
        if (u.startsWith("http://")) return "Use https:// (plain http works only for localhost)";
        return "The URL must start with https://";
    }

    /** Short label for the assistant header, e.g. "Claude · claude-opus-5-5". */
    String summary() {
        if (!configured()) return "Not connected";
        AiProvider p = provider();
        String name = p == AiProvider.ANTHROPIC ? "Claude" : p == AiProvider.CUSTOM ? AiProvider.hostOf(baseUrl(p))
                : p.name.replace(" (Grok)", "");
        return name + " · " + model(p);
    }
}
