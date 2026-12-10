#pragma once
// LR-325: the journal for the client: sim/duties.hpp with texts, and the person's log.
#include "client2d/view2d.hpp"
#include "sim/world.hpp"

namespace lr::client2d {

// {now, day, dynasty, duties: [... sim fields ..., text, term, whose_name], log: [{day, t,
// text, whose_name}]} for `who` (with `dynasty`: its dynasty's living people). term: the due
// text ("due in N days", "overdue", "no term"); log: the chronicle lines naming them, newest
// first. The window draws it as it is: no goals, no hints.
sim::Json dutiesJson(const sim::World& w, const ViewText& t, sim::EntityId who, bool dynasty = false);

} // namespace lr::client2d
