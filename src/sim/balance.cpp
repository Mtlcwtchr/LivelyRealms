// LR-237: the balance harness (see balance.hpp).

#include "sim/balance.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

#include "sim/ai.hpp"

namespace lr::sim {

namespace {

// What each metric means, for the report (and the targets file's readers).
const std::map<std::string, std::string>& metricDocs() {
    static const std::map<std::string, std::string> d = {
        {"alive_share", "доля живых людей в конце от числа в начале"},
        {"starved", "умерло от голода"},
        {"hungry_share", "средняя доля людей с голодом < 0.3 по дням"},
        {"food_days_min", "наименьший запас еды в кладовых, дней на живых"},
        {"food_days_avg", "средний запас еды в кладовых, дней"},
        {"food_days_end", "запас еды в конце прогона, дней"},
        {"planted_share", "доля полос хлебного поля, засеянных за окно сева (среднее по годам)"},
        {"prayers_per_capita_day", "молитв (у святилища и про себя) на человека в день"},
        {"crafts_per_capita_day", "изготовлений вещей (craft:*) на человека в день"},
        {"long_aborts_per_capita_day", "брошенных недоделанными долгих работ (≥ 12 тиков) на человека в день"},
        {"lost_work_share", "доля времени долгих работ, выброшенного при срыве (keep_progress его не теряет)"},
        {"tavern_sales_per_day", "LR-322: продаж еды и питья (ремесло tavernkeeper) за день на прогон"},
        {"outings_per_capita_day", "LR-322: выходов в люди (корчма, в гости, симпосий, пир) на человека в день"},
        {"tavern_outings_per_day", "LR-322: выходов к продавцу еды и питья (корчма) за день; tavern_none — выбрали, но некуда (никого не знают / нечего купить)"},
        {"tavern_none_per_day", "LR-322: выбрали корчму, но некуда идти, за день"},
        {"guests_served_per_day", "LR-322: угощений гостей и путников за день"},
        {"hospitality_breaches", "LR-322: нарушений гостеприимства за прогон"},
        {"step_ms_avg", "средний шаг сима на день, мс на тик"},
        {"step_ms_max_day", "худший день, мс на тик"},
    };
    return d;
}

bool isStapleField(const World& w, const WorldObject& o) {
    auto d = w.content().objects.find(o.type);
    return d != w.content().objects.end() && d->second.hasCrop && d->second.crop.staple && d->second.settlement &&
           o.ownerFamily != kNone;
}

long stockOf(const WorldObject& o, const char* k) {
    auto it = o.stock.find(k);
    return it == o.stock.end() ? 0 : it->second;
}

bool inWindowDoy(int doy, int from, int to) {
    return from <= to ? (doy >= from && doy <= to) : (doy >= from || doy <= to);
}

double quantile(std::vector<double> v, double q) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const double pos = q * double(v.size() - 1);
    const std::size_t i = std::size_t(std::floor(pos));
    const double f = pos - double(i);
    return i + 1 < v.size() ? v[i] * (1.0 - f) + v[i + 1] * f : v[i];
}

std::string num(double v) {
    char b[32];
    std::snprintf(b, sizeof b, std::fabs(v) >= 100 ? "%.0f" : "%.2f", v);
    return b;
}

} // namespace

double storeFoodDays(const World& w) {
    const Content& ct = w.content();
    const NeedDef* hn = ct.need("hunger");
    const double perDay = hn ? hn->decayPerDay : 0.55;
    int alive = 0;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) ++alive;
    double store = 0.0;
    for (const auto& [fid, f] : w.families()) {
        const WorldObject* h = w.object(f.storage);
        if (!h) continue;
        for (const auto& [item, n] : h->stock) {
            auto d = ct.items.find(item);
            if (d != ct.items.end()) store += d->second.nutrition * n;
        }
    }
    return store / (std::max(1, alive) * perDay);
}

void BalanceProbe::begin(const World& w) {
    tally0_ = interactionTally();
    alive0_ = 0;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) ++alive0_;
}

void BalanceProbe::day(const World& w, double stepMs) {
    ++days_;
    int alive = 0, hungry = 0;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal() || !c.body.alive) continue;
        ++alive;
        if (c.need("hunger") < 0.3) ++hungry;
    }
    aliveDays_ += alive;
    hungryDays_ += alive ? double(hungry) / alive : 0.0;
    const double food = storeFoodDays(w);
    foodMin_ = std::min(foodMin_, food);
    foodSum_ += food;
    foodLast_ = food;
    stepMsSum_ += stepMs;
    stepMsMax_ = std::max(stepMsMax_, stepMs);
    // The sowing window: the share of strips sown, the best of the window (the
    // window's last day counts; tilled ground not sown goes back to weeds after it).
    long strips = 0, sown = 0;
    bool window = false;
    const int doy = (w.startDay() + w.day()) % kDaysPerYear;
    for (const auto& [oid, o] : w.objects()) {
        if (!isStapleField(w, o)) continue;
        const CropDef& cd = w.content().objects.at(o.type).crop;
        strips += stockOf(o, "strips");
        sown += stockOf(o, "sown");
        window = window || inWindowDoy(doy, cd.sowFrom, cd.sowTo);
    }
    if (window && strips > 0) {
        const int year = (w.startDay() + w.day()) / kDaysPerYear;
        double& best = plantedByYear_[year];
        best = std::max(best, double(sown) / double(strips));
    }
}

BalanceRun BalanceProbe::finish(const World& w) const {
    BalanceRun r;
    r.seed = w.seed();
    r.days = days_;
    for (const auto& [id, c] : w.characters()) {
        if (c.isAnimal() || c.body.alive) continue;
        ++r.deaths[c.body.causeOfDeath.empty() ? "?" : c.body.causeOfDeath];
    }
    for (const auto& [id, n] : interactionTally()) {
        auto it = tally0_.find(id);
        const long d = n - (it == tally0_.end() ? 0 : it->second);
        if (d > 0) r.acts[id] = d;
    }
    auto act = [&](const std::string& id) {
        auto it = r.acts.find(id);
        return it == r.acts.end() ? 0.0 : double(it->second);
    };
    int aliveEnd = 0;
    for (const auto& [id, c] : w.characters())
        if (!c.isAnimal() && c.body.alive) ++aliveEnd;
    const double pd = std::max(1.0, aliveDays_);
    double crafts = 0.0, aborts = 0.0, lost = 0.0, longDone = 0.0;
    for (const auto& [id, n] : r.acts) {
        if (id.rfind("craft:", 0) == 0) crafts += double(n);
        if (id.rfind("abort:", 0) == 0) aborts += double(n);
        if (id.rfind("lost_ticks:", 0) == 0) lost += double(n);
        if (const InteractionDef* d = w.content().interaction(id); d && d->duration >= 12 && d->fsm == "Work")
            longDone += double(n) * double(d->duration);
    }
    auto& m = r.metrics;
    m["alive_share"] = alive0_ ? double(aliveEnd) / alive0_ : 0.0;
    m["starved"] = r.deaths.count("starvation") ? r.deaths.at("starvation") : 0;
    m["hungry_share"] = days_ ? hungryDays_ / days_ : 0.0;
    m["food_days_min"] = days_ ? foodMin_ : 0.0;
    m["food_days_avg"] = days_ ? foodSum_ / days_ : 0.0;
    m["food_days_end"] = foodLast_;
    if (!plantedByYear_.empty()) {
        double s = 0.0;
        for (const auto& [y, v] : plantedByYear_) s += v;
        m["planted_share"] = s / double(plantedByYear_.size());
    }
    m["prayers_per_capita_day"] = (act("pray_at_shrine") + act("pray_alone")) / pd;
    m["crafts_per_capita_day"] = crafts / pd;
    m["long_aborts_per_capita_day"] = aborts / pd;
    if (longDone + lost > 0) m["lost_work_share"] = lost / (longDone + lost);
    double outings = 0.0;
    for (const auto& [id, n] : r.acts)
        if (id.rfind("outing:", 0) == 0) outings += double(n);
    const double dd = std::max(1, days_);
    m["tavern_sales_per_day"] = act("work_sale:tavernkeeper") / dd;
    m["outings_per_capita_day"] = outings / pd;
    m["tavern_outings_per_day"] = act("outing:tavern") / dd;
    m["tavern_none_per_day"] = act("outing_none:tavern") / dd;
    m["guests_served_per_day"] = act("hospitality:served") / dd;
    m["hospitality_breaches"] = act("hospitality:breach");
    m["step_ms_avg"] = days_ ? stepMsSum_ / days_ : 0.0;
    m["step_ms_max_day"] = stepMsMax_;
    return r;
}

BalanceStat balanceStat(const std::vector<BalanceRun>& runs, const std::string& metric) {
    std::vector<double> v;
    for (const auto& r : runs)
        if (auto it = r.metrics.find(metric); it != r.metrics.end()) v.push_back(it->second);
    BalanceStat s;
    s.n = int(v.size());
    if (v.empty()) return s;
    s.median = quantile(v, 0.5);
    s.lo = *std::min_element(v.begin(), v.end());
    s.hi = *std::max_element(v.begin(), v.end());
    return s;
}

std::vector<BalanceCheck> checkBalance(const std::vector<BalanceRun>& runs, const Json& targets) {
    std::vector<BalanceCheck> out;
    const Json& t = targets.contains("targets") ? targets.at("targets") : targets;
    for (const auto& [metric, b] : t.items()) {
        if (metric.empty() || metric[0] == '_' || !b.is_object()) continue;
        BalanceCheck c;
        c.metric = metric;
        c.agg = b.value("agg", std::string("median"));
        if (b.contains("min")) c.min = b.at("min").get<double>();
        if (b.contains("max")) c.max = b.at("max").get<double>();
        const BalanceStat s = balanceStat(runs, metric);
        if (s.n == 0) {
            c.missing = true;
            out.push_back(c);
            continue;
        }
        // "worst" is the side the bound guards: the lowest for a min, the highest for a max
        if (c.agg == "worst") c.value = b.contains("min") ? s.lo : s.hi;
        else if (c.agg == "best") c.value = b.contains("min") ? s.hi : s.lo;
        else c.value = s.median;
        c.ok = c.value >= c.min - 1e-12 && c.value <= c.max + 1e-12;
        out.push_back(c);
    }
    return out;
}

Json balanceJson(const std::vector<BalanceRun>& runs, const std::vector<BalanceCheck>& checks) {
    Json j;
    Json rs = Json::array();
    for (const auto& r : runs) {
        Json acts = Json::object();
        // the run's acts, the busiest first (only the top 40, the full tally is long)
        std::vector<std::pair<long, std::string>> top;
        for (const auto& [id, n] : r.acts) top.push_back({n, id});
        std::sort(top.rbegin(), top.rend());
        for (std::size_t i = 0; i < top.size() && i < 40; ++i) acts[top[i].second] = top[i].first;
        // LR-322: the social life's counters whole (outings, sales by work, hospitality)
        Json social = Json::object();
        for (const auto& [id, n] : r.acts)
            if (id.rfind("outing", 0) == 0 || id.rfind("work_", 0) == 0 || id.rfind("hospitality:", 0) == 0) social[id] = n;
        rs.push_back({{"seed", r.seed}, {"days", r.days}, {"metrics", r.metrics}, {"deaths", r.deaths}, {"acts", acts},
                      {"social", social}});
    }
    j["runs"] = rs;
    Json cs = Json::array();
    bool ok = true;
    for (const auto& c : checks) {
        Json x = {{"metric", c.metric}, {"agg", c.agg}, {"ok", c.ok}, {"value", c.value}};
        if (c.min > -1e299) x["min"] = c.min;
        if (c.max < 1e299) x["max"] = c.max;
        if (c.missing) x["missing"] = true;
        ok = ok && c.ok;
        cs.push_back(x);
    }
    j["checks"] = cs;
    j["ok"] = ok;
    return j;
}

std::string balanceMarkdown(const std::vector<BalanceRun>& runs, const std::vector<BalanceCheck>& checks) {
    std::ostringstream o;
    o << "# Баланс: " << runs.size() << " прогон(ов)";
    if (!runs.empty()) o << ", " << runs.front().days << " дн.";
    o << "\n\n| метрика | медиана | мин | макс | цель | итог | что это |\n|---|---|---|---|---|---|---|\n";
    std::map<std::string, const BalanceCheck*> byMetric;
    for (const auto& c : checks) byMetric[c.metric] = &c;
    for (const auto& [metric, doc] : metricDocs()) {
        const BalanceStat s = balanceStat(runs, metric);
        o << "| " << metric << " | " << (s.n ? num(s.median) : "—") << " | " << (s.n ? num(s.lo) : "—") << " | "
          << (s.n ? num(s.hi) : "—") << " | ";
        if (auto it = byMetric.find(metric); it != byMetric.end()) {
            const BalanceCheck& c = *it->second;
            if (c.min > -1e299) o << "≥ " << num(c.min) << " ";
            if (c.max < 1e299) o << "≤ " << num(c.max) << " ";
            o << "(" << c.agg << ") | " << (c.missing ? "нет данных" : c.ok ? "ок" : "**НЕТ**");
        } else {
            o << " | ";
        }
        o << " | " << doc << " |\n";
    }
    std::map<std::string, int> deaths;
    for (const auto& r : runs)
        for (const auto& [k, n] : r.deaths) deaths[k] += n;
    if (!deaths.empty()) {
        o << "\nСмерти по причинам (все прогоны): ";
        bool first = true;
        for (const auto& [k, n] : deaths) o << (first ? "" : ", ") << k << " " << n, first = false;
        o << "\n";
    }
    return o.str();
}

} // namespace lr::sim
