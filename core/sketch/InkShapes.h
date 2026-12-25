#pragma once
#include "Freehand.h"
#include "Regions.h"

namespace tabcad {

// What the thick pen has drawn. The curves with the same number `ink` are the outline of one shape and of its holes.
struct InkShape {
    int ink = 0;
    std::vector<int> curves;
    std::vector<Loop> loops;
    std::vector<std::vector<Edge>> edges; // the same loops, for holds()
    Box box;
    bool holds(Dot p) const;
};
std::vector<InkShape> inkShapes(const Sketch& s); // without the ones whose outline was cut open

int addInk(Sketch& s, const std::vector<FreePath>& outline); // returns the number of the new shape
// Makes one shape of this one and all that it touches; it keeps the number. Does nothing when that cannot be done exactly.
bool joinInk(Sketch& s, int ink, double width);
// Rubs out what the freehand pen has drawn and lies under the outline; everything else stays. `made` gets the
// numbers of shapes that came off another one, together with the number of that one.
bool eraseUnder(Sketch& s, const std::vector<FreePath>& outline, double width, std::vector<std::pair<int, int>>* made = nullptr);

} // namespace tabcad
