// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import android.os.Handler;
import android.os.Looper;

import org.json.JSONArray;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

/**
 * The assistant conversation. Lives for the whole process so it survives rotation and theme
 * changes; requests run on one worker thread, tool calls hop to the main thread.
 */
final class AiSession {
    enum Kind { USER, ASSISTANT, ACTION, ERROR, NOTE }

    static final class Item {
        final Kind kind;
        final String text;
        /** For errors: the message to send again on retry. */
        final String retry;
        /** For errors: the key was rejected, offer the settings. */
        final boolean auth;

        Item(Kind kind, String text, String retry, boolean auth) {
            this.kind = kind;
            this.text = text;
            this.retry = retry;
            this.auth = auth;
        }
    }

    interface Listener {
        void onSessionChanged();
    }

    static final AiSession INSTANCE = new AiSession();

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ExecutorService worker = Executors.newSingleThreadExecutor(r -> {
        Thread t = new Thread(r, "assistant");
        t.setDaemon(true);
        return t;
    });
    final List<Item> items = new ArrayList<>();
    private AiClient.Conversation conversation = new AiClient.Conversation();
    private AiClient client;
    private boolean busy;
    private int generation;
    private Listener listener;
    private volatile AiTools tools;

    private AiSession() {}

    boolean busy() {
        return busy;
    }

    void attach(Listener l, AiTools t) {
        listener = l;
        tools = t;
    }

    void detach(Listener l) {
        if (listener == l) {
            listener = null;
            tools = null;
        }
    }

    private void changed() {
        if (listener != null) listener.onSessionChanged();
    }

    void send(AiClient.Config cfg, String text) {
        items.add(new Item(Kind.USER, text, null, false));
        run(cfg, text);
    }

    void retry(Item error, AiClient.Config cfg) {
        if (busy) return;
        items.remove(error);
        run(cfg, error.retry);
    }

    private void run(AiClient.Config cfg, String text) {
        busy = true;
        int gen = ++generation;
        AiClient c = new AiClient();
        AiClient.Conversation conv = conversation;
        client = c;
        changed();
        worker.execute(() -> {
            Item result;
            try {
                String reply = c.send(conv, cfg, AiTools.systemPrompt(), text, proxy(),
                        (summary, error) -> post(gen, new Item(Kind.ACTION, summary, null, error)));
                result = new Item(Kind.ASSISTANT, reply, null, false);
            } catch (AiClient.AiException e) {
                result = e.status == -1 ? new Item(Kind.NOTE, "Stopped", null, false)
                        : new Item(Kind.ERROR, e.getMessage(), text, e.status == 401 || e.status == 403);
            }
            Item r = result;
            main.post(() -> {
                if (gen != generation) return;
                items.add(r);
                busy = false;
                client = null;
                changed();
            });
        });
    }

    private void post(int gen, Item item) {
        main.post(() -> {
            if (gen != generation) return;
            items.add(item);
            changed();
        });
    }

    void cancel() {
        AiClient c = client;
        if (c != null) c.cancel();
    }

    void clear() {
        cancel();
        generation++;
        busy = false;
        client = null;
        items.clear();
        conversation = new AiClient.Conversation();
        changed();
    }

    /** Runs Hyperframe tools on the main thread, against whichever activity is showing. */
    private AiClient.Tools proxy() {
        return new AiClient.Tools() {
            @Override
            public JSONArray specs() {
                return AiTools.SPECS;
            }

            @Override
            public AiClient.ToolOutcome run(String name, JSONObject input) {
                AiTools t = tools;
                if (t == null) {
                    return new AiClient.ToolOutcome("\"Hyperframe is not in the foreground\"", null, true);
                }
                FutureTask<AiClient.ToolOutcome> task = new FutureTask<>(() -> t.run(name, input));
                main.post(task);
                try {
                    return task.get(15, TimeUnit.SECONDS);
                } catch (Exception e) {
                    return new AiClient.ToolOutcome(JSONObject.quote("tool failed: " + e), null, true);
                }
            }
        };
    }
}
