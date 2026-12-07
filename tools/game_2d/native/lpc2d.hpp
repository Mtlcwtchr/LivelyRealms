#pragma once
// LR-175: people drawn from the layers of the Universal LPC Spritesheet Character Generator,
// restyled on load into the pilot sheet's look (three tones and a dark line per part, the LPC
// black outline turned into a darkened colour of the part next to it). Data:
// content/sprites_2d/lpc2d.json; the PNG sheets are not in git (tools/game_2d/lpc_fetch.py puts
// them into its `root`). Who is drawn comes from figures2d.json as for the 48x64 figures
// (FigureSpec): LPC draws the person when the people and the outfit are in lpc2d.json and every
// sheet loads, else the old figure stays. The reference in Python: tools/game_2d/lpc_sheet.py
// (pixel-equal; check: lpc2d_check). No SDL here: the window hands in a loader.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "native/figure2d.hpp"
#include "native/pixels2d.hpp"

namespace game2d {

struct LpcImage {
    int w = 0, h = 0;
    std::vector<Rgba> px;   // row by row, 0xAARRGGBB
};
// Reads `file` (a path under lpc2d.json root, e.g. "body/bodies/male/walk.png"); false: no file.
using LpcLoader = std::function<bool(const std::string& file, LpcImage& out)>;

void setLpcData(const nlohmann::json& lpc);   // lpc2d.json (an empty object: none); drops the caches
const nlohmann::json& lpcData();
void setLpcLoader(LpcLoader loader);           // drops the caches
bool lpcOn();                                  // the data is there and enabled
// Does LPC draw this person (people and outfit covered, every walk sheet loads)?
bool lpcCovers(const FigureSpec& spec);
// The frame (frame x frame) seen from 'N' | 'W' | 'S' | 'E' in the pose; empty when not covered.
Pixels lpcPixels(const FigureSpec& spec, char side, const PawnPose& pose);

// LR-233: the named moves (lpc2d.json poses). Does every layer of this person have the move's own sheet (no standin,
// no fallback)? E.g. a fall drawn by LPC instead of the picture turned on its side.
bool lpcPlays(const FigureSpec& spec, const std::string& act);
// The index into the move's frames at progress u (0..1) of an exchange whose blow lands at strikeU: the frames before
// the pose's "hit" frame play up to the strike, the rest after it. 0 for an unknown move.
int lpcMoveFrame(const std::string& act, double u, double strikeU);
// The move a person at work plays by the act's id (lpc2d.json work_moves: the first substring that matches); "" = work.
std::string lpcWorkMove(const std::string& actId);

// Where the picture sits: the frame, the feet in it, world px per art px, the head square.
struct LpcPlace {
    int frame = 64;
    float ax = 32, ay = 61;
    double worldPx = 1.0 / 3.0;
    int portX = 16, portY = 8, portSize = 32;
    float sx = 1, sy = 1;   // LR-176: the people's stretch when blitted (lpc2d.json peoples t)
};
LpcPlace lpcPlace();
// LR-176: the same for one person: a people may have its own frame (a centaur: 96), feet and stretch.
LpcPlace lpcPlace(const FigureSpec& spec);

// One sheet restyled: its pixels and which of them are outline (filled in at composing).
struct LpcSheet {
    int w = 0, h = 0;
    std::vector<Rgba> px;
    std::vector<std::uint8_t> outline;
};
// The restyle of one layer to the base colour; `skin` (the body's palette) marks the head layer:
// colours not in it are the eyes (white, the iris and its shade).
LpcSheet lpcRestyle(const LpcImage& src, Rgba base, const std::vector<Rgba>* skin, Rgba iris);

} // namespace game2d
