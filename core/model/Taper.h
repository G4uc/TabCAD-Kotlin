#pragma once
#include "Operations.h"

namespace tabcad {

// An extrusion of `profile` by `length` along `way`, whose far end is larger by `grow` on every side.
// Lines give planes and arcs cones. Where an arc meets something at a corner the walls are ruled, which is
// nearly the same. Ellipses and splines become arcs. It needs a flat profile of these; no shape when that is not so, or when the far
// end would cross itself.
struct Tapered {
    TopoDS_Shape shape;
    std::vector<std::pair<TopoDS_Shape, std::string>> names; // "start", "end" and those of the edges
    bool known = false; // the profile has lines and arcs only
    bool exact = false; // all walls are planes and cones
    bool hard = false; // arcs meet at a corner or nearly go on into each other: the kernel's own way may take for ever
};
Tapered taperedPrism(const ProfileFace& profile, const gp_Dir& way, double length, double grow);

} // namespace tabcad
