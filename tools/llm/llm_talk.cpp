// LR-340: the player's talks with the live dialogue model, headless (tools/llm/README.md).
// Builds the test village, takes one adult as the player's person, and plays the talks of
// tools/llm/talk_scenarios.json the same way the window does: the player's own words go through
// llmSayFree with freeOptionsFor (what the window can do now), the NPCs' lines are voiced by
// talkJson's llmVoiceLines, the answers are applied by llmApplyDone. The transport is curl, so
// it runs in the cloud as well as on a PC; the key comes from LR_LLM_API_KEY only and is never
// printed or written (it goes to curl through a 0600 temp file).
//
//   lr_llm_talk [--scenario all|free,ask,...] [--seed 7] [--lang ru] [--model claude-haiku-5-5]
//               [--provider anthropic] [--out llm_talk] [--scenarios FILE] [--dry] [--after TICKS]
//
// Out: <out>.md (the talks as read), <out>.jsonl (every call: kind, prompt, answer, ms, tokens).
// --dry answers with a canned model (no network, no key): checks the run itself.
#include <sys/stat.h>
#ifdef _WIN32
#include <process.h>
#define LR_POPEN _popen
#define LR_PCLOSE _pclose
#define LR_GETPID _getpid
#define LR_Q "\""
#else
#include <unistd.h>
#define LR_POPEN ::popen
#define LR_PCLOSE ::pclose
#define LR_GETPID ::getpid
#define LR_Q "'"
#endif

#include <algorithm>
#include <cmath>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "client2d/acts2d.hpp"
#include "client2d/llm2d.hpp"
#include "client2d/talk2d.hpp"
#include "client2d/view2d.hpp"
#include "sim/ai.hpp"
#include "sim/data_fs.hpp"
#include "sim/llm_dialogue.hpp"
#include "sim/talk_circle.hpp"
#include "sim/worldgen.hpp"

using namespace lr::sim;
namespace c2 = lr::client2d;
namespace fs = std::filesystem;

namespace {

// curl as the transport: the body and the headers (the key among them) in 0600 temp files
llm::HttpResponse curlSend(const llm::HttpRequest& r, int timeoutMs) {
    llm::HttpResponse out;
    const fs::path dir = fs::temp_directory_path();
    const std::string tag = std::to_string(LR_GETPID()) + "_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path body = dir / ("lr_llm_body_" + tag), hdr = dir / ("lr_llm_hdr_" + tag), resp = dir / ("lr_llm_resp_" + tag);
    {
        std::ofstream f(body, std::ios::binary);
        f << r.body;
    }
    {
        std::FILE* f = std::fopen(hdr.string().c_str(), "wb");
        if (!f) return out.error = "tmp", out;
#ifndef _WIN32
        ::chmod(hdr.c_str(), 0600);
#endif
        for (const auto& [k, v] : r.headers) std::fprintf(f, "%s: %s\n", k.c_str(), v.c_str());
        std::fclose(f);
    }
    const std::string cmd = "curl -sS -X " + r.method + " -m " + std::to_string(std::max(1, timeoutMs / 1000)) + " -H @" LR_Q + hdr.string() +
                            LR_Q " --data-binary @" LR_Q + body.string() + LR_Q " -o " LR_Q + resp.string() + LR_Q " -w " LR_Q "%{http_code}" LR_Q " " LR_Q + r.url + LR_Q " 2>&1";
    std::string got;
    if (std::FILE* p = LR_POPEN(cmd.c_str(), "r")) {
        char buf[512];
        while (std::fgets(buf, sizeof buf, p)) got += buf;
        LR_PCLOSE(p);
    }
    fs::remove(hdr);
    fs::remove(body);
    std::ifstream rf(resp, std::ios::binary);
    std::stringstream ss;
    ss << rf.rdbuf();
    out.body = ss.str();
    fs::remove(resp);
    try {
        out.code = std::stoi(got.substr(got.size() >= 3 ? got.size() - 3 : 0));
    } catch (...) {
        out.code = 0;
    }
    if (out.code == 0) out.error = got;
    return out;
}

// --dry: an Anthropic-shaped answer; free speech picks the first topic, lines keep the draft
llm::HttpResponse dryAnswer(const llm::HttpRequest& r) {
    const Json req = Json::parse(r.body, nullptr, false);
    std::string sys = req.value("system", std::string());
    std::string user;
    if (req.contains("messages") && !req["messages"].empty()) user = req["messages"].back().value("content", std::string());
    const Json ctx = Json::parse(user, nullptr, false);
    std::string text;
    if (ctx.is_object() && ctx.contains("words")) text = ctx.contains("options") && !ctx["options"].value("topics", Json::array()).empty()
                                                             ? "{\"pick\":{\"topic\":0}}"
                                                             : "{\"pick\":{\"none\":true}}";
    else text = Json{{"line", ctx.is_object() ? ctx.value("draft", std::string("…")) : std::string("…")}, {"intents", Json::array()}}.dump();
    return {200, Json{{"content", Json::array({{{"type", "text"}, {"text", text}}})}, {"usage", {{"input_tokens", 0}, {"output_tokens", 0}}}}.dump(), ""};
}

bool adult(const Character& c) { return c.body.alive && !c.isAnimal() && c.body.ageDays / kDaysPerYear >= 18; }

struct Run {
    World& w;
    c2::ViewText& t;
    c2::ActCatalog& acts;
    c2::TalkCatalog& cat;
    llm::Broker& b;
    bool dry = false;
    std::ofstream& log;
    std::string scenario;
    int calls = 0, fails = 0;
    long inTok = 0, outTok = 0;
    double ms = 0;

    std::map<EntityId, std::string> names;   // as the window shows them (localized)
    std::string nameOf(EntityId id) const {
        if (auto it = names.find(id); it != names.end()) return it->second;
        const Character* c = w.character(id);
        if (!c) return "?";
        const Json n = t.loc ? t.loc->personNoun(t.lang, *c) : Json();
        return n.is_object() ? n.value("nom", c->name) : c->name;
    }
    void learnNames(const Json& j) {
        for (const char* side : {"me", "them"})
            if (j.contains(side) && j[side].contains("id") && j[side].contains("name"))
                names[j[side]["id"].get<EntityId>()] = j[side]["name"].get<std::string>();
        for (const auto& ln : j.value("lines", Json::array()))
            if (ln.contains("who_name") && ln.contains("who")) names[ln["who"].get<EntityId>()] = ln["who_name"].get<std::string>();
    }

    // the broker's jobs until none is left, each logged
    void pump() {
        llm::pump(b, [&](const llm::HttpRequest& r, int timeoutMs) {
            const auto t0 = std::chrono::steady_clock::now();
            llm::HttpResponse resp = dry ? dryAnswer(r) : curlSend(r, timeoutMs);
            const double dt = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            ++calls;
            ms += dt;
            Json row = {{"scenario", scenario}, {"code", resp.code}, {"ms", int(dt)}};
            const Json req = Json::parse(r.body, nullptr, false);
            if (req.is_object()) {
                row["system"] = req.value("system", std::string());
                if (req.contains("messages") && !req["messages"].empty()) {
                    const Json ctx = Json::parse(req["messages"].back().value("content", std::string()), nullptr, false);
                    row["context"] = ctx.is_discarded() ? Json(req["messages"].back().value("content", std::string())) : ctx;
                    row["kind"] = ctx.is_object() && ctx.contains("words") ? "free" : "line";
                }
            }
            const Json rj = Json::parse(resp.body, nullptr, false);
            if (rj.is_object()) {
                std::string text;
                for (const auto& bl : rj.value("content", Json::array()))
                    if (bl.value("type", std::string()) == "text") text += bl.value("text", std::string());
                row["answer"] = text;
                if (rj.contains("usage")) {
                    row["usage"] = rj["usage"];
                    inTok += rj["usage"].value("input_tokens", 0L);
                    outTok += rj["usage"].value("output_tokens", 0L);
                }
                if (rj.contains("error")) row["error"] = rj["error"];
            } else row["error"] = resp.error.empty() ? resp.body.substr(0, 300) : resp.error;
            if (resp.code != 200) ++fails;
            log << row.dump() << "\n";
            log.flush();
            return resp;
        });
    }

    // The talk window as the player sees it, the model's work done (up to a few rounds)
    Json settle(EntityId me, EntityId them) {
        Json j;
        for (int round = 0; round < 6; ++round) {
            pump();
            c2::llmApplyDone(w, t, b);
            j = c2::talkJson(w, t, acts, cat, me, them, "");
            if (b.status().value("pending", 0) == 0) {
                bool waiting = false;
                for (const auto& ln : j["lines"]) waiting |= ln.value("llm_wait", false);
                if (!waiting) break;
            }
        }
        return j;
    }
};

std::string lineKeyOf(const Json& ln, std::map<std::string, int>& ord) {
    const std::string base = std::to_string(ln.value("tick", Tick(0))) + "|" + std::to_string(ln.value("who", kNone)) + "|" +
                             ln.value("text", std::string());   // LR-349: two lines of one speaker in one tick are two lines
    return base + "#" + std::to_string(ord[base]++);
}

} // namespace

int main(int argc, char** argv) {
    const std::string root = fs::path(data::mountDefault(argc > 0 ? argv[0] : "", std::string(LR_SIM_SOURCE_DIR) + "/content"))
                                 .parent_path()
                                 .generic_string();
    std::uint64_t seed = 7;
    int after = 1;   // ticks of the world after each said line (LR-349: the reaction to an act may need more than one)
    std::string lang = "ru", out = "llm_talk", which = "all", model, provider = "anthropic";
    std::string scenFile = std::string(LR_SIM_SOURCE_DIR) + "/tools/llm/talk_scenarios.json";
    bool dry = false;
    for (int i = 1; i < argc; ++i) {
        auto next = [&] { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
        if (!std::strcmp(argv[i], "--seed")) seed = std::stoull(next());
        else if (!std::strcmp(argv[i], "--lang")) lang = next();
        else if (!std::strcmp(argv[i], "--out")) out = next();
        else if (!std::strcmp(argv[i], "--scenario")) which = next();
        else if (!std::strcmp(argv[i], "--scenarios")) scenFile = next();
        else if (!std::strcmp(argv[i], "--model")) model = next();
        else if (!std::strcmp(argv[i], "--provider")) provider = next();
        else if (!std::strcmp(argv[i], "--dry")) dry = true;
        else if (!std::strcmp(argv[i], "--after")) after = std::stoi(next());
        else {
            std::cerr << "unknown argument " << argv[i] << "\n";
            return 2;
        }
    }
    const Content content = Content::load(root + "/content/ai");
    const Loc loc = Loc::load(root + "/content/loc");
    const Json wheel = loadJsonFile(root + "/content/ui/wheel.json");
    const Json scen = loadJsonFile(scenFile);
    const llm::Rules& R = llm::rules(content);
    Json settings = {{"llm_dialogue", true}, {"llm_provider", provider}};
    if (!model.empty()) settings["llm_model"] = model;
    llm::ProviderConfig cfg = c2::llmConfig(R, settings);
    if (dry && cfg.apiKey.empty()) cfg.apiKey = "dry";
    if (const std::string p = cfg.problem(); !p.empty()) {
        std::cerr << "llm config: " << p << (p == "no_key" ? " (set LR_LLM_API_KEY, or run with --dry)" : "") << "\n";
        return 3;
    }
    std::set<std::string> want;
    {
        std::stringstream ss(which);
        for (std::string s; std::getline(ss, s, ',');) want.insert(s);
    }

    std::ofstream md(out + ".md", std::ios::binary), log(out + ".jsonl", std::ios::binary);
    md << "# Живые диалоги: " << cfg.kind << " / " << cfg.model << (dry ? " (dry)" : "") << ", seed " << seed << ", " << lang << "\n\n";
    int totalCalls = 0, totalFails = 0;
    long totalIn = 0, totalOut = 0;
    double totalMs = 0;

    for (const auto& sc : scen.value("scenarios", Json::array())) {
        const std::string id = sc.value("id", std::string());
        if (!want.count("all") && !want.count(id)) continue;
        // a fresh village per talk: the talks do not leak into each other
        Json wcfg = loadJsonFile(root + "/content/sim/test_world.json");
        wcfg["village_plan"] = true;
        World w = makeTestWorld(content, wcfg, sc.value("seed", seed));   // a playthrough may bring its own world
        installAi(w);
        for (Tick k = 0; k < kTicksPerDay / 2; ++k) w.step();   // half a day: the village has a past to talk of
        c2::ViewText t;
        t.loc = &loc;
        t.lang = lang;
        c2::ActCatalog acts = c2::ActCatalog::make(w, wheel);
        c2::TalkCatalog cat = c2::TalkCatalog::make(wheel);
        llm::Broker& b = llm::broker();
        b.clear();
        b.configure(true, cfg);
        Run run{w, t, acts, cat, b, dry, log, id, 0, 0, 0, 0, 0, {}};

        // the player's person: the first adult; the other: by the scenario's npc
        EntityId me = kNone;
        for (auto& [cid, c] : w.characters())
            if (adult(c)) {
                me = cid;
                break;
            }
        std::string why;
        if (me == kNone || !switchControl(w, t.player, me, why)) {
            md << "## " << sc.value("title", id) << "\n\nНет персонажа игрока: " << why << "\n\n";
            continue;
        }
        Character& m = *w.character(me);
        const std::string need = sc.value("npc", std::string("any"));
        EntityId them = kNone;
        for (auto& [cid, c] : w.characters()) {
            if (cid == me || !adult(c) || c.status.family == m.status.family) continue;
            if (need == "any") {
                them = cid;
                break;
            }
            if (need.rfind("skill:", 0) == 0) {   // the best at a skill (LR-349: the smith for the smith's apprentice)
                auto sv = [&](const Character& x) { auto it = x.skills.find(need.substr(6)); return it == x.skills.end() ? 0.0 : it->second; };
                if (sv(c) > 0.0 && (them == kNone || sv(c) > sv(*w.character(them)))) them = cid;
                continue;
            }
            Vec2 p = m.pos;
            p.x += 1.0;
            c.pos = p;
            b.configure(false, cfg);   // looking only: no voicing asked
            const Json j = c2::talkJson(w, t, acts, cat, me, cid, "");
            b.configure(true, cfg);
            if (j.contains(need) && j[need].is_array() && !j[need].empty()) {
                them = cid;
                break;
            }
        }
        md << "## " << sc.value("title", id) << " (`" << id << "`)\n\n";
        if (sc.contains("archetype"))   // who plays: the lines are written in this voice (LR-349)
            md << "Архетип игрока: **" << sc["archetype"].value("name", std::string()) << "** (" << sc["archetype"].value("style", std::string())
               << "), мир seed " << sc.value("seed", seed) << "\n\n";
        if (them == kNone) {   // nobody offers it now: the words go to anyone, the model may still read them right
            md << "_Сейчас никто в деревне не предлагает `" << need << "`: говорим с первым встречным._\n\n";
            for (auto& [cid, c] : w.characters())
                if (cid != me && adult(c) && c.status.family != m.status.family) {
                    them = cid;
                    break;
                }
            if (them == kNone) continue;
        }
        b.clear();
        {
            Vec2 p = m.pos;
            p.x += 1.0;
            w.character(them)->pos = p;
        }
        b.configure(false, cfg);
        run.learnNames(c2::talkJson(w, t, acts, cat, me, them, ""));
        b.configure(true, cfg);
        md << "Игрок: **" << run.nameOf(me) << "**, собеседник: **" << run.nameOf(them) << "**";
        // the circle: more people join the talk
        const int group = sc.value("group", 0);
        if (group > 0) {
            if (formCircle(w, m, *w.character(them))) {
                int joined = 0;
                for (auto& [cid, c] : w.characters()) {
                    if (joined >= group) break;
                    if (cid == me || cid == them || !adult(c)) continue;
                    Vec2 p = m.pos;
                    p.y += 1.0 + joined;
                    c.pos = p;
                    if (joinCircle(w, c, m.ai.circle.host, "invited")) {
                        md << ", " << run.nameOf(cid);
                        ++joined;
                    }
                }
                if (!joined) md << " (никто не присоединился к кругу)";
            } else md << " (круг не собрался)";
        }
        md << "\n\n";

        std::set<std::string> shown;
        auto show = [&](const Json& j) {
            run.learnNames(j);
            std::map<std::string, int> ord;
            for (const auto& ln : j.value("lines", Json::array())) {
                const std::string k = lineKeyOf(ln, ord);
                if (ln.value("llm_wait", false) || shown.count(k)) continue;
                shown.insert(k);
                if (ln.value("sys", false)) {
                    md << "- _" << ln.value("text", std::string()) << "_\n";
                    continue;
                }
                const EntityId who = ln.value("who", kNone);
                std::string tag = who == me ? (ln.value("free", false) ? " [свои слова]" : " [заготовка]") : (ln.value("llm", false) ? "" : " [шаблон]");
                std::string to;
                if (ln.contains("to_name")) to = " → " + ln["to_name"].get<std::string>();
                md << "- **" << run.nameOf(who) << "**" << to << tag << ": " << ln.value("text", std::string()) << "\n";
            }
        };
        show(run.settle(me, them));
        // LR-349: what the talk changed in the world: their view of the player, the player's marriage
        static const char* kAxes[] = {"trust", "affinity", "respect", "fear", "enmity", "debt"};
        auto relOf = [&] {
            std::map<std::string, double> r;
            const Character* o = w.character(them);
            auto it = o ? o->relations.find(me) : decltype(o->relations.end()){};
            for (const char* a : kAxes) r[a] = o && it != o->relations.end() ? it->second.get(a) : 0.0;
            return r;
        };
        const auto relBefore = relOf();
        const EntityId spouseBefore = m.status.spouse;
        for (const auto& st : sc.value("steps", Json::array())) {
            if (st.contains("wait")) {
                for (int k = 0; k < st["wait"].get<int>(); ++k) w.step();
                show(run.settle(me, them));
                continue;
            }
            if (st.contains("act")) {
                Command c;
                c.source = "player:" + std::to_string(t.player);
                c.type = "perform";
                c.args = {{"id", me}, {"interaction", st["act"]}, {"target", them}, {"player", t.player}};
                const Command r = w.applyNow(c);
                md << "- _кнопка " << st["act"].get<std::string>() << ": " << (r.result.empty() ? "ok" : r.result) << "_\n";
                show(run.settle(me, them));
                continue;
            }
            const std::string words = st.value("say", std::string());
            const Json opts = c2::freeOptionsFor(w, t, acts, cat, me, them);
            const std::string sayWhy = c2::llmSayFree(w, t, b, me, them, words, opts);
            if (!sayWhy.empty()) {
                md << "- _не сказано: " << sayWhy << "_\n";
                continue;
            }
            run.pump();
            c2::llmApplyDone(w, t, b);
            const Json fr = b.free(me, them);
            for (int k = 0; k < std::max(1, sc.value("after", after)); ++k) w.step();   // the sim's answer to what was done
            show(run.settle(me, them));
            std::string res = fr.value("result", fr.value("status", std::string("?")));
            std::string what;
            if (fr.contains("topic")) {
                const int ti = std::stoi(fr["topic"].get<std::string>());
                for (const auto& tp : opts.value("topics", Json::array()))
                    if (tp.value("i", -1) == ti) what = tp.value("label", std::string());
            }
            if (fr.contains("act")) what = fr["act"].get<std::string>();
            if (fr.contains("offer")) {
                const int k = std::stoi(fr["offer"].get<std::string>());
                for (const auto& x : opts.value("offers", Json::array()))
                    if (x.value("k", -1) == k) what = x.value("text", x.value("name", std::string()));
            }
            md << "  - _ИИ понял как: " << res << (what.empty() ? "" : " (" + what + ")") << "; было на выбор: " << opts.value("topics", Json::array()).size()
               << " тем, " << opts.value("acts", Json::array()).size() << " действий, " << opts.value("offers", Json::array()).size()
               << " предложений" << (fr.contains("error") ? "; ошибка " + fr["error"].get<std::string>() : "") << "_\n";
        }
        {
            const auto relAfter = relOf();
            md << "\n_итог для мира: отношение собеседника к игроку";
            for (const char* a : kAxes) {
                const double d = relAfter.at(a) - relBefore.at(a);
                if (std::abs(d) >= 0.005) {
                    char buf[48];
                    std::snprintf(buf, sizeof buf, " %s %+.2f", a, d);
                    md << buf;
                }
            }
            if (w.character(me) && w.character(me)->status.spouse != spouseBefore)
                md << "; супруг игрока теперь: " << run.nameOf(w.character(me)->status.spouse);
            md << "_\n";
        }
        md << "\n_вызовов " << run.calls << ", ошибок " << run.fails << ", ≈" << (run.calls ? int(run.ms / run.calls) : 0) << " мс на вызов, токены "
           << run.inTok << "/" << run.outTok << "_\n\n";
        totalCalls += run.calls;
        totalFails += run.fails;
        totalIn += run.inTok;
        totalOut += run.outTok;
        totalMs += run.ms;
        b.configure(false, cfg);
        b.clear();
    }
    md << "**Итого:** вызовов " << totalCalls << ", ошибок " << totalFails << ", ≈" << (totalCalls ? int(totalMs / totalCalls) : 0)
       << " мс на вызов, токены вход/выход " << totalIn << "/" << totalOut << "\n";
    std::cout << totalCalls << " calls, " << totalFails << " failed -> " << out << ".md, " << out << ".jsonl\n";
    return totalFails && totalFails == totalCalls ? 1 : 0;
}
