#pragma once
// LR-266: the parts of a social chain's talk (social_chain.cpp) that the talk
// circle (talk_circle.cpp) speaks with too: a line of a talk, one beat of it
// (one tells, the other answers), and the small helpers of moving and showing
// a person in a joint act. Internal to the sim's social code.

#include <string>

#include "sim/core.hpp"

namespace lr::sim {

class World;
struct Character;
struct SocialChainDef;
struct MenuTopic;

namespace social_detail {

Character* partnerOf(World& w, const Character& c);
// dead, down, captive or fighting: cannot talk
bool unable(const World& w, const Character& c);
void show(Character& c, const std::string& state, const std::string& act, EntityId target, const std::string& anim,
          Tick ticks, Tick now);
// a critical need (any goal's interrupt) breaks a long wait
bool criticalNeed(const World& w, const Character& c);
void stepTowards(const World& w, Character& c, Vec2 to, double maxStep);
Vec2 shortOf(Vec2 from, Vec2 to, double gap);
// a line of a talk aloud: the beat's intent for the talk's group first, then the beat alone; a topic before both
void talkLine(World& w, Character& speaker, Character& listener, const SocialChainDef& sc, const std::string& act,
              const std::string& beat, const MenuTopic* topic = nullptr, bool byGroup = true);
// one beat of a talk: `a` tells (even beats) or `t` tells (odd), the other answers
void talkBeat(World& w, Character& a, Character& t, const SocialChainDef& sc, int beat);

} // namespace social_detail
} // namespace lr::sim
