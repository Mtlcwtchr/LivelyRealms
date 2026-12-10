#pragma once
// LR-178: the world in 3D. The relief is a mesh over the cells (the ground's tiles laid on it,
// lit by the slope), everything else stays an upright sprite standing on it, facing the camera.
// The camera is orthographic: it looks down at `pitch` from the horizontal and turns round
// the vertical by `yaw`, so a pixel sprite keeps its size anywhere on the screen. With
// pitch 90 and yaw 0 the mapping is the flat 2D one.
// LR-180: the oblique view (ground_px, height_px set): a metre of the ground and a metre of
// height both take a whole number of art pixels down the screen (the classic RPG view from
// the south: square ground tiles, upright walls), pitch then only names the look.
//
// Settings: content/sprites_2d/view3d.json (read by window2d.cpp, hot reload).

#include <algorithm>
#include <cmath>

namespace game2d {

struct View3d {
    // --- settings (view3d.json) ---------------------------------------------------------
    bool enabled = true;          // the 3D view is on (V toggles it; the glyph mode is always flat)
    double pitchDeg = 56.0;       // the camera's angle down from the horizontal
    double vk = 1.4;              // vertical scale of the relief on the screen
    double oblGround = 0, oblHeight = 0;   // LR-180: > 0 = the oblique view: a metre along the view / up, in metres of the screen
    double stepDeg = 45.0;        // one turn of the camera (the keys)
    double turnDegS = 240.0;      // how fast the camera turns to its new yaw
    // LR-359: the free camera: , . turn it while held, PgUp/PgDn tilt it, Alt + the middle button drags both
    bool freeCam = true;
    double pitchMinDeg = 25.0, pitchMaxDeg = 80.0;   // the tilt's bounds (the screen pitch, see screenPitchDeg)
    double tiltDegS = 60.0;       // the keys' tilt speed
    double orbitDegPx = 0.35;     // the mouse drag: degrees a screen pixel
    double light[3] = {-0.45, -0.55, 0.70};   // towards the sun: world x, world y (south +), up
    double ambient = 0.55, diffuse = 0.55, shadeMin = 0.45, flatBright = 0.88;   // flat ground at flatBright, sunlit slopes up to 1

    // --- state -----------------------------------------------------------------------
    double yaw = 0.0, yawTo = 0.0;   // radians; yawTo is where the keys sent it
    double tilt = -1.0;              // LR-359: the free camera's screen pitch (degrees); < 0: from the settings
    double camX = 0, camY = 0, camH = 0, tp = 32;
    float cx = 0, cy = 0;           // the map area's centre on the screen
    double c = 1, s = 0, sp = 1, cp = 0;
    double pR = 1, pH = 0, dR = 0, dH = 1;   // the screen's down per metre along the view / per metre up; the depth's weights

    void setFrame(double x, double y, double h, double tilePx, float centreX, float centreY) {
        camX = x, camY = y, camH = h, tp = tilePx, cx = centreX, cy = centreY;
        c = std::cos(yaw), s = std::sin(yaw);
        const double p = std::clamp(pitchDeg, 20.0, 90.0) * 3.14159265358979 / 180.0;
        sp = std::sin(p), cp = std::cos(p);
        pR = sp, pH = vk * cp, dR = cp, dH = vk * sp;
        if (oblGround > 0 && oblHeight > 0) {
            sp = pR = oblGround, pH = oblHeight, dR = oblHeight, dH = oblGround, cp = oblHeight / std::max(1e-6, vk);
            if (tilt >= 0) {   // LR-359: the oblique view tilted: its scale kept, its screen pitch = tilt
                const double m = std::hypot(oblGround, oblHeight), t = tilt * 3.14159265358979 / 180.0;
                sp = pR = dH = m * std::sin(t), pH = dR = m * std::cos(t), cp = pH / std::max(1e-6, vk);
            }
        } else if (tilt >= 0) {
            const double t = tilt * 3.14159265358979 / 180.0;   // the true view: the tilt is the pitch itself
            sp = pR = std::sin(t), cp = std::cos(t), pH = vk * cp, dR = cp, dH = vk * sp;
        }
        // LR-185: the camera moves by whole screen pixels, so the ground, the grass and the sprites
        // shift together and the pixel art does not crawl (a still yaw only; a turn is smooth anyway)
        if (std::abs(yaw - yawTo) < 1e-6) {
            const double kx = camX * tp * c - camY * tp * s, ky = (camX * s + camY * c) * pR * tp - camH * pH * tp;
            cx = float(std::round(cx) + (kx - std::round(kx)));
            cy = float(std::round(cy) + (ky - std::round(ky)));
        }
    }
    void turn(int dir) { yawTo += double(dir) * stepDeg * 3.14159265358979 / 180.0; }
    // LR-359: the screen pitch now (degrees): atan2(pR, pH), 45 in the oblique view of equal metres
    double screenPitchDeg() const {
        if (tilt >= 0) return tilt;
        if (oblGround > 0 && oblHeight > 0) return std::atan2(oblGround, oblHeight) * 180.0 / 3.14159265358979;
        return std::clamp(pitchDeg, 20.0, 90.0);
    }
    // LR-359: the free camera moved by `dYawDeg` round the vertical and `dTiltDeg` down (bounded)
    void freeMove(double dYawDeg, double dTiltDeg) {
        if (!freeCam) return;
        if (dYawDeg != 0) yaw = yawTo = yaw + dYawDeg * 3.14159265358979 / 180.0;
        if (dTiltDeg != 0) tilt = std::clamp(screenPitchDeg() + dTiltDeg, pitchMinDeg, std::max(pitchMinDeg, pitchMaxDeg));
    }
    // held keys: turn -1/0/1 (, .), tiltDir -1/0/1 (PgDn/PgUp), over dt seconds
    void freeHold(int turnDir, int tiltDir, double dt) { freeMove(turnDir * turnDegS * dt, tiltDir * tiltDegS * dt); }
    // the yaw eases to yawTo; true while it still moves
    bool step(double dt) {
        const double d = yawTo - yaw, mx = turnDegS * 3.14159265358979 / 180.0 * dt;
        if (std::abs(d) < 1e-4) return false;
        yaw += std::clamp(d, -mx, mx);
        return true;
    }
    // world (x, y, height) -> screen
    void project(double wx, double wy, double h, float& sx, float& sy) const {
        const double dx = wx - camX, dy = wy - camY, rx = dx * c - dy * s, ry = dx * s + dy * c;
        sx = float(rx * tp + cx);
        sy = float((ry * pR - (h - camH) * pH) * tp + cy);
    }
    // nearer to the viewer = larger
    double depth(double wx, double wy, double h) const {
        const double dx = wx - camX, dy = wy - camY, ry = dx * s + dy * c;
        return ry * dR + (h - camH) * dH;
    }
    // the point at height h under the screen point
    void unprojectAt(double sx, double sy, double h, double& wx, double& wy) const {
        const double rx = (sx - cx) / tp, ry = ((sy - cy) / tp + (h - camH) * pH) / pR;
        wx = camX + rx * c + ry * s;
        wy = camY - rx * s + ry * c;
    }
    // the ground under the screen point: down the view ray from the top of the relief, the
    // first point below the ground is the hit (the nearest one seen)
    template <class HeightAt>
    void unproject(double sx, double sy, double hLo, double hHi, const HeightAt& heightAt, double& wx, double& wy) const {
        if (pH < 1e-3 || hHi <= hLo) {
            unprojectAt(sx, sy, hLo, wx, wy);
            return;
        }
        const double stepH = 0.5;
        double prev = hHi;
        for (double h = hHi; h >= hLo - stepH; h -= stepH) {
            unprojectAt(sx, sy, h, wx, wy);
            if (heightAt(wx, wy) >= h) {
                double a = h, b = prev;   // a under the ground, b above
                for (int k = 0; k < 6; ++k) {
                    const double m = (a + b) / 2;
                    unprojectAt(sx, sy, m, wx, wy);
                    (heightAt(wx, wy) >= m ? a : b) = m;
                }
                unprojectAt(sx, sy, (a + b) / 2, wx, wy);
                return;
            }
            prev = h;
        }
        unprojectAt(sx, sy, hLo, wx, wy);
    }
    // a screen direction (right, down) -> a world direction
    void screenDirToWorld(double rx, double ry, double& dx, double& dy) const {
        dx = rx * c + ry * s;
        dy = -rx * s + ry * c;
    }
    // the light on a face with the normal (nx, ny, nz) (world, z up): flatBright on flat ground
    double shade(double nx, double ny, double nz) const {
        const double ln = std::sqrt(light[0] * light[0] + light[1] * light[1] + light[2] * light[2]);
        const double nn = std::sqrt(nx * nx + ny * ny + nz * nz);
        if (ln < 1e-9 || nn < 1e-9) return 1.0;
        const double d = (nx * light[0] + ny * light[1] + nz * light[2]) / (ln * nn);
        const double flat = ambient + diffuse * light[2] / ln;
        return std::clamp(flatBright * (ambient + diffuse * std::max(0.0, d)) / std::max(1e-6, flat), shadeMin, 1.0);
    }
};

} // namespace game2d
