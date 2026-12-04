#include "client2d/control2d.hpp"

#include <algorithm>

namespace lr::client2d {

bool cameraFollowAfter(bool follow, CamEvent e, bool anyone) {
    switch (e) {
    case CamEvent::Toggle: return !follow && anyone;
    case CamEvent::ShowAndFollow:
    case CamEvent::FirstLed: return anyone;
    case CamEvent::PanByHand:
    case CamEvent::LookAt: return false;
    case CamEvent::Order:
    case CamEvent::HeroWalk:
    case CamEvent::NewLed: return follow;   // the player's choice stays
    }
    return follow;
}

double paceScale(double tps, double normalTps) {
    if (tps <= 0 || normalTps <= 0) return tps <= 0 ? 0.0 : 1.0;
    return tps / normalTps;
}

double heroWalkMps(bool run, double spd, double tps, double normalTps) {
    return (run ? 7.5 : 4.2) * std::max(0.05, spd) * paceScale(tps, normalTps);
}

} // namespace lr::client2d
