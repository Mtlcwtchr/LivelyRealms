#pragma once
// LR-250: 3D pawns and beasts drawn as pixel art (epic E11, LR-249). A model made in Blender
// (tools/content_gen/proc3d/models/*.blend -> export_gltf.py -> content/models3d/*.glb) is rasterised on the
// CPU into a small G-buffer (albedo, view normal, depth) at a few pixels per metre, then turned into pixel art
// the way tools/content_gen/proc3d/pixelize3.py does: light bands on a per-material ramp with hue shift (cool
// shadows, warm lights), a rim, a coloured outer outline, inner lines only at real depth gaps, a cheap AO from
// the depth. Faces are not sculpted: pixel stamps (data) land on the face_* anchors of the head (faces.py).
//
// The camera is a parameter (Camera): the same orthographic/oblique mapping as the client's View3d (screen
// down per metre along the view pR / per metre up pH, depth weights dR / dH), so pawns, the relief and the
// LR-242 houses share one projection and one depth order; a free camera (LR-254) only changes these numbers.
//
// No SDL here: the client caches the result per (model, turn, frame, pixels per metre) in its atlas; the
// tests check it by numbers (tests/test_lr_pawn3d.cpp). Data: content/sprites_2d/pawns3d.json (hot reload).

#include <array>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace lr::pawn3d {

using Rgba = std::uint32_t;   // 0xAARRGGBB, as the client's atlas

// ---- the model -----------------------------------------------------------------------------
// glTF axes: X right, Y up, Z the model's front (towards the camera at turn 0). Metres.
struct Prim {
    std::vector<float> pos, nrm;          // xyz per vertex
    std::vector<std::uint8_t> col;        // sRGB rgb per vertex
    std::vector<std::uint32_t> idx;       // triangles
    int material = 0;
};
struct Node {
    std::string name;
    std::array<float, 16> local{};       // column-major
    int mesh = -1, parent = -1;
    std::vector<int> kids;
};
struct Model {
    std::vector<Node> nodes;
    std::vector<std::vector<Prim>> meshes;
    std::vector<std::string> materials;
    std::vector<int> roots;
    float height = 0;                      // the top of the rest pose over the root (metres)
    int find(const std::string& name) const;   // -1: none
    std::size_t triangles() const;
};
// .glb bytes or .gltf text (buffers as data: URIs, or files next to `baseDir`). false + err on a bad file.
bool loadGltf(const std::vector<std::uint8_t>& bytes, const std::string& baseDir, Model& out, std::string& err);
bool loadGltfFile(const std::string& path, Model& out, std::string& err);

// ---- the pose ------------------------------------------------------------------------------
// A node moved from its rest: dloc in its parent's axes, drot an XYZ Euler (radians) about its own pivot.
struct Delta {
    float dloc[3] = {0, 0, 0}, drot[3] = {0, 0, 0};
};
struct Pose {
    std::map<std::string, Delta> d;
    std::set<std::string> hide;            // nodes (and their children) not drawn: clothes on a bare body
};
struct WalkCfg {   // scene6.walk: a calm walk, two steps a cycle (pawns3d.json "walk")
    float bob = 0.012f, swayDeg = 1.2f, yawDeg = 1.5f, headTiltDeg = 10.f, headYawDeg = 1.0f, handSwing = 0.07f, handLift = 0.01f;
};
WalkCfg loadWalk(const nlohmann::json& j);
// t in [0, 1): the phase of the walk cycle; walking=false: standing, only the head tipped to the camera
Pose walkPose(const WalkCfg& w, double t, bool walking);

// ---- the camera ----------------------------------------------------------------------------
struct Camera {
    double turn = 0;              // the model's front against the camera, radians: 0 faces the viewer, +pi/2 faces screen right
    double pR = 0.83, pH = 0.56;  // screen down per metre along the view / per metre up (View3d)
    double dR = 0.56, dH = 0.83;  // depth (nearer = larger) per metre along the view / up
    double ppm = 64;              // pixels per metre of the render
    static Camera pitch(double deg, double ppm, double turn = 0);   // a true orthographic camera
};

// ---- the look ------------------------------------------------------------------------------
struct Style {
    std::array<double, 3> light{-0.55, 0.62, 0.56};   // towards the light in view axes (right, up, to the viewer)
    std::array<double, 3> rim{0.8, 0.25, -0.1};
    std::array<double, 3> cool{72, 62, 118}, warm{255, 236, 170};
    std::array<double, 3> cuts{0.3, 0.52, 0.74};
    double rimCut = 0.72, rimMaxZ = 0.45;
    double lineGapM = 0.06;         // inner line where a neighbour is this much nearer
    double aoRadiusM = 0.05, aoGapM = 0.03, aoK = 0.55;
    int pad = 2;                     // empty pixels round the picture (the outline needs one)
    bool smoothBands = false;        // LR-265: 3x3 majority of the light bands (no lone pixels on textured decor)
};
Style loadStyle(const nlohmann::json& j);

struct FaceKit {
    std::map<std::string, std::vector<std::string>> stamps;   // rows of chars, '.' keeps the pixel
    std::map<char, Rgba> palette;
    std::string skin = "skin";         // the material lit flat round the face
    double minPpm = 20;                // smaller: no faces (a couple of pixels say nothing)
    double flatRx = 0.164, flatRy = 0.14;   // the flat-lit oval round the features (metres)
    double seenTolM = 0.04;
    double minFacing = 0.1;            // a feature turned further away from the viewer is not drawn
};
FaceKit loadFaces(const nlohmann::json& j);

struct Image {
    int w = 0, h = 0;
    std::vector<Rgba> px;            // row by row
    int footX = 0, footY = 0;        // the root's origin (the ground under the pawn) in the picture
    int faces = 0;                   // face stamps drawn
};

// The G-buffer, kept for the tests and for a GPU port later
struct GBuffer {
    int w = 0, h = 0, footX = 0, footY = 0;
    std::vector<Rgba> albedo;                 // 0 = empty
    std::vector<float> nx, ny, nz, depth, ao; // view normal, depth (metres, nearer larger)
    std::vector<std::int16_t> mat;            // material index, -1 empty
};
// LR-265: a colour per pixel from the model point and normal (model axes, metres), for procedural materials
// (noise, moss on top, leaf cells) instead of the nearest vertex's colour. Must return an opaque colour.
struct Shader {
    virtual ~Shader() = default;
    virtual Rgba colour(int material, const float p[3], const float n[3]) const = 0;
    // LR-279: false = this material keeps the vertex colours (a pawn holding a procedural item)
    virtual bool owns(int material) const { (void)material; return true; }
};
GBuffer rasterise(const Model& m, const Pose& pose, const Camera& cam, const Style& st, const Shader* shader = nullptr);
Image pixelize(const GBuffer& g, const Style& st);
// the whole way: rasterise, pixelize, stamp the face (faces == nullptr: none)
Image bake(const Model& m, const Pose& pose, const Camera& cam, const Style& st, const FaceKit* faces, const Shader* shader = nullptr);
// bake, coarser (ppm * 0.8 a try) until the picture fits maxSize x maxSize (an atlas cell); usedPpm: the ppm it took
Image bakeFit(const Model& m, const Pose& pose, Camera cam, const Style& st, const FaceKit* faces, int maxSize, double& usedPpm);

// A ramp of a key colour: 4 light steps (shadow .. light) and the line colour (pixelize3.ramp_of)
std::array<Rgba, 5> rampOf(Rgba key, const Style& st);

} // namespace lr::pawn3d
