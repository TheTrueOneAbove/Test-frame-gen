// SPDX-License-Identifier: GPL-3.0-or-later
package io.github.thetrueoneabove.framegen;

import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import java.util.regex.Pattern;

/**
 * The AI services the assistant can talk to. Two wire protocols cover all of them: Anthropic's
 * Messages API, and the OpenAI-compatible Chat Completions API that OpenAI, Google Gemini (its
 * OpenAI endpoint), OpenRouter, Groq, Mistral, DeepSeek, xAI, Together and local servers such as
 * Ollama or LM Studio all speak.
 */
final class AiProvider {
    enum Protocol { ANTHROPIC, OPENAI }

    final String id;
    final String name;
    final Protocol protocol;
    /** API root without a trailing slash, e.g. https://api.openai.com/v1 (empty for custom). */
    final String baseUrl;
    final String defaultModel;
    /** Model id prefixes in order of preference, used to pick a model from the provider's list. */
    final String[] preferred;
    final boolean keyRequired;
    final String keyHint;

    private AiProvider(String id, String name, Protocol protocol, String baseUrl, String defaultModel,
                       String[] preferred, boolean keyRequired, String keyHint) {
        this.id = id;
        this.name = name;
        this.protocol = protocol;
        this.baseUrl = baseUrl;
        this.defaultModel = defaultModel;
        this.preferred = preferred;
        this.keyRequired = keyRequired;
        this.keyHint = keyHint;
    }

    static final AiProvider ANTHROPIC = new AiProvider("anthropic", "Anthropic (Claude)", Protocol.ANTHROPIC,
            "https://api.anthropic.com/v1", "claude-opus-5-5",
            new String[] {"claude-opus-5-5", "claude-sonnet-5-5", "claude-opus", "claude-sonnet", "claude-haiku"},
            true, "sk-ant-…");
    static final AiProvider OPENAI = new AiProvider("openai", "OpenAI", Protocol.OPENAI,
            "https://api.openai.com/v1", "gpt-5-mini",
            new String[] {"gpt-5-mini", "gpt-5", "gpt-4.1-mini", "gpt-4.1", "gpt-4o-mini", "gpt-4o"},
            true, "sk-…");
    static final AiProvider GEMINI = new AiProvider("gemini", "Google Gemini", Protocol.OPENAI,
            "https://generativelanguage.googleapis.com/v1beta/openai", "gemini-2.5-flash",
            new String[] {"gemini-3-flash", "gemini-2.5-flash", "gemini-3-pro", "gemini-2.5-pro", "gemini-2.0-flash"},
            true, "AIza…");
    static final AiProvider OPENROUTER = new AiProvider("openrouter", "OpenRouter", Protocol.OPENAI,
            "https://openrouter.ai/api/v1", "openrouter/auto",
            new String[] {"openrouter/auto"}, true, "sk-or-…");
    static final AiProvider GROQ = new AiProvider("groq", "Groq", Protocol.OPENAI,
            "https://api.groq.com/openai/v1", "llama-3.3-70b-versatile",
            new String[] {"llama-3.3-70b-versatile", "openai/gpt-oss-120b", "moonshotai/kimi-k2", "llama"},
            true, "gsk_…");
    static final AiProvider MISTRAL = new AiProvider("mistral", "Mistral", Protocol.OPENAI,
            "https://api.mistral.ai/v1", "mistral-large-latest",
            new String[] {"mistral-large-latest", "mistral-medium-latest", "mistral-small-latest"},
            true, "API key");
    static final AiProvider DEEPSEEK = new AiProvider("deepseek", "DeepSeek", Protocol.OPENAI,
            "https://api.deepseek.com/v1", "deepseek-chat",
            new String[] {"deepseek-chat"}, true, "sk-…");
    static final AiProvider XAI = new AiProvider("xai", "xAI (Grok)", Protocol.OPENAI,
            "https://api.x.ai/v1", "grok-4",
            new String[] {"grok-4", "grok-3"}, true, "xai-…");
    static final AiProvider TOGETHER = new AiProvider("together", "Together AI", Protocol.OPENAI,
            "https://api.together.xyz/v1", "meta-llama/Llama-3.3-70B-Instruct-Turbo",
            new String[] {"meta-llama/Llama-3.3-70B-Instruct-Turbo", "Qwen/", "deepseek-ai/"}, true, "API key");
    static final AiProvider CUSTOM = new AiProvider("custom", "Custom (OpenAI-compatible)", Protocol.OPENAI,
            "", "", new String[0], false, "Optional");

    static final AiProvider[] ALL = {ANTHROPIC, OPENAI, GEMINI, OPENROUTER, GROQ, MISTRAL, DEEPSEEK, XAI,
        TOGETHER, CUSTOM};

    static AiProvider byId(String id) {
        for (AiProvider p : ALL) if (p.id.equals(id)) return p;
        return ANTHROPIC;
    }

    static String[] names() {
        String[] n = new String[ALL.length];
        for (int i = 0; i < ALL.length; i++) n[i] = ALL[i].name;
        return n;
    }

    private static final Pattern DEEPSEEK_KEY = Pattern.compile("^sk-[0-9a-f]{32}$");

    /** Recognises a provider from the shape of its API key, or returns null. */
    static AiProvider detect(String rawKey) {
        if (rawKey == null) return null;
        String k = rawKey.trim();
        if (k.startsWith("sk-ant-")) return ANTHROPIC;
        if (k.startsWith("sk-or-")) return OPENROUTER;
        if (k.startsWith("gsk_")) return GROQ;
        if (k.startsWith("AIza")) return GEMINI;
        if (k.startsWith("xai-")) return XAI;
        if (k.startsWith("tgp_")) return TOGETHER;
        if (k.startsWith("sk-proj-") || k.startsWith("sk-svcacct-")) return OPENAI;
        if (DEEPSEEK_KEY.matcher(k).matches()) return DEEPSEEK;
        if (k.startsWith("sk-") && k.length() >= 40) return OPENAI;
        return null;
    }

    /** Host name requests go to (shown to the user next to the key field). */
    static String hostOf(String url) {
        try {
            return new java.net.URL(url).getHost();
        } catch (Exception e) {
            return url;
        }
    }

    private static final String[] NOT_CHAT = {"embed", "whisper", "tts", "dall-e", "image", "audio",
        "moderation", "transcribe", "realtime", "rerank", "guard", "davinci", "babbage", "search",
        "computer-use", "veo", "imagen", "aqa", "learnlm", "-vision-"};

    /** Drops models that cannot chat (embeddings, speech, image generation, ...). */
    static List<String> chatModels(List<String> all) {
        List<String> out = new ArrayList<>();
        for (String m : all) {
            String l = m.toLowerCase(Locale.ROOT);
            boolean skip = false;
            for (String s : NOT_CHAT) {
                if (l.contains(s)) {
                    skip = true;
                    break;
                }
            }
            if (!skip) out.add(m);
        }
        return out.isEmpty() ? all : out;
    }

    /** Picks the best available model: the first preferred prefix with a match, else the first. */
    String pickModel(List<String> available) {
        if (available.isEmpty()) return defaultModel;
        for (String pref : preferred) {
            for (String m : available) if (m.equals(pref)) return m;
            for (String m : available) if (m.startsWith(pref)) return m;
        }
        return available.get(0);
    }
}
