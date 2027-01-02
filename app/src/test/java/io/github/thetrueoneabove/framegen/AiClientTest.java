// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetAddress;
import java.net.ServerSocket;
import java.net.Socket;
import java.util.HashMap;
import java.util.Locale;
import java.nio.charset.StandardCharsets;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Deque;
import java.util.List;
import java.util.Map;

/** Wire-level tests of both AI protocols against a local mock server. */
@RunWith(RobolectricTestRunner.class)
public class AiClientTest {
    private ServerSocket server;
    private Thread serverThread;
    private String base;
    private final Deque<Object[]> replies = new ArrayDeque<>(); // {status, body}
    private final List<JSONObject> bodies = new ArrayList<>();
    private final List<Map<String, List<String>>> headers = new ArrayList<>();
    private final List<String> paths = new ArrayList<>();

    @Before
    public void startServer() throws IOException {
        server = new ServerSocket(0, 50, InetAddress.getByName("127.0.0.1"));
        base = "http://127.0.0.1:" + server.getLocalPort() + "/v1";
        serverThread = new Thread(() -> {
            while (!server.isClosed()) {
                try (Socket s = server.accept()) {
                    handle(s);
                } catch (IOException | JSONException e) {
                    // closed
                }
            }
        }, "mock-http");
        serverThread.setDaemon(true);
        serverThread.start();
    }

    @After
    public void stopServer() throws IOException {
        server.close();
    }

    private static String readLine(InputStream in) throws IOException {
        StringBuilder sb = new StringBuilder();
        int c;
        while ((c = in.read()) >= 0) {
            if (c == '\n') break;
            if (c != '\r') sb.append((char) c);
        }
        return sb.toString();
    }

    /** Minimal HTTP/1.1: one request per connection. */
    private void handle(Socket socket) throws IOException, JSONException {
        InputStream in = socket.getInputStream();
        String requestLine = readLine(in);
        if (requestLine.isEmpty()) return;
        String path = requestLine.split(" ")[1];
        Map<String, List<String>> h = new HashMap<>();
        int length = 0;
        String line;
        while (!(line = readLine(in)).isEmpty()) {
            int colon = line.indexOf(':');
            String name = line.substring(0, colon).trim();
            String value = line.substring(colon + 1).trim();
            h.computeIfAbsent(name, k -> new ArrayList<>()).add(value);
            if (name.toLowerCase(Locale.ROOT).equals("content-length")) length = Integer.parseInt(value);
        }
        byte[] body = new byte[length];
        int off = 0;
        while (off < length) {
            int n = in.read(body, off, length - off);
            if (n < 0) break;
            off += n;
        }
        String s = new String(body, StandardCharsets.UTF_8);
        Object[] r;
        synchronized (this) {
            bodies.add(s.isEmpty() ? new JSONObject() : new JSONObject(s));
            headers.add(h);
            paths.add(path);
            r = replies.isEmpty() ? new Object[] {500, "{\"error\":{\"message\":\"no reply queued\"}}"} : replies.poll();
        }
        byte[] out = ((String) r[1]).getBytes(StandardCharsets.UTF_8);
        OutputStream o = socket.getOutputStream();
        o.write(("HTTP/1.1 " + r[0] + " X\r\nContent-Type: application/json\r\nContent-Length: " + out.length
                + "\r\nConnection: close\r\n\r\n").getBytes(StandardCharsets.US_ASCII));
        o.write(out);
        o.flush();
    }

    private void reply(int status, String body) {
        replies.add(new Object[] {status, body});
    }

    private static String header(Map<String, List<String>> h, String name) {
        for (Map.Entry<String, List<String>> e : h.entrySet()) {
            if (e.getKey() != null && e.getKey().equalsIgnoreCase(name)) return e.getValue().get(0);
        }
        return null;
    }

    /** Records tool calls and answers with canned results. */
    private static final class FakeTools implements AiClient.Tools {
        final List<String> calls = new ArrayList<>();

        @Override
        public JSONArray specs() {
            return AiTools.SPECS;
        }

        @Override
        public AiClient.ToolOutcome run(String name, JSONObject input) {
            calls.add(name + " " + input);
            return new AiClient.ToolOutcome("{\"ok\":true,\"fps\":42}", "ran " + name, false);
        }
    }

    // --- Anthropic ----------------------------------------------------------------------------

    @Test
    public void anthropicToolLoopEchoesContentAndSendsToolResults() throws Exception {
        reply(200, "{\"id\":\"m1\",\"type\":\"message\",\"role\":\"assistant\",\"stop_reason\":\"tool_use\","
                + "\"content\":[{\"type\":\"thinking\",\"thinking\":\"\",\"signature\":\"sig1\"},"
                + "{\"type\":\"text\",\"text\":\"Checking your setup.\"},"
                + "{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"get_status\",\"input\":{}}]}");
        reply(200, "{\"id\":\"m2\",\"type\":\"message\",\"role\":\"assistant\",\"stop_reason\":\"end_turn\","
                + "\"content\":[{\"type\":\"text\",\"text\":\"You are at **42 fps**.\"}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "sk-ant-x", "claude-opus-5-5", base);
        AiClient.Conversation conv = new AiClient.Conversation();
        FakeTools tools = new FakeTools();
        List<String> actions = new ArrayList<>();
        String answer = new AiClient().send(conv, cfg, "SYS", "why low fps?", tools, (s, e) -> actions.add(s));

        assertEquals("Checking your setup.\n\nYou are at **42 fps**.", answer);
        assertEquals(Arrays.asList("get_status {}"), tools.calls);
        assertEquals(Arrays.asList("ran get_status"), actions);
        assertEquals(2, bodies.size());
        assertEquals("/v1/messages", paths.get(0));

        Map<String, List<String>> h = headers.get(0);
        assertEquals("sk-ant-x", header(h, "x-api-key"));
        assertEquals("2026-10-21", header(h, "anthropic-version"));
        assertEquals("server-side-fallback-2026-07-01", header(h, "anthropic-beta"));
        assertNull(header(h, "authorization"));

        JSONObject first = bodies.get(0);
        assertEquals("claude-opus-5-5", first.getString("model"));
        assertEquals("default", first.getString("fallbacks"));
        assertEquals("SYS", first.getString("system"));
        assertTrue(first.getInt("max_tokens") > 0);
        assertFalse(first.has("thinking"));
        JSONObject tool0 = first.getJSONArray("tools").getJSONObject(0);
        assertEquals("get_status", tool0.getString("name"));
        assertEquals("object", tool0.getJSONObject("input_schema").getString("type"));

        JSONArray msgs = bodies.get(1).getJSONArray("messages");
        assertEquals(3, msgs.length());
        JSONObject assistant = msgs.getJSONObject(1);
        assertEquals("assistant", assistant.getString("role"));
        // the thinking block (with its signature) is echoed back unchanged
        assertEquals("sig1", assistant.getJSONArray("content").getJSONObject(0).getString("signature"));
        JSONObject result = msgs.getJSONObject(2).getJSONArray("content").getJSONObject(0);
        assertEquals("tool_result", result.getString("type"));
        assertEquals("toolu_1", result.getString("tool_use_id"));
        assertEquals("{\"ok\":true,\"fps\":42}", result.getString("content"));
        assertEquals(4, conv.messages.length());
    }

    @Test
    public void cutOffToolCallIsNotKeptInTheHistory() throws Exception {
        reply(200, "{\"stop_reason\":\"max_tokens\",\"content\":[{\"type\":\"text\",\"text\":\"partial\"},"
                + "{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"get_status\",\"input\":{}}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "k", "claude-haiku-4-5", base);
        AiClient.Conversation conv = new AiClient.Conversation();
        new AiClient().send(conv, cfg, "S", "hello", new FakeTools(), null);
        assertFalse(conv.messages.toString(), conv.messages.toString().contains("tool_use"));
    }

    @Test
    public void anthropicRetriesWithoutFallbacksWhenRejected() throws Exception {
        reply(400, "{\"type\":\"error\",\"error\":{\"type\":\"invalid_request_error\",\"message\":\"fallbacks: not supported\"}}");
        reply(200, "{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"hi\"}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "k", "claude-opus-5-5", base);
        AiClient.Conversation conv = new AiClient.Conversation();
        assertEquals("hi", new AiClient().send(conv, cfg, "S", "hello", new FakeTools(), null));
        assertTrue(bodies.get(0).has("fallbacks"));
        assertFalse(bodies.get(1).has("fallbacks"));
        assertNull(header(headers.get(1), "anthropic-beta"));
        assertTrue(conv.fallbackUnsupported);
    }

    @Test
    public void olderClaudeModelsDoNotSendFallbacks() throws Exception {
        reply(200, "{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"ok\"}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "k", "claude-haiku-4-5", base);
        new AiClient().send(new AiClient.Conversation(), cfg, "S", "hello", new FakeTools(), null);
        assertFalse(bodies.get(0).has("fallbacks"));
    }

    @Test
    public void authErrorRollsBackTheTurn() throws Exception {
        reply(401, "{\"type\":\"error\",\"error\":{\"type\":\"authentication_error\",\"message\":\"invalid x-api-key\"}}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "bad", "claude-opus-5-5", base);
        AiClient.Conversation conv = new AiClient.Conversation();
        try {
            new AiClient().send(conv, cfg, "S", "hello", new FakeTools(), null);
            fail("expected an error");
        } catch (AiClient.AiException e) {
            assertEquals(401, e.status);
            assertTrue(e.getMessage(), e.getMessage().contains("rejected") && e.getMessage().contains("invalid x-api-key"));
        }
        assertEquals(0, conv.messages.length());
    }

    @Test
    public void serverErrorsAreRetried() throws Exception {
        reply(529, "{\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"Overloaded\"}}");
        reply(200, "{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"back\"}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "k", "claude-opus-5-5", base);
        assertEquals("back", new AiClient().send(new AiClient.Conversation(), cfg, "S", "x", new FakeTools(), null));
        assertEquals(2, bodies.size());
    }

    @Test
    public void refusalIsReported() throws Exception {
        reply(200, "{\"stop_reason\":\"refusal\",\"content\":[]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.ANTHROPIC, "k", "claude-opus-5-5", base);
        AiClient.Conversation conv = new AiClient.Conversation();
        try {
            new AiClient().send(conv, cfg, "S", "x", new FakeTools(), null);
            fail();
        } catch (AiClient.AiException e) {
            assertTrue(e.getMessage().contains("declined"));
        }
        assertEquals(0, conv.messages.length());
    }

    // --- OpenAI-compatible --------------------------------------------------------------------

    @Test
    public void openAiToolLoop() throws Exception {
        reply(200, "{\"choices\":[{\"finish_reason\":\"tool_calls\",\"message\":{\"role\":\"assistant\",\"content\":null,"
                + "\"tool_calls\":[{\"id\":\"call_9\",\"type\":\"function\",\"function\":{\"name\":\"apply_preset\","
                + "\"arguments\":\"{\\\"preset\\\":\\\"balanced\\\"}\"}}]}}]}");
        reply(200, "{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"role\":\"assistant\",\"content\":\"Done, balanced is on.\"}}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.OPENAI, "sk-proj-abc", "gpt-5-mini", base);
        FakeTools tools = new FakeTools();
        AiClient.Conversation conv = new AiClient.Conversation();
        String answer = new AiClient().send(conv, cfg, "SYS", "use balanced", tools, null);
        assertEquals("Done, balanced is on.", answer);
        assertEquals(Arrays.asList("apply_preset {\"preset\":\"balanced\"}"), tools.calls);
        assertEquals("/v1/chat/completions", paths.get(0));
        assertEquals("Bearer sk-proj-abc", header(headers.get(0), "authorization"));

        JSONObject first = bodies.get(0);
        assertEquals("system", first.getJSONArray("messages").getJSONObject(0).getString("role"));
        JSONObject fn = first.getJSONArray("tools").getJSONObject(0);
        assertEquals("function", fn.getString("type"));
        assertEquals("object", fn.getJSONObject("function").getJSONObject("parameters").getString("type"));
        assertFalse(first.has("max_tokens"));

        JSONArray msgs = bodies.get(1).getJSONArray("messages");
        assertEquals(4, msgs.length()); // system, user, assistant(tool_calls), tool
        assertEquals("call_9", msgs.getJSONObject(2).getJSONArray("tool_calls").getJSONObject(0).getString("id"));
        assertEquals("tool", msgs.getJSONObject(3).getString("role"));
        assertEquals("call_9", msgs.getJSONObject(3).getString("tool_call_id"));
        assertEquals(4, conv.messages.length()); // user, assistant, tool, assistant
    }

    @Test
    public void openAiFallsBackWhenToolsAreUnsupported() throws Exception {
        reply(400, "{\"error\":{\"message\":\"this model does not support tools\"}}");
        reply(200, "{\"choices\":[{\"finish_reason\":\"stop\",\"message\":{\"role\":\"assistant\",\"content\":\"Lower the resolution.\"}}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.CUSTOM, "", "llama3", base);
        AiClient.Conversation conv = new AiClient.Conversation();
        assertEquals("Lower the resolution.", new AiClient().send(conv, cfg, "S", "help", new FakeTools(), null));
        assertTrue(bodies.get(0).has("tools"));
        assertFalse(bodies.get(1).has("tools"));
        assertNull(header(headers.get(1), "authorization"));
        assertTrue(conv.toolsUnsupported);
    }

    @Test
    public void geminiStyleErrorArraysAreParsed() {
        assertEquals("API key not valid.", AiClient.errorDetail(
                "[{\"error\":{\"code\":400,\"message\":\"API key not valid.\",\"status\":\"INVALID_ARGUMENT\"}}]"));
        assertEquals("plain text", AiClient.errorDetail("plain   text"));
    }

    @Test
    public void switchingProtocolResetsHistory() throws Exception {
        reply(200, "{\"stop_reason\":\"end_turn\",\"content\":[{\"type\":\"text\",\"text\":\"a\"}]}");
        reply(200, "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\"b\"}}]}");
        AiClient.Conversation conv = new AiClient.Conversation();
        new AiClient().send(conv, new AiClient.Config(AiProvider.ANTHROPIC, "k", "claude-opus-5-5", base),
                "S", "one", new FakeTools(), null);
        new AiClient().send(conv, new AiClient.Config(AiProvider.OPENAI, "k", "gpt-5-mini", base),
                "S", "two", new FakeTools(), null);
        JSONArray msgs = bodies.get(1).getJSONArray("messages");
        assertEquals(2, msgs.length()); // system + "two" only
    }

    // --- models -------------------------------------------------------------------------------

    @Test
    public void listsModels() throws Exception {
        reply(200, "{\"data\":[{\"id\":\"models/gemini-2.5-flash\"},{\"id\":\"models/text-embedding-004\"},"
                + "{\"id\":\"models/gemini-2.5-pro\"}]}");
        AiClient.Config cfg = new AiClient.Config(AiProvider.GEMINI, "AIzaX", "", base);
        List<String> models = new AiClient().listModels(cfg);
        assertEquals(Arrays.asList("gemini-2.5-flash", "gemini-2.5-pro"), models);
        assertEquals("/v1/models", paths.get(0));
        assertEquals("gemini-2.5-flash", AiProvider.GEMINI.pickModel(models));

        reply(200, "{\"data\":[{\"id\":\"claude-opus-5-5\",\"type\":\"model\"},{\"id\":\"claude-haiku-5-5\"}]}");
        List<String> claude = new AiClient().listModels(
                new AiClient.Config(AiProvider.ANTHROPIC, "sk-ant-x", "", base));
        assertEquals(Arrays.asList("claude-opus-5-5", "claude-haiku-5-5"), claude);
        assertEquals("2026-10-21", header(headers.get(1), "anthropic-version"));
        assertTrue(paths.get(1).startsWith("/v1/models"));
    }

    @Test
    public void badKeyIsReportedWithoutShowingIt() throws Exception {
        try {
            new AiClient().listModels(new AiClient.Config(AiProvider.ANTHROPIC, "sk-secret\nx", "", base));
            fail("expected an error");
        } catch (AiClient.AiException e) {
            assertFalse(e.getMessage(), e.getMessage().contains("sk-secret"));
        }
    }

    // --- providers ----------------------------------------------------------------------------

    @Test
    public void detectsProvidersFromKeys() {
        assertEquals(AiProvider.ANTHROPIC, AiProvider.detect("sk-ant-api03-abc"));
        assertEquals(AiProvider.OPENROUTER, AiProvider.detect("sk-or-v1-abc"));
        assertEquals(AiProvider.GROQ, AiProvider.detect("gsk_abc"));
        assertEquals(AiProvider.GEMINI, AiProvider.detect("AIzaSyABC"));
        assertEquals(AiProvider.XAI, AiProvider.detect("xai-abc"));
        assertEquals(AiProvider.OPENAI, AiProvider.detect("sk-proj-abcdef"));
        assertEquals(AiProvider.DEEPSEEK, AiProvider.detect("sk-0123456789abcdef0123456789abcdef"));
        assertEquals(AiProvider.OPENAI, AiProvider.detect("sk-ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuv"));
        assertNull(AiProvider.detect("abcdef"));
    }

    @Test
    public void baseUrlRules() {
        assertNull(AiSettings.checkBaseUrl("https://api.example.com/v1"));
        assertNull(AiSettings.checkBaseUrl("http://localhost:11434/v1"));
        assertNull(AiSettings.checkBaseUrl("http://127.0.0.1:1234/v1"));
        assertTrue(AiSettings.checkBaseUrl("http://192.168.1.5:11434/v1") != null);
        assertTrue(AiSettings.checkBaseUrl("ftp://x") != null);
    }

    // --- tools --------------------------------------------------------------------------------

    static final class FakeHost implements AiTools.Host {
        final Prefs prefs = new Prefs(RuntimeEnvironment.getApplication());
        int changes;
        String page;

        @Override public Prefs prefs() { return prefs; }
        @Override public List<AppLibrary.App> apps() {
            return Arrays.asList(new AppLibrary.App("com.game.one", "com.game.one.Main", "Game One", true),
                    new AppLibrary.App("com.notes", "com.notes.Main", "Notes", false));
        }
        @Override public void selectApp(AppLibrary.App app) { prefs.setTarget(app.pkg, app.activity, app.label); }
        @Override public void openPage(String p) { page = p; }
        @Override public void settingsChanged() { changes++; }
        @Override public JSONObject setupStatus() throws JSONException { return new JSONObject().put("shizuku_running", false); }
        @Override public boolean lsfgImported() { return false; }
        @Override public float displayRefreshRate() { return 120f; }
        @Override public VrBoost vrBoost() { return new VrBoost(RuntimeEnvironment.getApplication()); }
    }

    @Test
    public void toolsValidateAndApplySettings() throws Exception {
        FakeHost host = new FakeHost();
        AiTools tools = new AiTools(host);
        AiClient.ToolOutcome r = tools.run("update_settings", new JSONObject()
                .put("multiplier", 3).put("render_scale_percent", 70).put("lsfg_performance_mode", true)
                .put("generator", "warp").put("render_scale_percent_typo", 1));
        JSONObject res = new JSONObject(r.json);
        assertFalse(res.getBoolean("ok"));
        assertEquals(3, res.getJSONArray("changed").length());
        assertEquals(2, res.getJSONArray("rejected").length());
        assertEquals(3, host.prefs.multiplier());
        assertEquals(70, host.prefs.renderScalePercent());
        assertEquals(-1, host.prefs.preset());
        assertEquals(1, host.changes);

        r = tools.run("update_settings", new JSONObject().put("multiplier", 9));
        assertTrue(r.error);
        assertEquals(3, host.prefs.multiplier());

        r = tools.run("apply_preset", new JSONObject().put("preset", "battery_saver"));
        assertEquals(Prefs.PRESET_BATTERY, host.prefs.preset());
        assertEquals(50, host.prefs.renderScalePercent());
        assertEquals("Applied preset: Battery saver", r.summary);

        r = tools.run("select_app", new JSONObject().put("package", "com.game.one"));
        assertEquals("com.game.one", host.prefs.targetPackage());
        r = tools.run("list_apps", new JSONObject().put("games_only", true));
        assertEquals(1, new JSONObject(r.json).getInt("total"));

        JSONObject status = new JSONObject(tools.run("get_status", new JSONObject()).json);
        assertEquals("battery_saver", status.getJSONObject("settings").getString("active_preset"));
        assertEquals(120, status.getJSONObject("device").getInt("display_refresh_hz"));

        r = tools.run("update_settings", new JSONObject().put("background_color", "#e11d48"));
        assertEquals(Prefs.BG_CUSTOM, host.prefs.backgroundStyle());
        assertEquals(0xFFE11D48, host.prefs.backgroundColor());
        assertEquals("Changed background #E11D48", r.summary);
        tools.run("update_settings", new JSONObject().put("background_color", "aurora"));
        assertEquals(Prefs.BG_AURORA, host.prefs.backgroundStyle());
        assertTrue(tools.run("update_settings", new JSONObject().put("background_color", "crimson")).error);
        assertEquals("aurora", new JSONObject(tools.run("get_status", new JSONObject()).json)
                .getJSONObject("settings").getString("background_color"));

        r = tools.run("update_settings", new JSONObject().put("processor", "cpu_gpu").put("protect_game_fps", false));
        assertEquals(NativeEngine.PROCESSOR_HYBRID, host.prefs.processor());
        assertFalse(host.prefs.protectGame());
        assertTrue(tools.run("update_settings", new JSONObject().put("processor", "npu")).error);
        r = tools.run("apply_preset", new JSONObject().put("preset", "gpu_heavy_games"));
        assertEquals(Prefs.PRESET_HEAVY, host.prefs.preset());
        assertEquals(NativeEngine.PROCESSOR_LSFG_CPU, host.prefs.processor());
        assertTrue(host.prefs.protectGame());
        JSONObject st = new JSONObject(tools.run("get_status", new JSONObject()).json).getJSONObject("settings");
        assertEquals("lsfg_cpu", st.getString("processor"));
        tools.run("update_settings", new JSONObject().put("processor", "cpu_gpu"));
        assertEquals(NativeEngine.PROCESSOR_HYBRID, host.prefs.processor());
        tools.run("update_settings", new JSONObject().put("processor", "lsfg_cpu"));
        assertEquals(NativeEngine.PROCESSOR_LSFG_CPU, host.prefs.processor());
        tools.run("apply_preset", new JSONObject().put("preset", "balanced"));
        assertEquals(NativeEngine.PROCESSOR_GPU, host.prefs.processor());

        tools.run("open_page", new JSONObject().put("page", "setup"));
        assertEquals("setup", host.page);
        assertTrue(tools.run("nope", new JSONObject()).error);
    }

    @Test
    public void toolSchemasAreWellFormed() throws Exception {
        JSONArray specs = AiTools.SPECS;
        assertEquals(BuildConfig.QUEST ? 7 : 6, specs.length());
        for (int i = 0; i < specs.length(); i++) {
            JSONObject s = specs.getJSONObject(i);
            assertTrue(s.getString("name").matches("^[a-z_]{1,64}$"));
            JSONObject schema = s.getJSONObject("schema");
            assertEquals("object", schema.getString("type"));
            assertFalse(schema.getJSONObject("properties").has("__required"));
            JSONArray req = schema.optJSONArray("required");
            if (req != null) {
                for (int j = 0; j < req.length(); j++) {
                    assertTrue(schema.getJSONObject("properties").has(req.getString(j)));
                }
            }
        }
    }
}
