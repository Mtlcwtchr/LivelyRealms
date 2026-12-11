#pragma once
// LR-362: the ASCII client (tools/game_2d/web/ascii.html, the page /ascii of lr_game_2d): the
// cheapest view of the sim in the spirit of the first Dwarf Fortress. The map is a text grid made
// here from the same Grid2d the tile view reads; one character is `scale` x `scale` metres and shows
// the most important thing in its square (a person over a beast over a thing over a wall over the
// ground). Glyphs and colours are data: content/sprites_2d/map2d.json (glyph_ground, objects[].glyph/
// colour, hidden) and its "ascii" block (walls, people, beasts, priorities). Read-only over the sim.
//
// mindJson is the "why" panel: the goal with its score and source, the whole plan with the step in
// hand, the queue, the last failure and the AI trace as text.

#include <map>
#include <string>
#include <vector>

#include "client2d/grid2d.hpp"
#include "client2d/view2d.hpp"

namespace lr::client2d {

struct AsciiGlyph {
    std::string glyph = "?";   // one character (UTF-8)
    char colour = 'w';         // a palette letter of content/sprites_2d/sprites.json "pal"
};

struct AsciiRules {
    std::map<std::string, AsciiGlyph> ground;    // ground name -> glyph (map2d.json glyph_ground)
    std::map<std::string, AsciiGlyph> objects;   // object type -> glyph (map2d.json objects[].glyph/colour)
    AsciiGlyph objectDefault{"*", 'w'};
    std::vector<std::string> hidden;             // object types left out (map2d.json hidden)
    std::map<std::string, AsciiGlyph> edges;     // wall | door | window | gable (ascii.edges)
    AsciiGlyph person{"@", 'w'}, player{"@", 'F'}, dead{"%", 'W'}, beast{"b", 'o'};
    std::map<std::string, AsciiGlyph> beasts;    // species -> glyph (ascii.beasts); missing: its first letter
    // what wins a character's square (ascii.priority): ground < edge < thing < beast < person
    int priGround = 0, priEdge = 1, priThing = 2, priBeast = 3, priPerson = 4;
    static AsciiRules fromJson(const sim::Json& map2d);
};

// One frame of the map: the square [x0, x0 + w*scale) x [y0, y0 + h*scale) metres.
// {x0, y0, w, h, s, rows: [utf8 x h], cols: [palette letters x h], pass: [0/1 x h]
//  marks: [{c, r, id, k: person|beast|thing, t: type or species, n: name}],
//  legend: [{g, c, k, t, n}]}: `pass` is 0 where a wall stands (the page's walk avoids it).
sim::Json asciiJson(const sim::World& w, const ViewText& t, const AsciiRules& rules, const GroundRules& ground, int x0,
                    int y0, int wChars, int hChars, int scale);

// The "why" of one character: {id, name, goal: {id, name, score, source, started, target}, plan:
// [{name, target, now}], fsm: {state, act}, queue: [{task, name, reason, source, priority}],
// fail, trace: [{t, layer, text}] (newest first, at most `traceN`)}; null for none.
sim::Json mindJson(const sim::World& w, const ViewText& t, sim::EntityId id, int traceN = 24);

} // namespace lr::client2d
