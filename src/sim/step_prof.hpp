#pragma once
// LR-208: where a step of the world spends its time. Off by default (one branch a
// section); the runner's --profile and the game's LR_2D_PROFILE turn it on. Wall
// clock only, never read by the sim's logic, so the world stays deterministic.

#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <vector>

namespace lr::sim {

struct StepProf {
    using Clock = std::chrono::steady_clock;
    struct Section {
        double total = 0.0, max = 0.0;
        long long calls = 0;
    };
    bool on = false;
    std::map<std::string, Section> sections;
    std::vector<double> steps;   // ms of each whole step while on

    void add(const std::string& name, double ms) {
        Section& s = sections[name];
        s.total += ms, s.max = std::max(s.max, ms), ++s.calls;
    }
    void clear() { sections.clear(), steps.clear(); }

    // Times one scope into a section when the profile is on.
    struct Scope {
        StepProf* p;
        const char* name;
        Clock::time_point t0;
        Scope(StepProf& prof, const char* n) : p(prof.on ? &prof : nullptr), name(n) {
            if (p) t0 = Clock::now();
        }
        ~Scope() {
            if (p) p->add(name, std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
        }
        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;
    };
};

} // namespace lr::sim
