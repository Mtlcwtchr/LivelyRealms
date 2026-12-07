// LR-237 (E3, LR-225): the balance harness. A headless run of a world is watched
// day by day and summed into a few numbers that say whether a colony lives well:
// food in store (days of eating), how much of the fields gets sown, deaths by cause,
// how often people pray, craft, drop long work half done. Several seeds give a
// distribution; content/ai/balance_targets.json holds the bounds of a "healthy"
// colony, checked on the median (or the worst) over the seeds. lr_sim_runner
// --balance N runs it; tests check one short run against the same targets.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "sim/world.hpp"

namespace lr::sim {

struct BalanceRun {
    std::uint64_t seed = 0;
    int days = 0;
    std::map<std::string, double> metrics;   // metric id -> value (see balance.cpp kMetricDocs)
    std::map<std::string, int> deaths;       // cause -> count (people, not beasts)
    std::map<std::string, long> acts;        // interaction id -> times done in the run
};

// Watches one world: begin() before the run, day() after each simulated day, finish() at the end.
class BalanceProbe {
public:
    void begin(const World& w);
    void day(const World& w, double stepMs);
    BalanceRun finish(const World& w) const;

private:
    std::map<std::string, long> tally0_;
    int alive0_ = 0;
    int days_ = 0;
    double aliveDays_ = 0.0, hungryDays_ = 0.0;
    double foodMin_ = 1e9, foodSum_ = 0.0, foodLast_ = 0.0;
    double stepMsSum_ = 0.0, stepMsMax_ = 0.0;
    // the staple fields: the best share sown in each sowing window seen (one per calendar year)
    std::map<int, double> plantedByYear_;
    double plantedNow_ = 0.0;
};

// One bound of the targets file and how the runs met it.
struct BalanceCheck {
    std::string metric, agg; // agg: median | worst | best
    double min = -1e300, max = 1e300;
    double value = 0.0;
    bool ok = true;
    bool missing = false;    // no run had the metric (e.g. no sowing window in a short run)
};

// The median/min/max of a metric over the runs (only runs that have it).
struct BalanceStat {
    int n = 0;
    double median = 0.0, lo = 0.0, hi = 0.0;
};
BalanceStat balanceStat(const std::vector<BalanceRun>& runs, const std::string& metric);

std::vector<BalanceCheck> checkBalance(const std::vector<BalanceRun>& runs, const Json& targets);
Json balanceJson(const std::vector<BalanceRun>& runs, const std::vector<BalanceCheck>& checks);
std::string balanceMarkdown(const std::vector<BalanceRun>& runs, const std::vector<BalanceCheck>& checks);
// Food in the households' stores, in days of eating for the living (the ledger's food_days_store).
double storeFoodDays(const World& w);

} // namespace lr::sim
