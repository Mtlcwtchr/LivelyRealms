#pragma once
// LR-195: the rules of the 2D client's camera and of the led person's pace, kept out of the
// window so the tests can hold them.
//
// The camera follows the led person only when the player says so: the button or F toggle it,
// "show and follow" turns it on, panning by hand turns it off. Orders, the hero's own walk and a
// new led person leave it as it is.
//
// One tempo for everyone: the world runs `tps` ticks a real second; at the normal speed
// (`normalTps`, content/ui/hud_v2.json normal_tps) the hero walks as before, at twice the speed
// twice as fast, so the led person keeps pace with the world (its walk, its stamina by the walk).

namespace lr::client2d {

// FirstLed: the game's first led person (a start, a load): the camera starts on them
enum class CamEvent { Toggle, ShowAndFollow, PanByHand, LookAt, Order, HeroWalk, NewLed, FirstLed };

// whether the camera follows after `e`; `anyone`: there is someone to follow
bool cameraFollowAfter(bool follow, CamEvent e, bool anyone);

// the world's speed against the normal one (1 at the normal speed, 0 when paused)
double paceScale(double tps, double normalTps);
// metres a real second the led person walks (runs) by hand at that speed (`spd`: the sim's
// step factor, a horse or the reins)
double heroWalkMps(bool run, double spd, double tps, double normalTps);

} // namespace lr::client2d
