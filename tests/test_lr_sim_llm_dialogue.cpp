// LR-298: the language model of the talk (src/sim/llm_dialogue, src/client2d/llm2d): the
// providers' requests and answers, the answer's parsing, the intents' whitelist and caps, the
// broker, and the talk window with a mock model. No network: a mock transport answers.
#include <algorithm>
#include <cstdlib>
#include <set>
#include <string>

#include "client2d/llm2d.hpp"
#include "client2d/talk2d.hpp"
#include "framework.hpp"
#include "sim/ai.hpp"
#include "sim/dialogue_say.hpp"
#include "sim/llm_dialogue.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;
namespace llm = lr::sim::llm;

namespace {

const std::string kRoot = LR_SIM_SOURCE_DIR;

struct LlmFixture {
    Content content = Content::load(kRoot + "/content/ai");
    Loc loc = Loc::load(kRoot + "/content/loc");
    Json wheel = loadJsonFile(kRoot + "/content/ui/wheel.json");
};

LlmFixture& fx() {
    static LlmFixture f;
    return f;
}

World village() {
    Json cfg = loadJsonFile(kRoot + "/content/sim/test_world.json");
    cfg["village_plan"] = true;
    World v = makeTestWorld(fx().content, cfg, 7);
    installAi(v);
    return v;
}

std::pair<EntityId, EntityId> pair2(World& w) {
    EntityId a = kNone, b = kNone;
    for (auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive || c.body.ageDays / kDaysPerYear < 18) continue;
        if (a == kNone) a = id;
        else if (c.status.family != w.character(a)->status.family) {
            b = id;
            break;
        }
    }
    if (a != kNone && b != kNone) {
        Vec2 p = w.character(a)->pos;
        p.x += 1.0;
        w.character(b)->pos = p;
    }
    return {a, b};
}

llm::ProviderConfig cfgOf(const std::string& kind) {
    llm::ProviderConfig p;
    p.kind = kind;
    p.baseUrl = kind == "local" ? "http://127.0.0.1:8777" : kind == "openai" ? "https://api.openai.com/" : "https://api.anthropic.com";
    p.model = kind == "local" ? "" : "m1";
    p.apiKey = kind == "local" ? "" : "sk-test";
    return p;
}

std::string header(const llm::HttpRequest& r, const std::string& k) {
    for (const auto& [a, b] : r.headers)
        if (a == k) return b;
    return {};
}

// An OpenAI-compatible answer around the model's text.
llm::HttpResponse openaiAnswer(const std::string& content) {
    return {200, Json{{"choices", Json::array({{{"message", {{"role", "assistant"}, {"content", content}}}}})}}.dump(), ""};
}

} // namespace

TEST(lr_llm_requests_per_provider) {
    const std::vector<llm::Message> msgs = {{"system", "be brief"}, {"user", "{\"draft\":\"hi\"}"}};
    // local: llama-server, no key, no model, thinking off by extra_body
    llm::ProviderConfig loc = cfgOf("local");
    loc.extraBody = {{"chat_template_kwargs", {{"enable_thinking", false}}}};
    CHECK(loc.problem().empty());
    const llm::HttpRequest a = llm::buildRequest(loc, msgs);
    CHECK_EQ(a.url, std::string("http://127.0.0.1:8777/v1/chat/completions"));
    CHECK(header(a, "Authorization").empty());
    const Json ab = Json::parse(a.body);
    CHECK(!ab.contains("model"));
    CHECK_EQ(ab["messages"].size(), size_t(2));
    CHECK_EQ(ab["response_format"]["type"].get<std::string>(), std::string("json_object"));
    CHECK(ab["chat_template_kwargs"]["enable_thinking"] == false);
    // openai: bearer, model, the trailing slash and a /v1 base are not doubled
    llm::ProviderConfig oa = cfgOf("openai");
    const llm::HttpRequest b = llm::buildRequest(oa, msgs);
    CHECK_EQ(b.url, std::string("https://api.openai.com/v1/chat/completions"));
    CHECK_EQ(header(b, "Authorization"), std::string("Bearer sk-test"));
    CHECK_EQ(Json::parse(b.body)["model"].get<std::string>(), std::string("m1"));
    oa.baseUrl = "https://openrouter.ai/api/v1";
    CHECK_EQ(llm::buildRequest(oa, msgs).url, std::string("https://openrouter.ai/api/v1/chat/completions"));
    // anthropic: x-api-key, version, system apart, no prefill, temperature only when set
    llm::ProviderConfig an = cfgOf("anthropic");
    const llm::HttpRequest c = llm::buildRequest(an, msgs);
    CHECK_EQ(c.url, std::string("https://api.anthropic.com/v1/messages"));
    CHECK_EQ(header(c, "x-api-key"), std::string("sk-test"));
    CHECK_EQ(header(c, "anthropic-version"), std::string("2023-06-01"));
    const Json cb = Json::parse(c.body);
    CHECK_EQ(cb["system"].get<std::string>(), std::string("be brief"));
    CHECK_EQ(cb["messages"].size(), size_t(1));
    CHECK_EQ(cb["messages"][0]["role"].get<std::string>(), std::string("user"));
    CHECK(cb["max_tokens"].get<int>() > 0);
    CHECK(cb.contains("temperature"));
    // the shipped anthropic provider (Claude Haiku 5.5): no temperature, thinking off
    an = llm::Rules::fromJson(Json{{"providers", {{"anthropic", {{"base_url", "https://api.anthropic.com"}, {"model", "m1"},
                                                                  {"temperature", nullptr},
                                                                  {"extra_body", {{"thinking", {{"type", "disabled"}}}}}}}}}})
             .providers.at("anthropic");
    an.apiKey = "sk-test";
    const Json hb = Json::parse(llm::buildRequest(an, msgs).body);
    CHECK(!hb.contains("temperature"));
    CHECK_EQ(hb["thinking"]["type"].get<std::string>(), std::string("disabled"));
    // what keeps a config from use
    llm::ProviderConfig bad = cfgOf("openai");
    bad.apiKey.clear();
    CHECK_EQ(bad.problem(), std::string("no_key"));
    bad = cfgOf("anthropic");
    bad.model.clear();
    CHECK_EQ(bad.problem(), std::string("no_model"));
    bad.kind = "gemini";
    CHECK_EQ(bad.problem(), std::string("bad_kind"));
    bad = cfgOf("local");
    bad.baseUrl = "127.0.0.1:8777";
    CHECK_EQ(bad.problem(), std::string("no_url"));
}

TEST(lr_llm_split_url) {
    llm::Url u;
    CHECK(llm::splitUrl("http://127.0.0.1:8777/v1/chat/completions", u));
    CHECK_EQ(u.scheme, std::string("http"));
    CHECK_EQ(u.host, std::string("127.0.0.1"));
    CHECK_EQ(u.port, 8777);
    CHECK_EQ(u.path, std::string("/v1/chat/completions"));
    CHECK(llm::splitUrl("https://api.anthropic.com", u));
    CHECK_EQ(u.port, 443);
    CHECK_EQ(u.path, std::string("/"));
    CHECK(!llm::splitUrl("ftp://x", u));
    CHECK(!llm::splitUrl("https://user:pw@host/", u));
    CHECK(!llm::splitUrl("http://host:notaport/", u));
}

TEST(lr_llm_parse_responses) {
    std::string text, err;
    // openai shape
    CHECK(llm::parseResponse(cfgOf("openai"), openaiAnswer("{\"line\":\"Здравствуй\"}"), text, err));
    CHECK_EQ(text, std::string("{\"line\":\"Здравствуй\"}"));
    // anthropic: the object cut out of a ```json fence; a thinking block before the text skipped
    const llm::HttpResponse an{200, Json{{"content", Json::array({{{"type", "thinking"}, {"thinking", ""}},
                                                                   {{"type", "text"}, {"text", "```json\n{\"line\":\"Хайре\"}\n```"}}})},
                                         {"stop_reason", "end_turn"}}.dump(), ""};
    CHECK(llm::parseResponse(cfgOf("anthropic"), an, text, err));
    CHECK_EQ(Json::parse(text)["line"].get<std::string>(), std::string("Хайре"));
    // errors: http with the API's message, no connection, refusal, empty
    const llm::HttpResponse e401{401, Json{{"error", {{"message", "invalid x-api-key"}}}}.dump(), ""};
    CHECK(!llm::parseResponse(cfgOf("anthropic"), e401, text, err));
    CHECK_EQ(err, std::string("http_401: invalid x-api-key"));
    CHECK(!llm::parseResponse(cfgOf("local"), llm::HttpResponse{0, "", "refused"}, text, err));
    CHECK_EQ(err, std::string("no_connection"));
    const llm::HttpResponse ref{200, Json{{"content", Json::array()}, {"stop_reason", "refusal"}}.dump(), ""};
    CHECK(!llm::parseResponse(cfgOf("anthropic"), ref, text, err));
    CHECK_EQ(err, std::string("refused"));
    CHECK(!llm::parseResponse(cfgOf("openai"), openaiAnswer("  "), text, err));
    CHECK_EQ(err, std::string("empty"));
    CHECK(!llm::parseResponse(cfgOf("openai"), llm::HttpResponse{200, "<html>", ""}, text, err));
    CHECK_EQ(err, std::string("bad_json"));
}

TEST(lr_llm_parse_turn) {
    llm::Turn t;
    // a reasoning block and a fence around the object; text braces inside the line
    CHECK(llm::parseTurn("<think>hm {not json}</think>```json\n{\"line\":\"Ну {ладно}\",\"intents\":[{\"kind\":\"feel\",\"axis\":\"trust\",\"delta\":0.5},"
                         "{\"kind\":\"remember\",\"mem\":\"promise\",\"valence\":0.4,\"note\":\"вернуть топор\"}]}\n```",
                         t));
    CHECK_EQ(t.line, std::string("Ну {ладно}"));
    CHECK_EQ(t.intents.size(), size_t(2));
    CHECK_EQ(t.intents[0].axis, std::string("trust"));
    CHECK_EQ(t.intents[1].memKind, std::string("promise"));
    CHECK(t.intents[1].delta > 0.39);
    // "type" for "kind" is read the same
    CHECK(llm::parseTurn("{\"line\":\"x\",\"intents\":[{\"type\":\"feel\",\"axis\":\"trust\",\"delta\":0.2}]}", t));
    CHECK_EQ(t.intents.size(), size_t(1));
    CHECK_EQ(t.intents[0].kind, std::string("feel"));
    // plain text: the line alone
    CHECK(llm::parseTurn("Да пребудут с тобой боги.", t));
    CHECK_EQ(t.line, std::string("Да пребудут с тобой боги."));
    CHECK(t.intents.empty());
    // the free speech's pick
    CHECK(llm::parseTurn("{\"pick\":{\"topic\":2},\"line\":\"Что нового?\"}", t));
    CHECK_EQ(t.pickTopic, std::string("2"));
    CHECK(llm::parseTurn("{\"pick\":{\"act\":\"compliment\",\"tone\":\"warm\"},\"line\":\"x\"}", t));
    CHECK_EQ(t.pickAct, std::string("compliment"));
    CHECK_EQ(t.pickTone, std::string("warm"));
    CHECK(!llm::parseTurn("   ", t));
    // the line cleaned: the name and the quotes off, cut at a sentence
    CHECK_EQ(llm::cleanLine("Мелитта: «Привет»", 100), std::string("Привет"));
    const std::string longLine = "Первое предложение тут. Второе предложение длиннее первого. Третье.";
    const std::string cut = llm::cleanLine(longLine, 50);
    CHECK(cut.size() <= 50);
    CHECK_EQ(cut, std::string("Первое предложение тут."));
}

TEST(lr_llm_rules_from_content) {
    const llm::Rules& R = llm::rules(fx().content);
    CHECK(R.providers.count("local") && R.providers.count("openai") && R.providers.count("anthropic"));
    CHECK(R.providers.at("local").problem().empty());   // the bundled server needs no key
    for (const auto& [k, p] : R.providers) CHECK(p.apiKey.empty());   // never a key in content
    CHECK(!R.system.empty() && !R.systemFree.empty());
    const llm::IntentRule* want = R.intent("want");
    CHECK(want && !want->acts.empty());
    for (const auto& a : want->acts) CHECK(fx().content.interaction(a) != nullptr);   // every allowed act exists
    CHECK(R.intent("feel") && R.intent("remember") && R.intent("end"));
    CHECK(R.relCap > 0 && R.relCap <= R.relCapTalk);
}

TEST(lr_llm_validate_intents) {
    const llm::Rules& R = llm::rules(fx().content);
    std::vector<llm::Intent> in(5);
    in[0].kind = "want", in[0].act = "steal";            // not allowed
    in[1].kind = "feel", in[1].axis = "trust", in[1].delta = 7.0;   // clamped
    in[2].kind = "summon_dragon";                        // unknown kind
    in[3].kind = "remember", in[3].memKind = "promise", in[3].note = "вернуть долг";
    in[4].kind = "want", in[4].act = "compliment";       // over the per-turn cap (2)
    std::vector<std::string> why;
    const auto ok = llm::validate(R, fx().content, in, &why);
    CHECK_EQ(ok.size(), size_t(2));
    CHECK_EQ(ok[0].kind, std::string("feel"));
    CHECK_EQ(ok[0].delta, 1.0);
    CHECK_EQ(ok[1].kind, std::string("remember"));
    CHECK_EQ(why.size(), size_t(3));
    CHECK_EQ(why[0], std::string("want:act"));
    CHECK_EQ(why[1], std::string("summon_dragon:kind"));
    CHECK_EQ(why[2], std::string("want:too_many"));
}

TEST(lr_llm_apply_intents_caps) {
    World w = village();
    auto [a, b] = pair2(w);
    Character& sp = *w.character(a);
    Character& li = *w.character(b);
    const llm::Rules& R = llm::rules(fx().content);
    const size_t q0 = sp.ai.queue.size(), m0 = sp.memory.size();
    const double t0 = sp.relations[li.id].trust;
    std::vector<llm::Intent> in(3);
    in[0].kind = "want", in[0].act = "compliment", in[0].target = "listener";
    in[1].kind = "feel", in[1].axis = "trust", in[1].delta = 1.0;
    in[2].kind = "remember", in[2].memKind = "gratitude", in[2].delta = 0.6, in[2].note = "помог с сеном";
    CHECK(!llm::applyIntents(w, sp, li, R, in));
    CHECK_EQ(sp.ai.queue.size(), q0 + 1);
    CHECK_EQ(sp.ai.queue.back().task, std::string("compliment"));
    CHECK_EQ(sp.ai.queue.back().target, li.id);
    CHECK_EQ(sp.ai.queue.back().source, std::string("llm"));
    CHECK(std::abs(sp.relations[li.id].trust - t0 - R.relCap) < 1e-9);   // one turn: at most relCap
    CHECK(sp.memory.size() >= m0 + 1);
    bool mem = false;
    for (const auto& m : sp.memory) mem |= m.type == "llm.gratitude" && m.prop.value("note", std::string()) == "помог с сеном";
    CHECK(mem);
    // a day of talk moves an axis at most relCapTalk
    for (int i = 0; i < 10; ++i) llm::applyIntents(w, sp, li, R, {in[1]});
    CHECK(sp.relations[li.id].trust - t0 <= R.relCapTalk + 1e-9);
    CHECK(sp.relations[li.id].trust - t0 >= R.relCapTalk - 1e-9);
    // end asks to end the talk
    llm::Intent end;
    end.kind = "end";
    CHECK(llm::applyIntents(w, sp, li, R, {end}));
}

TEST(lr_llm_broker_jobs) {
    llm::Broker b;
    llm::Job j;
    j.key = "k1";
    CHECK_EQ(b.submit(j), 0u);   // off: nothing queued
    b.configure(true, cfgOf("local"));
    CHECK(b.submit(j) > 0);
    CHECK_EQ(b.submit(j), 0u);   // the same line is asked once
    CHECK(b.asked("k1"));
    for (int i = 2; i <= 9; ++i) {
        llm::Job x;
        x.key = "k" + std::to_string(i);
        b.submit(x, 6);
    }
    CHECK_EQ(b.status()["pending"].get<size_t>(), size_t(6));   // the oldest dropped
    CHECK(!b.asked("k1"));
    int calls = 0;
    const int ran = llm::pump(b, [&](const llm::HttpRequest&, int) {
        ++calls;
        return calls % 2 ? openaiAnswer("{\"line\":\"x\"}") : llm::HttpResponse{0, "", "refused"};
    });
    CHECK_EQ(ran, 6);
    CHECK_EQ(b.takeDone().size(), size_t(6));
    CHECK(b.takeDone().empty());
    CHECK_EQ(b.status()["ok"].get<int>(), 3);
    CHECK_EQ(b.status()["fail"].get<int>(), 3);
    CHECK(b.status()["last_error"].get<std::string>().rfind("no_connection", 0) == 0);
    // off forgets the pending jobs
    b.submit(llm::Job{});
    b.configure(false, cfgOf("local"));
    CHECK_EQ(b.status()["pending"].get<size_t>(), size_t(0));
}

TEST(lr_llm_config_from_settings) {
    const llm::Rules& R = llm::rules(fx().content);
    bool on = true;
    llm::ProviderConfig p = c2::llmConfig(R, Json::object(), &on);
    CHECK(!on);   // off by default
    CHECK_EQ(p.kind, std::string("local"));
    CHECK(!p.baseUrl.empty());
    p = c2::llmConfig(R, {{"llm_dialogue", true}, {"llm_provider", "anthropic"}, {"llm_key", "sk-a"}}, &on);
    CHECK(on);
    CHECK_EQ(p.kind, std::string("anthropic"));
    CHECK_EQ(p.baseUrl, std::string("https://api.anthropic.com"));
    CHECK_EQ(p.apiKey, std::string("sk-a"));
    p = c2::llmConfig(R, {{"llm_provider", "openai"}, {"llm_url", "http://localhost:1234"}, {"llm_model", "qwen"}});
    CHECK_EQ(p.baseUrl, std::string("http://localhost:1234"));
    CHECK_EQ(p.model, std::string("qwen"));
}

// The talk window with the model on: the other side's newest line is sent with the context,
// the answer voices it, the intents reach the sim; with the model off nothing changes.
TEST(lr_llm_talk_window_voices_lines) {
    World w = village();
    auto [me, other] = pair2(w);
    CHECK(me != kNone && other != kNone);
    Character& m = *w.character(me);
    Character& o = *w.character(other);
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    c2::ActCatalog acts = c2::ActCatalog::make(w, fx().wheel);
    c2::TalkCatalog cat = c2::TalkCatalog::make(fx().wheel);
    // a line of theirs to me
    SaidLine said;
    for (const char* act : {"chat", "greet", "tell_news", "joke", "compliment"}) {
        said = say(w, o, m, act);
        if (said.ok()) break;
    }
    CHECK(said.ok());
    // a memory of theirs about me, for the context
    MemoryEntry mem;
    mem.tick = w.now();
    mem.type = "llm.promise";
    mem.who = {me};
    mem.salience = 0.9;
    mem.prop = Json{{"note", "обещал помочь с жатвой"}};
    w.remember(o, mem);

    llm::Broker& b = llm::broker();
    b.clear();
    b.configure(false, cfgOf("local"));
    const Json off = c2::talkJson(w, t, acts, cat, me, other, "");
    CHECK(!off.contains("llm"));
    CHECK(!off["lines"].empty());
    for (const auto& ln : off["lines"]) CHECK(!ln.contains("_lk") && !ln.contains("llm") && !ln.contains("llm_wait"));
    const std::string draft = off["lines"].back()["text"].get<std::string>();

    b.configure(true, cfgOf("local"));
    const Json wait = c2::talkJson(w, t, acts, cat, me, other, "");
    CHECK(wait.contains("llm"));
    CHECK(wait["lines"].back().value("llm_wait", false));
    CHECK_EQ(wait["lines"].back()["text"].get<std::string>(), draft);   // the draft shows meanwhile
    CHECK_EQ(b.status()["pending"].get<size_t>(), size_t(1));
    c2::talkJson(w, t, acts, cat, me, other, "");   // asked once
    CHECK_EQ(b.status()["pending"].get<size_t>(), size_t(1));

    Json sent;
    const size_t q0 = o.ai.queue.size();
    llm::pump(b, [&](const llm::HttpRequest& r, int) {
        sent = Json::parse(r.body);
        return openaiAnswer("{\"line\":\"Хайре, сосед! Жатва не ждёт.\",\"intents\":[{\"kind\":\"want\",\"act\":\"ask_help\",\"target\":\"listener\"},"
                            "{\"kind\":\"want\",\"act\":\"rob\"}]}");
    });
    // what the model was told: the two by name, the draft, the memory about me, the allowed intents
    const Json ctx = Json::parse(sent["messages"][1]["content"].get<std::string>());
    CHECK_EQ(ctx["draft"].get<std::string>(), draft);
    CHECK(!ctx["speaker"]["name"].get<std::string>().empty());
    CHECK(!ctx["listener"]["name"].get<std::string>().empty());
    CHECK(ctx["relation"].contains("trust"));
    bool promised = false;
    for (const auto& e : ctx["memories"]) promised |= e["what"] == "обещал помочь с жатвой" && e.value("about_listener", false);
    CHECK(promised);
    CHECK(ctx["allowed"]["want"].is_array());
    CHECK(sent["messages"][0]["content"].get<std::string>().find("Russian") != std::string::npos);

    const Json done = c2::talkJson(w, t, acts, cat, me, other, "");
    CHECK_EQ(done["lines"].back()["text"].get<std::string>(), std::string("Хайре, сосед! Жатва не ждёт."));
    CHECK(done["lines"].back().value("llm", false));
    CHECK(!done["lines"].back().value("llm_wait", false));
    CHECK_EQ(o.ai.queue.size(), q0 + 1);   // ask_help queued, rob dropped
    CHECK_EQ(o.ai.queue.back().task, std::string("ask_help"));
    CHECK_EQ(o.ai.queue.back().source, std::string("llm"));
    b.configure(false, cfgOf("local"));
    b.clear();
}

// LR-316: the player's own words stay theirs in the talk; the model only reads what they mean
// among the options (freeOptions from the talk), and the sim does the topic without its ready line.
TEST(lr_llm_free_speech_picks_an_option) {
    World w = village();
    auto [me, other] = pair2(w);
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    c2::ActCatalog acts = c2::ActCatalog::make(w, fx().wheel);
    c2::TalkCatalog cat = c2::TalkCatalog::make(fx().wheel);
    llm::Broker& b = llm::broker();
    b.clear();
    CHECK_EQ(c2::llmSayFree(w, t, b, me, other, "что нового?", Json::object()), std::string("off"));
    b.configure(true, cfgOf("local"));
    const Json j = c2::talkJson(w, t, acts, cat, me, other, "");
    CHECK(!j["topics"].empty());
    const Json options = c2::freeOptions(j);
    CHECK_EQ(options["topics"].size(), j["topics"].size());
    CHECK(options["topics"][0].contains("act"));
    CHECK(!options["acts"].empty());
    for (const auto& a : options["acts"]) CHECK(!a["act"].get<std::string>().empty());
    CHECK(c2::llmSayFree(w, t, b, me, other, "  ", options) == "empty");
    b.clear();   // the talkJson above asked for a voicing; only the free one is pumped below
    const std::string words = "Ну, что слышно в деревне?";
    CHECK(c2::llmSayFree(w, t, b, me, other, words, options).empty());
    CHECK_EQ(b.free(me, other)["status"].get<std::string>(), std::string("wait"));
    // the words show at once, as typed
    auto mine = [&](const Json& talk) {
        std::vector<std::string> out;
        for (const auto& ln : talk["lines"])
            if (ln.value("who", kNone) == me) out.push_back(ln["text"].get<std::string>());
        return out;
    };
    Json sent;
    llm::pump(b, [&](const llm::HttpRequest& r, int) {
        sent = Json::parse(r.body);
        return openaiAnswer("{\"pick\":{\"topic\":0}}");
    });
    const Json ctx = Json::parse(sent["messages"][1]["content"].get<std::string>());
    CHECK_EQ(ctx["words"].get<std::string>(), words);
    CHECK(!ctx.contains("allowed"));
    CHECK(ctx["options"].contains("acts"));
    CHECK(!ctx["options"].contains("talk"));
    CHECK(ctx["talk"].is_array());
    c2::llmApplyDone(w, t, b);
    const Json st = b.free(me, other);
    CHECK_EQ(st["status"].get<std::string>(), std::string("ok"));
    CHECK_EQ(st["result"].get<std::string>(), std::string("topic"));
    CHECK_EQ(st["line"].get<std::string>(), words);
    b.configure(false, cfgOf("local"));
    const Json after = c2::talkJson(w, t, acts, cat, me, other, "");
    const auto said = mine(after);
    CHECK(!said.empty());
    CHECK_EQ(said.back(), words);   // the ready line of the topic is not shown in their place
    int n = 0;
    for (const auto& s2 : said) n += s2 == words;
    CHECK_EQ(n, 1);
    // a pick outside the options does nothing in the world: the listener answers the words themself
    b.configure(true, cfgOf("local"));
    b.clear();
    CHECK(c2::llmSayFree(w, t, b, me, other, "Ты её любил?", options).empty());
    llm::pump(b, [&](const llm::HttpRequest&, int) { return openaiAnswer("{\"pick\":{\"act\":\"steal_horse\"}}"); });
    c2::llmApplyDone(w, t, b);
    CHECK_EQ(b.free(me, other)["result"].get<std::string>(), std::string("none"));
    const Json reply = c2::talkJson(w, t, acts, cat, me, other, "");
    const Json& last = reply["lines"].back();
    CHECK_EQ(last["who"].get<EntityId>(), other);
    CHECK(last.value("llm_wait", false));
    CHECK_EQ(reply["lines"][reply["lines"].size() - 2]["text"].get<std::string>(), std::string("Ты её любил?"));
    // the answer is written with no draft, to the words as said
    llm::pump(b, [&](const llm::HttpRequest& r, int) {
        sent = Json::parse(r.body);
        return openaiAnswer("{\"line\":\"Не твоё это дело, путник.\",\"intents\":[]}");
    });
    const Json rctx = Json::parse(sent["messages"][1]["content"].get<std::string>());
    CHECK(!rctx.contains("draft"));
    CHECK_EQ(rctx["talk"].back()["text"].get<std::string>(), std::string("Ты её любил?"));
    CHECK_EQ(rctx["talk"].back()["who"].get<std::string>(), std::string("listener"));
    const Json answered = c2::talkJson(w, t, acts, cat, me, other, "");
    CHECK_EQ(answered["lines"].back()["text"].get<std::string>(), std::string("Не твоё это дело, путник."));
    // a pick of none is "none" too
    b.clear();
    CHECK(c2::llmSayFree(w, t, b, me, other, "Красиво тут", options).empty());
    llm::pump(b, [&](const llm::HttpRequest&, int) { return openaiAnswer("{\"pick\":{\"none\":true}}"); });
    c2::llmApplyDone(w, t, b);
    CHECK_EQ(b.free(me, other)["status"].get<std::string>(), std::string("ok"));
    CHECK_EQ(b.free(me, other)["result"].get<std::string>(), std::string("none"));
    b.configure(false, cfgOf("local"));
    b.clear();
}

// LR-316: an NPC's line to another NPC of the circle is voiced to that one, with the player present
TEST(lr_llm_circle_line_to_its_own_listener) {
    World w = village();
    auto [me, other] = pair2(w);
    Character& m = *w.character(me);
    Character& o = *w.character(other);
    Character* third = nullptr;
    for (auto& [cid, c] : w.characters())
        if (cid != me && cid != other && c.body.alive && !c.isAnimal() && c.body.ageDays > 16 * kDaysPerYear) {
            third = &c;
            break;
        }
    CHECK(third != nullptr);
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    // a line of theirs to the third, heard by me (my trace has it as in a circle)
    SaidLine said;
    for (const char* act : {"chat", "greet", "tell_news", "joke", "compliment"}) {
        said = say(w, o, *third, act);
        if (said.ok()) break;
    }
    CHECK(said.ok());
    Json lines = Json::array();
    lines.push_back({{"who", other}, {"text", "Доброго дня."}, {"tick", w.now()}, {"_lk", "k1"}, {"_li", third->id}});
    llm::Broker& b = llm::broker();
    b.clear();
    b.configure(true, cfgOf("local"));
    c2::llmVoiceLines(w, t, b, me, lines);
    Json sent;
    llm::pump(b, [&](const llm::HttpRequest& r, int) {
        sent = Json::parse(r.body);
        return openaiAnswer("{\"line\":\"x\",\"intents\":[]}");
    });
    const Json ctx = Json::parse(sent["messages"][1]["content"].get<std::string>());
    CHECK(ctx["listener"]["name"].get<std::string>() != ctx["others_present"][0].get<std::string>());
    bool playerThere = false;
    for (const auto& n : ctx["others_present"]) playerThere |= n.get<std::string>().size() > 0;
    CHECK(playerThere);
    CHECK_EQ(ctx["others_present"].size(), size_t(1));
    CHECK(!lines[0].contains("_li"));
    (void)m;
    b.configure(false, cfgOf("local"));
    b.clear();
}

// LR-329: the player's words may do the acts of free_speech.extra_acts too, offered only when the
// button could do them (actsJson's check), and what the model picks goes through the same perform
TEST(lr_llm_free_speech_extra_acts_as_buttons) {
    World w = village();
    auto [me, other] = pair2(w);
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    c2::ActCatalog acts = c2::ActCatalog::make(w, fx().wheel);
    c2::TalkCatalog cat = c2::TalkCatalog::make(fx().wheel);
    const llm::Rules& R = llm::rules(w.content());
    CHECK(!R.freeActs.empty());
    CHECK(std::find(R.freeActs.begin(), R.freeActs.end(), "invite_follow") != R.freeActs.end());
    const Json opts = c2::freeOptionsFor(w, t, acts, cat, me, other);
    std::set<std::string> offered;
    for (const auto& a : opts["acts"]) offered.insert(a["act"].get<std::string>());
    // every extra act: offered exactly when its button can (a parametric one: through its choices)
    c2::ActCatalog more;
    more.personActs = R.freeActs;
    int can = 0, cannot = 0;
    std::string blocked;
    for (const auto& a : c2::actsJson(w, t, more, me, other)) {
        const std::string id = a["id"].get<std::string>();
        if (a.contains("choices")) continue;
        if (a["can"].get<bool>()) {
            ++can;
            CHECK(offered.count(id) == 1);
        } else {
            ++cannot;
            CHECK(offered.count(id) == 0);
            if (blocked.empty()) blocked = id;
        }
    }
    CHECK(can > 0);
    // the wheel's acts are there as before
    const Json talk = c2::talkJson(w, t, acts, cat, me, other, "");
    for (const auto& sp : talk["spheres"])
        for (const auto& a : sp["acts"])
            if (a.value("can", false) && !a.contains("choices")) CHECK(offered.count(a["id"].get<std::string>()) == 1);
    // a pick the button could not do is not done by words either: the sim's own check refuses it
    if (!blocked.empty()) {
        llm::Broker& b = llm::broker();
        b.clear();
        b.configure(true, cfgOf("local"));
        Json o2 = opts;
        o2["acts"].push_back({{"act", blocked}, {"name", blocked}});   // as if offered by mistake
        CHECK(c2::llmSayFree(w, t, b, me, other, "Сделай это", o2).empty());
        llm::pump(b, [&](const llm::HttpRequest&, int) { return openaiAnswer("{\"pick\":{\"act\":\"" + blocked + "\"}}"); });
        c2::llmApplyDone(w, t, b);
        const std::string res = b.free(me, other)["result"].get<std::string>();
        CHECK(res != "act");
        CHECK(res != "none");
        b.configure(false, cfgOf("local"));
        b.clear();
    }
    (void)cannot;
}

// LR-329: the talk's offers (orders, hire, apprenticeship...) can be taken by words: the model sees
// the words and the chance, the sim gets the command the button sends
TEST(lr_llm_free_speech_offers) {
    llm::Turn turn;
    CHECK(llm::parseTurn("{\"pick\":{\"offer\":1}}", turn));
    CHECK_EQ(turn.pickOffer, std::string("1"));
    CHECK(!turn.pickNone);
    Json talk = {{"me", {{"id", 1}}}, {"them", {{"id", 2}, {"name", "Ясон"}}},
                 {"hireable", Json::array({{{"task", "harvest"}, {"name", "жатва"}, {"price", 4}, {"days", 2}, {"chance", 0.6}}})},
                 {"bonds", Json::array({{{"cmd", "apprentice_ask"}, {"args", {{"id", 1}, {"master", 2}}}, {"text", "Проситься в ученики"}, {"chance", 0.4}}})}};
    const Json o = c2::freeOptions(talk);
    CHECK_EQ(o["offers"].size(), size_t(2));
    CHECK_EQ(o["offers"][0]["cmd"].get<std::string>(), std::string("order_place"));
    CHECK_EQ(o["offers"][0]["args"]["maker"].get<long long>(), 2LL);
    CHECK_EQ(o["offers"][1]["cmd"].get<std::string>(), std::string("apprentice_ask"));
    CHECK_EQ(o["offers"][1]["k"].get<int>(), 1);
    // the model is not shown the commands
    World w = village();
    auto [me, other] = pair2(w);
    c2::ViewText t;
    t.loc = &fx().loc;
    t.lang = "ru";
    llm::Broker& b = llm::broker();
    b.clear();
    b.configure(true, cfgOf("local"));
    Json opts = o;
    opts["offers"][1]["args"] = {{"id", me}, {"master", other}};
    Json sent;
    CHECK(c2::llmSayFree(w, t, b, me, other, "Возьми меня в ученики", opts).empty());
    llm::pump(b, [&](const llm::HttpRequest& r, int) {
        sent = Json::parse(r.body);
        return openaiAnswer("{\"pick\":{\"offer\":1}}");
    });
    const Json ctx = Json::parse(sent["messages"][1]["content"].get<std::string>());
    CHECK_EQ(ctx["options"]["offers"].size(), size_t(2));
    CHECK(!ctx["options"]["offers"][1].contains("cmd"));
    CHECK(!ctx["options"]["offers"][1].contains("args"));
    c2::llmApplyDone(w, t, b);
    const Json st = b.free(me, other);
    CHECK_EQ(st["status"].get<std::string>(), std::string("ok"));
    CHECK_EQ(st.value("offer", std::string()), std::string("1"));
    CHECK(st["result"].get<std::string>() != "none");   // the command ran (its own answer: ok or why not)
    b.configure(false, cfgOf("local"));
    b.clear();
}
