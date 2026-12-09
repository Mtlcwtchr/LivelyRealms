// LR-205: the settings window (main menu "Настройки", in the game Esc -> menu). Each row a name
// on the left and its choice on the right (segments of buttons, a slider for the scale); a change
// applies at once and is saved by the window (Ctx::setSetting -> lr_settings.json in the user's
// folder). The keys' list at the bottom is read-only (the rail's letters from hud_v2.json too).
#include <chrono>
#include <cmath>

#include "native/ctx2d.hpp"

namespace game2d {

namespace {

struct Choice {
    std::string label;
    Json value;
};

} // namespace

void openSettings(Ctx& c, Screens& s) {
    auto w = std::make_unique<Win>();
    w->id = "settings";
    w->title = c.L("ui2d.set.title");
    w->tabs = {{"game", c.L("ui2d.set.tab.game")}, {"keys", c.L("ui2d.set.tab.keys")}};
    w->tab = "game";
    w->width = 0.46f;
    w->height = 0.78f;
    w->autoFit = true;
    w->render = [](Ctx& c, Win& w, const ui::Rect& body) {
        const float U = c.u();
        ui::Ui& g = c.gui();
        const Json S = c.settings();
        const float rowH = std::round(30 * U), gap = std::round(6 * U), labW = std::round(body.w * 0.38f);
        const ui::Rect in = g.beginScroll(ui::widgetId("set.scroll"), body);
        float y = in.y;
        int wid = 0;
        auto section = [&](const std::string& k) {
            if (y > in.y) y += 8 * U;
            c.text(in.x, y, c.L("ui2d.set.sec." + k), pal::acc, 13 * U);
            y += c.textH(13 * U) + 4 * U;
            c.fill(in.x, y, in.w, std::max(1.0f, std::round(U)), pal::fd);
            y += 6 * U;
        };
        // a row of segments: the one whose value is the setting's is lit
        auto choice = [&](const std::string& key, const std::vector<Choice>& opts) {
            const std::string name = c.L("ui2d.set." + key);
            const std::string hint = c.L("ui2d.set." + key + ".hint");
            c.text(in.x, y + (rowH - c.textH(13 * U)) / 2, c.fit(name, labW - 8 * U, 13 * U), pal::text, 13 * U);
            const float x0 = in.x + labW, cw = in.w - labW;
            const int n = int(opts.size());
            const float bw = std::floor((cw - gap * float(n - 1)) / float(std::max(1, n)));
            for (int i = 0; i < n; ++i) {
                const ui::Rect r{x0 + float(i) * (bw + gap), y, bw, rowH};
                const bool on = S.contains(key) && S[key] == opts[std::size_t(i)].value;
                c.layoutHit(r);
                if (g.toggle(ui::widgetId("set.opt", wid++), r, c.fit(opts[std::size_t(i)].label, bw - 8 * U, 13 * U), on) && !on)
                    c.setSetting(key, opts[std::size_t(i)].value);
            }
            y += rowH;
            // the hint under the row, wrapped (never clipped)
            if (hint != "ui2d.set." + key + ".hint" && !hint.empty())
                for (const auto& line : c.wrap(hint, in.w - labW, 11 * U)) {
                    c.text(in.x + labW, y + 2 * U, line, pal::dim, 11 * U);
                    y += c.textH(11 * U) + 2 * U;
                }
            y += gap;
        };
        auto onOff = [&](const std::string& key) { choice(key, {{c.L("ui2d.set.off"), false}, {c.L("ui2d.set.on"), true}}); };
        if (w.tab == "game") {
            section("screen");
            onOff("fullscreen");
            {
                const std::string name = c.L("ui2d.set.ui_scale");
                c.text(in.x, y + (rowH - c.textH(13 * U)) / 2, c.fit(name, labW - 8 * U, 13 * U), pal::text, 13 * U);
                float v = float(jnum(S, "ui_scale", 1.0));
                const float sw = in.w - labW - 64 * U;
                const ui::Rect r{in.x + labW, y + (rowH - 18 * U) / 2, sw, 18 * U};
                c.layoutHit({r.x, y, r.w, rowH});
                if (g.slider(ui::widgetId("set.scale"), r, v, 0.7f, 1.5f)) w.data["scale"] = std::round(v * 20.0f) / 20.0f;
                const std::string pct = std::to_string(int(std::lround((w.data.contains("scale") ? w.data["scale"].get<double>() : v) * 100))) + "%";
                c.text(r.right() + 10 * U, y + (rowH - c.textH(13 * U)) / 2, pct, pal::text, 13 * U);
                // applied when the slider is let go (the whole interface resizes with it)
                if (w.data.contains("scale") && !c.input().down) {
                    c.setSetting("ui_scale", w.data["scale"]);
                    w.data.erase("scale");
                }
                y += rowH + gap;
            }
            section("ui");
            onOff("tips");
            {
                std::vector<Choice> th = {{c.L("ui2d.set.theme.auto"), ""}};
                for (const char* t : {"hellenic", "egyptian", "assyrian", "steppe", "northern", "forest"})
                    th.push_back({c.L(std::string("ui2d.set.theme.") + t), t});
                // two rows of four: the names stay whole
                const std::vector<Choice> a(th.begin(), th.begin() + 4), b(th.begin() + 4, th.end());
                choice("theme", a);
                y -= gap + 2 * U;
                choice("theme", b);
            }
            section("world");
            onOff("view3d");
            choice("roofs", {{c.L("ui2d.set.roofs.auto"), "auto"}, {c.L("ui2d.set.roofs.all"), "all"}, {c.L("ui2d.set.roofs.none"), "none"}});
            onOff("follow");
            onOff("hide_nudity");
            // LR-298: the talk's language model, off by default; a third-party provider wants its URL, model and key
            section("llm");
            onOff("llm_dialogue");
            choice("llm_provider", {{c.L("ui2d.set.llm_provider.local"), "local"}, {c.L("ui2d.set.llm_provider.openai"), "openai"},
                                    {c.L("ui2d.set.llm_provider.anthropic"), "anthropic"}});
            if (S.value("llm_provider", std::string("local")) != "local") {
                auto field = [&](const std::string& key, std::size_t maxBytes) {
                    c.text(in.x, y + (rowH - c.textH(13 * U)) / 2, c.fit(c.L("ui2d.set." + key), labW - 8 * U, 13 * U), pal::text, 13 * U);
                    const ui::Rect r{in.x + labW, y, in.w - labW, rowH};
                    c.layoutHit(r);
                    std::string v = w.data.contains(key) ? w.data[key].get<std::string>() : S.value(key, std::string());
                    if (g.textField(ui::widgetId("set.field", wid++), r, v, c.L("ui2d.set." + key + ".hint"), maxBytes)) w.data[key] = v;
                    else if (w.data.contains(key)) {
                        c.setSetting(key, w.data[key]);   // given back (Enter, a click elsewhere): saved
                        w.data.erase(key);
                    }
                    y += rowH + gap;
                };
                field("llm_url", 200);
                field("llm_model", 120);
                field("llm_key", 300);
            }
            {
                // what the world says of the model now (pending, failures, why it cannot run)
                // asked once a second, not every frame (the call waits for the world)
                static Json st;
                static auto at = std::chrono::steady_clock::time_point{};
                if (std::chrono::steady_clock::now() - at > std::chrono::seconds(1)) {
                    st = c.get("/api/llm");
                    at = std::chrono::steady_clock::now();
                }
                std::string line;
                if (st.is_object()) {
                    const std::string problem = st.value("problem", std::string());
                    line = !st.value("enabled", false) ? c.L("ui2d.set.llm_state.off")
                         : !problem.empty()           ? c.L("ui2d.set.llm_state.problem." + problem)
                         : c.L("ui2d.set.llm_state.on", {{"ok", std::to_string(st.value("ok", 0))}, {"fail", std::to_string(st.value("fail", 0))}});
                    if (const std::string e = st.value("last_error", std::string()); !e.empty() && st.value("enabled", false)) line += " · " + e;
                }
                for (const auto& l : c.wrap(line, in.w - labW, 11 * U)) {
                    c.text(in.x + labW, y + 2 * U, l, pal::dim, 11 * U);
                    y += c.textH(11 * U) + 2 * U;
                }
                y += gap;
            }
        } else {
            // the keys: what each does (the same letters as in the game)
            static const std::vector<std::pair<const char*, const char*>> keys = {
                {"ЛКМ", "walk"},      {"ПКМ", "menu"},     {"Esc", "esc"},        {"1–8", "bar"},     {"T", "talk"},     {"C", "sheet"},
                {"R", "dynasty"},     {"V", "settle"},     {"O", "colony"},       {"B", "build"},     {"U", "workshop"}, {"M", "map"},
                {"N", "culture"},     {"J", "chronicle"},  {"X", "cancel"},       {"F", "follow"},    {"Y", "roofs"},    {"F4", "view3d"},
                {"Space", "pause"},   {"− / +", "speed"},  {"Z", "zoom"},         {", / .", "turn"},  {"F11", "fullscreen"}};
            for (const auto& [k, what] : keys) {
                const float kw = 70 * U;
                c.fill(in.x, y + 2 * U, kw, rowH - 4 * U, pal::panel2);
                c.textC(in.x + kw / 2, y + (rowH - c.textH(13 * U)) / 2, k, pal::acc, 13 * U);
                const auto rows = c.wrap(c.L(std::string("ui2d.set.key.") + what), in.w - kw - 12 * U, 13 * U);
                float ty = y + (rowH - c.textH(13 * U)) / 2;
                for (const auto& r : rows) {
                    c.text(in.x + kw + 12 * U, ty, r, pal::text, 13 * U);
                    ty += c.textH(13 * U) + 2 * U;
                }
                y = std::max(y + rowH, ty) + 2 * U;
            }
        }
        g.endScroll(y);
    };
    s.push(std::move(w));
}

} // namespace game2d
