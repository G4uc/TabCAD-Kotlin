#pragma once
#include "Sketch.h"
#include <memory>

namespace tabcad {

// Part of a curve between two crossings, in the direction in which the loop runs.
struct Piece {
    int curve = 0;
    double from = 0, to = 0; // as in along(); from > to when the loop runs against the curve
    Dot a, b;                // its ends
};
using Loop = std::vector<Piece>;

// An area closed by curves: the outer loop runs counter-clockwise, holes clockwise.
struct Region {
    Loop outer;
    std::vector<Loop> holes;
    double area = 0;
    Dot inside;      // some point in it
    std::string key; // the curves around it with their directions, stays the same when sizes change; all parts of a text have the same one
};

// The smallest areas that the curves close. Construction curves do not count.
std::vector<Region> findRegions(const Sketch& s);
// The same areas joined where they touch.
std::vector<Region> joinRegions(const Sketch& s, const std::vector<Region>& all, const std::vector<int>& chosen);
int winding(const Sketch& s, const Loop& l, Dot q); // how often the loop runs around a point that is not on it
// The same loop when it is asked very often: nothing has to be looked up in the sketch.
class Bent;
struct Edge { Dot a, b, c; double rr = 0; int way = 0; bool round = false; std::shared_ptr<const Bent> bent; double from = 0, to = 0; }; // rr: the radius squared; way: 1 counter-clockwise, -1 clockwise, 0 a line
std::vector<Edge> edgesOf(const Sketch& s, const Loop& l);
int winding(const std::vector<Edge>& l, Dot q);
bool contains(const Sketch& s, const Region& r, Dot p);
// The region with this key; the one around `inside` decides when there are several or none.
int findRegion(const Sketch& s, const std::vector<Region>& all, const std::string& key, Dot inside);

} // namespace tabcad
