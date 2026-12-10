// The windows over the 2D map (see ctx2d.hpp): the stack, the frame, Esc, the
// pause the menus hold, the column's screen buttons.
#include "native/ctx2d.hpp"

#include <algorithm>

#include "native/pixels2d.hpp"

namespace game2d {

namespace pal {
ui::Colour hex(const char* h, float a) {
    const Rgba c = parseHex(h);
    return ui::Colour::rgb(int(c >> 16 & 0xff), int(c >> 8 & 0xff), int(c & 0xff), a);
}
ui::Colour walnut = hex("#3a2416"), walnutD = hex("#24160c"), bronze = hex("#b08a4a"), bronzeL = hex("#e0c080"),
                 leather = hex("#4a2e1c"), leatherD = hex("#2e1c10"), parch = hex("#e8d8b0"), parchD = hex("#c8b488"),
                 ink = hex("#3a2414"), gold = hex("#e8c060"), text = hex("#efe2c4"), dim = hex("#b8a07a"), bad = hex("#b83a28"),
                 mid = hex("#c89a30"), good = hex("#5a9a3a"), player = hex("#c03028"), out = hex("#1a1410");
ui::Colour panel = walnut, panel2 = leather, fd = out, fl = bronze, acc = gold, acc2 = bronzeL, onAcc = ink, warn = mid,
           magic = hex("#9fc7e8");
ui::Colour tone(double v) { return v < 0.3 ? bad : v < 0.6 ? mid : good; }
} // namespace pal

std::string jstr(const Json& j, const char* k) {
    if (!j.is_object()) return "";
    const auto it = j.find(k);
    if (it == j.end()) return "";
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer()) return std::to_string(it->get<long long>());
    return "";
}
double jnum(const Json& j, const char* k, double d) {
    if (!j.is_object()) return d;
    const auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<double>() : d;
}
bool jflag(const Json& j, const char* k) {
    if (!j.is_object()) return false;
    const auto it = j.find(k);
    return it != j.end() && ((it->is_boolean() && it->get<bool>()) || (it->is_number() && it->get<double>() != 0));
}
long long jid(const Json& j, const char* k) {
    if (!j.is_object()) return -1;
    const auto it = j.find(k);
    return it != j.end() && it->is_number() ? it->get<long long>() : -1;
}
const Json& jarr(const Json& j, const char* k) {
    static const Json empty = Json::array();
    if (!j.is_object()) return empty;
    const auto it = j.find(k);
    return it != j.end() && it->is_array() ? *it : empty;
}

struct Screens::Views {};

Screens::Screens(Ctx& c) : c_(c), v_(std::make_unique<Views>()) {}
Screens::~Screens() = default;

namespace {
bool holdsPause(const std::string& id) { return id == "menu" || id == "new" || id == "lineage" || id == "worldset" || id == "pick" || id == "saves" || id == "create"; }
} // namespace

void Screens::hold() {
    if (holding_) return;
    holding_ = true;
    heldPause_ = c_.isPaused();
    if (!heldPause_) c_.menuPause(true);   // LR-160: not with others in the game
}

void Screens::releaseIfNone() {
    if (!holding_) return;
    for (const auto& w : stack_)
        if (holdsPause(w->id) && !w->closing) return;
    holding_ = false;
    if (!heldPause_) c_.menuPause(false);
}

Win& Screens::push(std::unique_ptr<Win> w) {
    for (auto it = stack_.begin(); it != stack_.end(); ++it)
        if ((*it)->id == w->id) {
            // the same window again: its new state, raised
            stack_.erase(it);
            break;
        }
    if (holdsPause(w->id)) hold();
    stack_.push_back(std::move(w));
    return *stack_.back();
}

bool Screens::isOpen(const std::string& id) const {
    return std::any_of(stack_.begin(), stack_.end(), [&](const auto& w) { return w->id == id && !w->closing; });
}

void Screens::close(const std::string& id) {
    for (auto& w : stack_)
        if (w->id == id) w->closing = true;
}

void Screens::closeTop() {
    for (auto it = stack_.rbegin(); it != stack_.rend(); ++it)
        if (!(*it)->closing) {
            (*it)->closing = true;
            return;
        }
}

void Screens::closeAll() {
    for (auto& w : stack_) w->closing = true;
}

void Screens::open(const std::string& id, const Json& args) {
    if (id == "menu" || id == "new" || id == "lineage" || id == "worldset" || id == "pick" || id == "saves" || id == "net") openMenu(c_, *this, id, args);
    else if (id == "create") openCreate(c_, *this, args.is_string() ? args.get<std::string>() : std::string());
    else if (id == "chronicle") openChronicle(c_, *this);
    else if (id == "settings") openSettings(c_, *this);   // LR-205
    else if (id == "workshop") openWorkshop(c_, *this);
    else if (id == "build") openBuild(c_, *this);
    else if (id == "colony") openColony(c_, *this);
    else if (id == "settle") openSettle(c_, *this);   // LR-186: the settlement window (V)
    else if (id == "dynasty") openDynasty(c_, *this);
    else if (id == "duties") openDuties(c_, *this);   // LR-325: the duties journal (L)
    else if (id == "death") openDeath(c_, *this, args.is_number() ? args.get<long long>() : -1);   // LR-188
    else if (id == "map") openWorldMap(c_, *this);
    else if (id == "culture") openCulture(c_, *this, args.is_number() ? args.get<long long>() : -1);
    else if (id == "inspect") openInspect(c_, *this, args.is_number() ? args.get<long long>() : c_.selected());
    else if (id == "sheet") openSheet(c_, *this, args.is_number() ? args.get<long long>() : -1);
    else if (id == "talk" || id == "trade") openTalk(c_, *this, args.is_number() ? args.get<long long>() : c_.selected(), id == "trade");
    else c_.toast(c_.L("ui2d.soon", {{"what", c_.L("ui2d.screen." + id)}}));
}

void Screens::openScreen(const std::string& id) {
    if (isOpen(id)) {
        close(id);
        return;
    }
    open(id);
}

std::vector<std::pair<std::string, std::string>> Screens::columnScreens() const {
    // LR-177: R the kin (Y now the roofs), N the culture and U the workshop (V and K are the rail's)
    return {{"sheet", "C"}, {"dynasty", "R"}, {"colony", "O"}, {"build", "B"}, {"map", "M"}, {"culture", "N"}, {"workshop", "U"}, {"chronicle", "J"}, {"menu", "Esc"}};
}

void Screens::start() { open("menu"); }

bool Screens::key(SDL_Scancode sc, SDL_Keymod mod) {
    if (mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI)) return false;
    if (sc == SDL_SCANCODE_ESCAPE) {
        // LR-247: a window may take Esc itself first (the talk's wheel steps back)
        if (Win* t = top(); t && t->onKey && t->onKey(c_, *t, sc)) return true;
        if (any()) {
            closeTop();
            return true;
        }
        if (buildKey(c_, *this, sc)) return true;
        if (c_.selected() >= 0 && c_.selected() != c_.meId()) return false;   // the first Esc lets go of someone else
        open("menu");
        return true;
    }
    if (Win* t = top(); t && t->onKey && t->onKey(c_, *t, sc)) return true;
    if (!any() && buildKey(c_, *this, sc)) return true;
    if (sc == SDL_SCANCODE_T && !any()) {   // talk to the selected one
        open("talk");
        return true;
    }
    for (const auto& [id, k] : columnScreens())
        if (k.size() == 1 && sc == SDL_Scancode(SDL_SCANCODE_A + (k[0] - 'A'))) {   // by place, any layout
            openScreen(id);
            return true;
        }
    return any();   // a window up: the map's keys wait
}

void Screens::polled() {
    for (auto& w : stack_)
        if (w->onPoll && !w->closing) w->onPoll(c_, *w);
}

bool Screens::mapInput(double wx, double wy, const ui::Input& in, bool overUi) {
    return !any() && buildMapInput(c_, *this, wx, wy, in, overUi);
}
void Screens::drawWorld() { buildDrawWorld(c_, *this); }
void Screens::personButtons(long long, std::vector<std::pair<std::string, std::function<void()>>>&) {}

void Screens::draw() {
    if (!later_.empty() && ++laterFrames_ >= 2) {
        auto jobs = std::move(later_);
        later_.clear();
        laterFrames_ = 0;
        for (auto& f : jobs) f();
    }
    // closed windows leave, their onClose told
    for (std::size_t i = 0; i < stack_.size();) {
        if (stack_[i]->closing) {
            std::unique_ptr<Win> w = std::move(stack_[i]);
            stack_.erase(stack_.begin() + std::ptrdiff_t(i));
            if (w->onClose) w->onClose(c_, *w);
            releaseIfNone();
        } else ++i;
    }
    if (stack_.empty()) {
        buildPanel(c_, *this);
        return;
    }
    ui::Ui& g = c_.gui();
    ui::Input& in = c_.input();
    const float U = c_.u(), W = c_.screenW(), H = c_.screenH();
    Win& w = *stack_.back();
    if (w.bare) {   // LR-188: a whole screen of its own
        g.claim({0, 0, W, H});
        c_.layoutScope(w.id + (w.tab.empty() ? "" : "/" + w.tab), {0, 0, W, H});   // LR-197
        if (w.render) w.render(c_, w, {0, 0, W, H});
        c_.layoutScope("", {});
        ++w.frames;
        return;
    }
    // the darkened map; a click on it closes the window
    if (w.dim) c_.fill(0, 0, W, H, ui::Colour(0, 0, 0, 0.45f));
    // LR-177: the theme's ornament strip across the top of the frame, the head under it
    const lr::client2d::Theme2d& th = c_.theme();
    const float ornK = std::max(1.0f, std::round(float(th.ornamentScale) * U));
    // LR-193: a theme with a drawn frame: its band is the ornament, the content starts inside it
    const float fin = c_.frameIn({0, 0, W, H});
    const bool art = fin > float(th.border) * U + 0.5f;
    const float orn = art ? fin - 6 * U : th.ornamentH() > 0 ? float(th.ornamentH()) * ornK + 6 * U : 0;
    const float divH = art ? c_.artH("divider") : 0;   // the drawn line under the head, half of it below
    const float pad = art ? fin + 6 * U : 12 * U, headH = 40 * U + orn + divH / 2;
    const float fw = w.place.w > 0 ? std::round(w.place.w * U) : std::min(W - 40 * U, w.wantW > 0 ? w.wantW : std::max(420 * U, W * w.width));
    const float fullH = std::min(H - 40 * U, std::max(300 * U, H * w.height));
    const float fh = std::min(H - 40 * U, w.fitH > 0 ? std::max(160 * U, w.fitH + headH + 10 * U + pad) : fullH);
    // a fitted window keeps its top where the full one has it: tabs do not jump as it hugs
    const float top = w.autoFit && w.place.w <= 0 ? std::round((H - fullH) / 2) : std::round((H - fh) / 2);
    ui::Rect box{std::round((W - fw) / 2), top, std::round(fw), std::round(fh)};
    // LR-177: a design place; h < 0: its bottom at y, as tall as the content
    if (w.place.w > 0 && w.place.h < 0) box = {std::round(w.place.x * U), std::round(w.place.y * U - fh), std::round(w.place.w * U), std::round(fh)};
    else if (w.place.w > 0) box = {std::round(w.place.x * U), std::round(w.place.y * U), std::round(w.place.w * U), std::round(w.place.h * U)};
    // LR-187: a design place on a screen smaller than 1920x1080 times the scale (a display scale
    // of 125% on a 1080p screen): the window shrinks to the screen and stands in its middle
    if (w.place.w > 0 && (box.right() > W || box.bottom() > H)) {
        box.w = std::min(box.w, W - 2 * std::round(4 * U));
        box.h = std::min(box.h, H - 2 * std::round(4 * U));
        box.x = std::round((W - box.w) / 2);
        box.y = std::round((H - box.h) / 2);
    }
    const bool outside = in.pressed && !box.contains(in.mouseX, in.mouseY);
    g.claim({0, 0, W, H});
    c_.carved(box);
    if (orn > 0 && !art) {
        const float inset = float(th.border) * U + 6 * U;
        c_.ornament(box.x + inset, box.y + inset, box.w - 2 * inset);
    }
    const float hy = box.y + orn;
    // the head: title (the theme's heading face), tabs, close; LR-193: the title on the theme's
    // banner across the top of the frame
    float tx = box.x + pad;
    const float bh = c_.artH("banner");
    if (art && bh > 0 && !w.title.empty()) {
        const float tw = c_.headW(w.title, 24 * U), bw = std::min(box.w - 2 * fin, tw + 2.6f * bh);
        const ui::Rect br{std::round(box.x + (box.w - bw) / 2), std::round(box.y + fin / 2 - bh / 2), std::round(bw), bh};
        c_.artPlate("banner", br);
        c_.head(br.x + (br.w - tw) / 2, br.y + (br.h - c_.textH(24 * U)) / 2 + 2 * U, w.title, c_.artInk("banner", pal::text), 24 * U);
    } else {
        c_.head(box.x + pad, hy + 8 * U, w.title, pal::text, 24 * U);
        tx += c_.headW(w.title, 24 * U) + 20 * U;
    }
    int ti = 0;
    for (const auto& [id, label] : w.tabs) {
        const float tw = c_.textW(label, 14 * U) + 24 * U;
        if (g.toggle(ui::widgetId("win.tab", ti++), {tx, hy + 8 * U, tw, 28 * U}, label, w.tab == id)) w.tab = id;
        tx += tw + 4 * U;
    }
    const float cw = art && c_.artW("close") > 0 ? c_.artW("close") : 30 * U, chh = art && c_.artH("close") > 0 ? c_.artH("close") : 28 * U;
    // LR-193: the drawn close sits on the frame's top band, left of the corner
    const float cornerW = art ? c_.frameIn(box) * 1.4f : 0;
    const ui::Rect closeR = art && c_.artW("close") > 0
        ? ui::Rect{std::round(box.right() - cornerW - cw - 6 * U), std::round(box.y + fin / 2 - chh / 2), cw, chh}
        : ui::Rect{box.right() - pad - cw, hy + 8 * U, cw, chh};
    if (g.button(ui::widgetId("win.close"), closeR, "X")) w.closing = true;
    if (art) c_.artPlate("close", closeR);
    const float dh = c_.artH("divider");
    if (!(art && dh > 0 && c_.artPlate("divider", {box.x + pad, std::round(box.y + headH - dh), box.w - 2 * pad, dh})))
        c_.fill(box.x + pad, box.y + headH + 2 * U, box.w - 2 * pad, std::max(1.0f, U), pal::bronze);
    const ui::Rect body{box.x + pad, box.y + headH + 10 * U, box.w - 2 * pad, box.h - headH - 10 * U - pad};
    // LR-197: the window's content lies inside its frame's band
    const float lin = c_.frameIn(box);
    c_.layoutScope(w.id + (w.tab.empty() ? "" : "/" + w.tab), {box.x + lin, box.y + lin, box.w - 2 * lin, box.h - 2 * lin});
    if (w.autoFit) {
        // laid out at the full height, measured by how far down it drew
        const ui::Rect full{body.x, body.y, body.w, fullH - headH - 10 * U - pad};
        float ink = body.y;
        g.inkTo(&ink);
        if (w.render) w.render(c_, w, full);
        g.inkTo(nullptr);
        w.fitH = std::ceil(ink - body.y + 8 * U);
    } else if (w.render) w.render(c_, w, body);
    c_.layoutScope("", {});
    if (outside && w.frames > 0) w.closing = true;   // not the click that opened it
    ++w.frames;
}

} // namespace game2d
