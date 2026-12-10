#pragma once
// LR-359: the free camera's views of the baked pictures (hemi-octahedral impostor frames).
//
// The camera is orthographic, so at any moment every copy of a picture is seen from one direction: the
// camera's turn round the vertical (azimuth, relative to the thing) and its tilt down (pitch). The upper
// hemisphere of those directions is laid on a square by the hemi-octahedral map and cut into n x n cells;
// each cell is one frame, baked once at its centre direction and kept. Moving the camera inside a cell keeps
// the frame (no re-bake, no flicker); crossing into the next cell switches to that cell's frame whole. Frames
// are never blended, so the pixel art stays crisp. Frames are baked only when a camera looks from them.
//
// Directions: azimuth 0 = the thing's front faces the viewer, +pi/2 = it faces screen right (pawn3d::Camera::
// turn); pitch from the horizontal, pi/2 = straight down. The projection's "screen pitch" is atan2(pR, pH), so
// the oblique view (pR = pH) is 45 degrees; an oblique camera rebuilt at its own screen pitch is the same camera.

#include <algorithm>
#include <cmath>

#include "client2d/pawn3d.hpp"

namespace lr::impostor {

constexpr double kPi = 3.14159265358979323846;

struct Grid {
    int n = 16;   // cells along a side of the octahedral square (n x n frames of the hemisphere)
};

// direction -> the hemi-octahedral square [-1, 1]^2
inline void encode(double az, double pitch, double& u, double& v) {
    const double cp = std::cos(pitch);
    const double x = cp * std::sin(az), y = cp * std::cos(az), z = std::max(0.0, std::sin(pitch));
    const double l1 = std::abs(x) + std::abs(y) + z;
    const double px = l1 > 0 ? x / l1 : 0, py = l1 > 0 ? y / l1 : 0;
    u = std::clamp(px + py, -1.0, 1.0), v = std::clamp(px - py, -1.0, 1.0);
}
// the square -> direction (the inverse of encode)
inline void decode(double u, double v, double& az, double& pitch) {
    const double px = (u + v) / 2, py = (u - v) / 2, z = std::max(0.0, 1.0 - std::abs(px) - std::abs(py));
    const double len = std::sqrt(px * px + py * py + z * z);
    pitch = std::asin(std::clamp(z / std::max(1e-12, len), -1.0, 1.0));
    az = (std::abs(px) + std::abs(py) > 1e-12) ? std::atan2(px, py) : 0.0;
}
// the frame (cell) a direction is seen from
inline int frameOf(const Grid& g, double az, double pitch) {
    const int n = std::max(1, g.n);
    double u, v;
    encode(az, pitch, u, v);
    const int i = std::clamp(int(std::floor((u + 1) / 2 * n)), 0, n - 1), j = std::clamp(int(std::floor((v + 1) / 2 * n)), 0, n - 1);
    return j * n + i;
}
// the direction a frame is baked from (its cell's centre)
inline void frameDir(const Grid& g, int f, double& az, double& pitch) {
    const int n = std::max(1, g.n), i = f % n, j = f / n;
    decode((i + 0.5) / n * 2 - 1, (j + 0.5) / n * 2 - 1, az, pitch);
}
// the angle between two directions (radians)
inline double angleBetween(double az0, double p0, double az1, double p1) {
    const double d = std::sin(p0) * std::sin(p1) + std::cos(p0) * std::cos(p1) * std::cos(az0 - az1);
    return std::acos(std::clamp(d, -1.0, 1.0));
}

// --- the projection at a screen pitch -----------------------------------------------------------
inline double screenPitch(const pawn3d::Camera& c) { return std::atan2(c.pR, c.pH); }
// the same camera's scale tilted to `pitch`: screen down a metre along the view / up, the depth's weights
inline pawn3d::Camera atPitch(pawn3d::Camera c, double pitch) {
    const double m = std::hypot(c.pR, c.pH), md = std::hypot(c.dR, c.dH);
    c.pR = m * std::sin(pitch), c.pH = m * std::cos(pitch);
    c.dR = md * std::cos(pitch), c.dH = md * std::sin(pitch);
    return c;
}
// the camera a frame is baked with: the frame's own direction, the given camera's scale and ppm
inline pawn3d::Camera frameCamera(const Grid& g, int f, const pawn3d::Camera& now) {
    double az, pitch;
    frameDir(g, f, az, pitch);
    pawn3d::Camera c = atPitch(now, pitch);
    c.turn = az;
    return c;
}
// the pitch snapped to steps of `stepDeg` (pawns: a tilt within a step keeps the baked pictures)
inline pawn3d::Camera snapPitch(const pawn3d::Camera& c, double stepDeg) {
    if (!(stepDeg > 0)) return c;
    const double st = stepDeg * kPi / 180;
    return atPitch(c, std::round(screenPitch(c) / st) * st);
}

} // namespace lr::impostor
