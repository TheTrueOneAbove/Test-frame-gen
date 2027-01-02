// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.SocketTimeoutException;
import java.net.URL;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * Talks to the chosen AI service over HTTPS (Anthropic Messages API or OpenAI-compatible Chat
 * Completions) and runs the tool-use loop: the model may call FrameGen tools (read status, apply
 * presets, change settings...), the results are sent back, and this repeats until it answers.
 * Blocking - call from a worker thread.
 */
final class AiClient {
    static final String ANTHROPIC_VERSION = "2026-10-21";
    static final String FALLBACK_BETA = "server-side-fallback-2026-07-01";
    private static final int MAX_ROUNDS = 8;
    private static final int ANTHROPIC_MAX_TOKENS = 16000;

    /** Which service, key and model to use. */
    static final class Config {
        final AiProvider provider;
        final String key;
        final String model;
        final String baseUrl;

        Config(AiProvider provider, String key, String model, String baseUrl) {
            this.provider = provider;
            this.key = key == null ? "" : key.trim();
            this.model = model == null ? "" : model.trim();
            String b = baseUrl == null || baseUrl.trim().isEmpty() ? provider.baseUrl : baseUrl.trim();
            while (b.endsWith("/")) b = b.substring(0, b.length() - 1);
            this.baseUrl = b;
        }
    }

    /** What a tool call did. {@code summary} is shown in the chat (null for read-only tools). */
    static final class ToolOutcome {
        final String json;
        final String summary;
        final boolean error;

        ToolOutcome(String json, String summary, boolean error) {
            this.json = json;
            this.summary = summary;
            this.error = error;
        }
    }

    interface Tools {
        /** Neutral tool list: [{name, description, schema}]. */
        JSONArray specs();

        ToolOutcome run(String name, JSONObject input);
    }

    interface Progress {
        void onAction(String summary, boolean error);
    }

    static final class AiException extends Exception {
        final int status;

        AiException(String message, int status) {
            super(message);
            this.status = status;
        }
    }

    /** Conversation history in the native shape of one protocol. */
    static final class Conversation {
        AiProvider.Protocol protocol;
        final JSONArray messages = new JSONArray();
        boolean toolsUnsupported;
        boolean fallbackUnsupported;

        void reset(AiProvider.Protocol p) {
            protocol = p;
            while (messages.length() > 0) messages.remove(messages.length() - 1);
            toolsUnsupported = false;
            fallbackUnsupported = false;
        }

        void truncate(int length) {
            while (messages.length() > length) messages.remove(messages.length() - 1);
        }
    }

    private final AtomicBoolean cancelled = new AtomicBoolean();
    private volatile HttpURLConnection active;

    void cancel() {
        cancelled.set(true);
        HttpURLConnection c = active;
        if (c != null) {
            try {
                c.disconnect();
            } catch (RuntimeException ignored) {
            }
        }
    }

    boolean isCancelled() {
        return cancelled.get();
    }

    /** Sends one user message, runs any tool calls, and returns the model's answer. */
    String send(Conversation conv, Config cfg, String system, String userText, Tools tools, Progress progress)
            throws AiException {
        cancelled.set(false);
        if (conv.protocol != cfg.provider.protocol) conv.reset(cfg.provider.protocol);
        int snapshot = conv.messages.length();
        try {
            return cfg.provider.protocol == AiProvider.Protocol.ANTHROPIC
                    ? sendAnthropic(conv, cfg, system, userText, tools, progress)
                    : sendOpenAi(conv, cfg, system, userText, tools, progress);
        } catch (AiException e) {
            conv.truncate(snapshot);
            throw e;
        } catch (JSONException | RuntimeException e) {
            conv.truncate(snapshot);
            throw new AiException("Unexpected response from " + cfg.provider.name + ": " + e.getMessage(), 0);
        }
    }

    // --- Anthropic Messages API -------------------------------------------------------------

    static boolean fallbackEligible(String model) {
        switch (model) {
            case "claude-opus-5-5":
            case "claude-opus-5":
            case "claude-sonnet-5-5":
            case "claude-fable-5-1":
            case "claude-fable-5-2":
                return true;
            default:
                return false;
        }
    }

    private String sendAnthropic(Conversation conv, Config cfg, String system, String userText, Tools tools,
                                 Progress progress) throws AiException, JSONException {
        conv.messages.put(new JSONObject().put("role", "user").put("content", userText));
        JSONArray toolSpecs = new JSONArray();
        JSONArray specs = tools.specs();
        for (int i = 0; i < specs.length(); i++) {
            JSONObject s = specs.getJSONObject(i);
            toolSpecs.put(new JSONObject().put("name", s.getString("name"))
                    .put("description", s.getString("description"))
                    .put("input_schema", s.getJSONObject("schema")));
        }
        StringBuilder answer = new StringBuilder();
        for (int round = 0; round < MAX_ROUNDS; round++) {
            JSONObject resp = anthropicRequest(conv, cfg, system, toolSpecs);
            JSONArray content = resp.optJSONArray("content");
            if (content == null) content = new JSONArray();
            String stop = resp.optString("stop_reason", "");
            // a reply cut off mid-call never gets a tool_result, and the API rejects a history with such a call
            for (int i = content.length() - 1; i >= 0 && !"tool_use".equals(stop); i--) {
                if ("tool_use".equals(content.getJSONObject(i).optString("type"))) content.remove(i);
            }
            String text = anthropicText(content);
            if (content.length() == 0) {
                if (round > 0) return answer.length() > 0 ? finish(answer) : "Done.";
                if ("refusal".equals(stop)) {
                    throw new AiException("The model declined to answer this request.", 200);
                }
                throw new AiException("The model returned an empty reply. Try again or choose another model.", 200);
            }
            // echo the assistant turn back unchanged (thinking blocks included)
            conv.messages.put(new JSONObject().put("role", "assistant").put("content", content));
            appendParagraph(answer, text);
            if ("tool_use".equals(stop)) {
                JSONArray results = new JSONArray();
                for (int i = 0; i < content.length(); i++) {
                    JSONObject b = content.getJSONObject(i);
                    if (!"tool_use".equals(b.optString("type"))) continue;
                    JSONObject input = b.optJSONObject("input");
                    ToolOutcome out = runTool(tools, b.optString("name"), input == null ? new JSONObject() : input,
                            progress);
                    JSONObject r = new JSONObject().put("type", "tool_result")
                            .put("tool_use_id", b.getString("id")).put("content", out.json);
                    if (out.error) r.put("is_error", true);
                    results.put(r);
                }
                if (results.length() == 0) return finish(answer);
                conv.messages.put(new JSONObject().put("role", "user").put("content", results));
                continue;
            }
            if ("pause_turn".equals(stop)) continue;
            if ("refusal".equals(stop) && text.isEmpty()) {
                return "The model declined to answer this request.";
            }
            if ("max_tokens".equals(stop)) appendParagraph(answer, "(The reply was cut off because it got too long.)");
            return finish(answer);
        }
        appendParagraph(answer, "(Stopped after several tool steps.)");
        return finish(answer);
    }

    private JSONObject anthropicRequest(Conversation conv, Config cfg, String system, JSONArray toolSpecs)
            throws AiException, JSONException {
        boolean fallback = fallbackEligible(cfg.model) && !conv.fallbackUnsupported;
        JSONObject body = new JSONObject()
                .put("model", cfg.model)
                .put("max_tokens", ANTHROPIC_MAX_TOKENS)
                .put("system", system)
                .put("tools", toolSpecs)
                .put("messages", conv.messages);
        Map<String, String> h = new LinkedHashMap<>();
        h.put("x-api-key", cfg.key);
        h.put("anthropic-version", ANTHROPIC_VERSION);
        if (fallback) {
            // on a safety decline the API re-runs the turn on a suitable fallback model
            body.put("fallbacks", "default");
            h.put("anthropic-beta", FALLBACK_BETA);
        }
        try {
            return request("POST", cfg.baseUrl + "/messages", h, body);
        } catch (AiException e) {
            if (fallback && e.status == 400 && e.getMessage().toLowerCase(Locale.ROOT).contains("fallback")) {
                conv.fallbackUnsupported = true;
                return anthropicRequest(conv, cfg, system, toolSpecs);
            }
            throw e;
        }
    }

    private static String anthropicText(JSONArray content) {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < content.length(); i++) {
            JSONObject b = content.optJSONObject(i);
            if (b != null && "text".equals(b.optString("type"))) appendParagraph(sb, b.optString("text"));
        }
        return sb.toString().trim();
    }

    // --- OpenAI-compatible Chat Completions ------------------------------------------------------

    private String sendOpenAi(Conversation conv, Config cfg, String system, String userText, Tools tools,
                              Progress progress) throws AiException, JSONException {
        conv.messages.put(new JSONObject().put("role", "user").put("content", userText));
        JSONArray toolSpecs = new JSONArray();
        JSONArray specs = tools.specs();
        for (int i = 0; i < specs.length(); i++) {
            JSONObject s = specs.getJSONObject(i);
            toolSpecs.put(new JSONObject().put("type", "function").put("function", new JSONObject()
                    .put("name", s.getString("name"))
                    .put("description", s.getString("description"))
                    .put("parameters", s.getJSONObject("schema"))));
        }
        StringBuilder answer = new StringBuilder();
        for (int round = 0; round < MAX_ROUNDS; round++) {
            JSONObject resp = openAiRequest(conv, cfg, system, toolSpecs);
            JSONArray choices = resp.optJSONArray("choices");
            if (choices == null || choices.length() == 0) {
                throw new AiException("The model returned no answer. Try again or choose another model.", 200);
            }
            JSONObject choice = choices.getJSONObject(0);
            JSONObject msg = choice.optJSONObject("message");
            if (msg == null) msg = new JSONObject();
            String finish = choice.optString("finish_reason", "");
            String text = openAiText(msg);
            JSONArray calls = msg.optJSONArray("tool_calls");
            boolean hasCalls = calls != null && calls.length() > 0;
            if (!hasCalls && text.isEmpty()) {
                if (round > 0) {
                    conv.messages.put(new JSONObject().put("role", "assistant").put("content", "Done."));
                    return answer.length() > 0 ? finish(answer) : "Done.";
                }
                if ("content_filter".equals(finish)) {
                    throw new AiException("The provider's content filter blocked this reply.", 200);
                }
                throw new AiException("The model returned an empty reply. Try again or choose another model.", 200);
            }
            JSONObject assistant = new JSONObject().put("role", "assistant").put("content", text);
            if (hasCalls) {
                for (int i = 0; i < calls.length(); i++) {
                    JSONObject call = calls.getJSONObject(i);
                    if (call.isNull("id") || call.optString("id").isEmpty()) call.put("id", "call_" + round + "_" + i);
                    if (!call.has("type")) call.put("type", "function");
                }
                assistant.put("tool_calls", calls);
            }
            conv.messages.put(assistant);
            appendParagraph(answer, text);
            if (!hasCalls) {
                if ("length".equals(finish)) appendParagraph(answer, "(The reply was cut off because it got too long.)");
                return finish(answer);
            }
            for (int i = 0; i < calls.length(); i++) {
                JSONObject call = calls.getJSONObject(i);
                JSONObject fn = call.optJSONObject("function");
                String name = fn == null ? "" : fn.optString("name");
                JSONObject input;
                Object rawArgs = fn == null || fn.isNull("arguments") ? null : fn.opt("arguments");
                if (rawArgs instanceof JSONObject) {
                    input = (JSONObject) rawArgs;
                } else {
                    String args = rawArgs == null ? "" : rawArgs.toString().trim();
                    try {
                        input = args.isEmpty() ? new JSONObject() : new JSONObject(args);
                    } catch (JSONException e) {
                        input = null;
                    }
                }
                ToolOutcome out = input == null
                        ? new ToolOutcome("{\"error\":\"arguments were not valid JSON\"}", null, true)
                        : runTool(tools, name, input, progress);
                conv.messages.put(new JSONObject().put("role", "tool")
                        .put("tool_call_id", call.getString("id")).put("content", out.json));
            }
        }
        appendParagraph(answer, "(Stopped after several tool steps.)");
        return finish(answer);
    }

    private JSONObject openAiRequest(Conversation conv, Config cfg, String system, JSONArray toolSpecs)
            throws AiException, JSONException {
        JSONArray messages = new JSONArray();
        String sys = conv.toolsUnsupported
                ? system + "\n\nTools are not available with this model: explain which settings to change "
                        + "and where, instead of changing them yourself."
                : system;
        messages.put(new JSONObject().put("role", "system").put("content", sys));
        for (int i = 0; i < conv.messages.length(); i++) messages.put(conv.messages.get(i));
        JSONObject body = new JSONObject().put("model", cfg.model).put("messages", messages);
        boolean withTools = !conv.toolsUnsupported && toolSpecs.length() > 0;
        if (withTools) body.put("tools", toolSpecs);
        try {
            return request("POST", cfg.baseUrl + "/chat/completions", openAiHeaders(cfg), body);
        } catch (AiException e) {
            String m = e.getMessage().toLowerCase(Locale.ROOT);
            if (withTools && (e.status == 400 || e.status == 404 || e.status == 422)
                    && (m.contains("tool") || m.contains("function"))) {
                conv.toolsUnsupported = true;
                return openAiRequest(conv, cfg, system, toolSpecs);
            }
            throw e;
        }
    }

    private static Map<String, String> openAiHeaders(Config cfg) {
        Map<String, String> h = new LinkedHashMap<>();
        if (!cfg.key.isEmpty()) h.put("Authorization", "Bearer " + cfg.key);
        if (cfg.provider == AiProvider.OPENROUTER) h.put("X-Title", "FrameGen");
        return h;
    }

    private static String openAiText(JSONObject msg) {
        Object c = msg.opt("content");
        if (c instanceof String) return ((String) c).trim();
        if (c instanceof JSONArray) {
            StringBuilder sb = new StringBuilder();
            JSONArray parts = (JSONArray) c;
            for (int i = 0; i < parts.length(); i++) {
                JSONObject p = parts.optJSONObject(i);
                if (p != null && "text".equals(p.optString("type"))) appendParagraph(sb, p.optString("text"));
            }
            return sb.toString().trim();
        }
        return "";
    }

    // --- model lists --------------------------------------------------------------------------

    /** The provider's available chat models (best first for Anthropic, alphabetical otherwise). */
    List<String> listModels(Config cfg) throws AiException {
        cancelled.set(false);
        Map<String, String> h;
        String url;
        if (cfg.provider.protocol == AiProvider.Protocol.ANTHROPIC) {
            h = new LinkedHashMap<>();
            h.put("x-api-key", cfg.key);
            h.put("anthropic-version", ANTHROPIC_VERSION);
            url = cfg.baseUrl + "/models?limit=1000";
        } else {
            h = openAiHeaders(cfg);
            url = cfg.baseUrl + "/models";
        }
        JSONObject resp = request("GET", url, h, null);
        JSONArray data = resp.optJSONArray("data");
        if (data == null) data = resp.optJSONArray("models");
        List<String> ids = new ArrayList<>();
        if (data != null) {
            for (int i = 0; i < data.length(); i++) {
                JSONObject m = data.optJSONObject(i);
                String id = m == null ? data.optString(i, "") : m.optString("id", m.optString("name", ""));
                if (id.startsWith("models/")) id = id.substring("models/".length());
                if (!id.isEmpty() && !ids.contains(id)) ids.add(id);
            }
        }
        if (cfg.provider.protocol != AiProvider.Protocol.ANTHROPIC) Collections.sort(ids);
        return AiProvider.chatModels(ids);
    }

    // --- HTTP ---------------------------------------------------------------------------------

    private JSONObject request(String method, String url, Map<String, String> headers, JSONObject body)
            throws AiException {
        byte[] payload = body == null ? null : body.toString().getBytes(StandardCharsets.UTF_8);
        for (int attempt = 0; ; attempt++) {
            if (cancelled.get()) throw new AiException("Cancelled", -1);
            HttpURLConnection c = null;
            try {
                c = (HttpURLConnection) new URL(url).openConnection();
                active = c;
                c.setConnectTimeout(20_000);
                c.setReadTimeout(180_000);
                c.setRequestMethod(method);
                c.setRequestProperty("accept", "application/json");
                try {
                    for (Map.Entry<String, String> e : headers.entrySet()) c.setRequestProperty(e.getKey(), e.getValue());
                } catch (IllegalArgumentException e) { // its message contains the key
                    throw new AiException("The API key contains characters that are not allowed.", 0);
                }
                if (payload != null) {
                    c.setDoOutput(true);
                    c.setRequestProperty("content-type", "application/json");
                    try (OutputStream o = c.getOutputStream()) {
                        o.write(payload);
                    }
                }
                int code = c.getResponseCode();
                String text = read(code >= 400 ? c.getErrorStream() : c.getInputStream());
                if (code >= 200 && code < 300) {
                    try {
                        return new JSONObject(text);
                    } catch (JSONException e) {
                        throw new AiException("The server sent something that is not JSON. "
                                + "Check the base URL.", code);
                    }
                }
                String detail = errorDetail(text);
                if (retryable(code) && attempt < 2) {
                    sleep(retryDelay(c, attempt));
                    continue;
                }
                throw new AiException(friendly(code, detail), code);
            } catch (IOException e) {
                if (cancelled.get()) throw new AiException("Cancelled", -1);
                if (attempt < 1 && !(e instanceof SocketTimeoutException)) {
                    sleep(1000);
                    continue;
                }
                String what = e instanceof SocketTimeoutException ? "The request timed out."
                        : e instanceof java.net.UnknownHostException ? "No internet connection (couldn't reach "
                                + AiProvider.hostOf(url) + ")."
                        : "Network error: " + e.getMessage();
                throw new AiException(what, 0);
            } finally {
                if (c != null) c.disconnect();
                active = null;
            }
        }
    }

    private void sleep(long ms) throws AiException {
        long end = System.currentTimeMillis() + ms;
        while (System.currentTimeMillis() < end) {
            if (cancelled.get()) throw new AiException("Cancelled", -1);
            try {
                Thread.sleep(Math.min(100, Math.max(1, end - System.currentTimeMillis())));
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                throw new AiException("Cancelled", -1);
            }
        }
    }

    private static boolean retryable(int code) {
        return code == 408 || code == 429 || code == 500 || code == 502 || code == 503 || code == 504
                || code == 529;
    }

    private static long retryDelay(HttpURLConnection c, int attempt) {
        String ra = c.getHeaderField("retry-after");
        if (ra != null) {
            try {
                return Math.min(10_000, Math.max(500, (long) (Double.parseDouble(ra.trim()) * 1000)));
            } catch (NumberFormatException ignored) {
            }
        }
        return attempt == 0 ? 1500 : 4000;
    }

    private static String read(InputStream in) throws IOException {
        if (in == null) return "";
        try (InputStream s = in) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buf = new byte[8192];
            int n;
            while ((n = s.read(buf)) > 0) {
                out.write(buf, 0, n);
                if (out.size() > (8 << 20)) throw new IOException("response too large");
            }
            return out.toString("UTF-8");
        }
    }

    /** Pulls the human-readable message out of an error body (all common shapes). */
    static String errorDetail(String text) {
        String t = text == null ? "" : text.trim();
        try {
            Object root = t.startsWith("[") ? new JSONArray(t).opt(0) : new JSONObject(t);
            if (root instanceof JSONObject) {
                JSONObject o = (JSONObject) root;
                Object err = o.opt("error");
                if (err instanceof JSONObject) {
                    String m = ((JSONObject) err).optString("message", "");
                    if (!m.isEmpty()) return clip(m);
                } else if (err instanceof String && !((String) err).isEmpty()) {
                    return clip((String) err);
                }
                String m = o.optString("message", o.optString("detail", ""));
                if (!m.isEmpty()) return clip(m);
            }
        } catch (JSONException ignored) {
        }
        return clip(t);
    }

    private static String clip(String s) {
        s = s.replaceAll("\\s+", " ").trim();
        return s.length() > 300 ? s.substring(0, 300) + "…" : s;
    }

    static String friendly(int code, String detail) {
        String d = detail.isEmpty() ? "" : " " + detail;
        switch (code) {
            case 401:
            case 403:
                return "The API key was rejected (" + code + ")." + d;
            case 404:
                return "Not found (404) - check the model name or base URL." + d;
            case 429:
                return "Rate limit or quota reached (429)." + d;
            case 400:
            case 422:
                return "The request was rejected (" + code + ")." + d;
            default:
                if (code >= 500) return "The service is busy or unavailable (" + code + "). Try again in a moment.";
                return "HTTP " + code + "." + d;
        }
    }

    // --- helpers ------------------------------------------------------------------------------

    private static ToolOutcome runTool(Tools tools, String name, JSONObject input, Progress progress) {
        ToolOutcome out;
        try {
            out = tools.run(name, input);
        } catch (RuntimeException e) {
            out = new ToolOutcome(JSONObject.quote("tool failed: " + e.getMessage()), null, true);
        }
        if (out.summary != null && progress != null) progress.onAction(out.summary, out.error);
        return out;
    }

    private static void appendParagraph(StringBuilder sb, String text) {
        if (text == null || text.trim().isEmpty()) return;
        if (sb.length() > 0) sb.append("\n\n");
        sb.append(text.trim());
    }

    private static String finish(StringBuilder sb) {
        return sb.toString().trim();
    }
}
