#pragma once
// LR-260: which topics of a line the listener notices (the underlined words of the talk
// window). A BG3-style automatic check, not a button: the listener's attention (the
// perception stat, an insight skill, traits) plus a fixed noise against the topic's
// difficulty; the noise comes from the line's seed, so the same line always gives the
// same marks, however often the window is drawn. Data: content/ai/topic_marks.json.
// A noticed topic can be asked about (the "ask" act of the wheel); one that is not
// stays plain text. Design doc LR-257, "подчёркнутые слова".

#include <string>
#include <vector>

#include "sim/dialogue_gen.hpp"

namespace lr::sim {

class World;
struct Character;
struct Content;
struct ValidationReport;

struct TopicMark {
    Ref ref;
    bool noticed = false;
    double chance = 0.0; // the chance the listener notices it, 0..1 (what the check showed)
    double score = 0.0;  // the listener's attention + noise, against `dc`
    double dc = 0.0;     // the topic's difficulty
};

// The marks of every topic of `u` for `listener` (Utterance::topics, in order).
std::vector<TopicMark> markTopics(const World& w, const Character& listener, const Utterance& u);
// {i, kind, id?, key?, noticed, chance, dc} per topic, for a client (never texts).
Json topicMarksJson(const std::vector<TopicMark>& marks);

void validateTopicMarks(const Content& c, ValidationReport& r);

} // namespace lr::sim
