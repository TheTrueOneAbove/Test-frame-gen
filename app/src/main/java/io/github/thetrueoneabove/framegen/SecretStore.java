// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.content.Context;
import android.content.SharedPreferences;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;

import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.HashMap;
import java.util.Map;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

/**
 * API keys, encrypted with an AES-256-GCM key that lives in the Android Keystore (it never leaves
 * the secure hardware and is lost if the app is uninstalled). If the keystore is unusable the
 * key is kept in memory for this session only, never written in plain text.
 */
final class SecretStore {
    private static final String ALIAS = "framegen_ai_secrets";
    private static final Map<String, String> MEMORY = new HashMap<>();
    private final SharedPreferences sp;

    SecretStore(Context ctx) {
        sp = ctx.getSharedPreferences("ai_secrets", Context.MODE_PRIVATE);
    }

    private static SecretKey key() throws Exception {
        KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
        ks.load(null);
        KeyStore.Entry e = ks.getEntry(ALIAS, null);
        if (e instanceof KeyStore.SecretKeyEntry) return ((KeyStore.SecretKeyEntry) e).getSecretKey();
        KeyGenerator kg = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        kg.init(new KeyGenParameterSpec.Builder(ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .build());
        return kg.generateKey();
    }

    /** Stores (or with an empty value, removes) a secret. Returns false if kept in memory only. */
    boolean put(String name, String value) {
        if (value == null || value.isEmpty()) {
            MEMORY.remove(name);
            sp.edit().remove(name).apply();
            return true;
        }
        try {
            Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
            c.init(Cipher.ENCRYPT_MODE, key());
            byte[] ct = c.doFinal(value.getBytes(StandardCharsets.UTF_8));
            String blob = Base64.encodeToString(c.getIV(), Base64.NO_WRAP) + ":"
                    + Base64.encodeToString(ct, Base64.NO_WRAP);
            sp.edit().putString(name, blob).apply();
            MEMORY.remove(name);
            return true;
        } catch (Exception | LinkageError e) {
            MEMORY.put(name, value);
            sp.edit().remove(name).apply();
            return false;
        }
    }

    String get(String name) {
        String mem = MEMORY.get(name);
        if (mem != null) return mem;
        String blob = sp.getString(name, null);
        if (blob == null) return "";
        try {
            int sep = blob.indexOf(':');
            byte[] iv = Base64.decode(blob.substring(0, sep), Base64.NO_WRAP);
            byte[] ct = Base64.decode(blob.substring(sep + 1), Base64.NO_WRAP);
            Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
            c.init(Cipher.DECRYPT_MODE, key(), new GCMParameterSpec(128, iv));
            return new String(c.doFinal(ct), StandardCharsets.UTF_8);
        } catch (Exception | LinkageError e) {
            return "";
        }
    }
}
