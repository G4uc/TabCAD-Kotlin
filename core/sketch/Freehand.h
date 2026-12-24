#pragma once
#include "Sketch.h"

namespace tabcad {

// Strokes of the pen as lines and arcs, which go on smoothly from one to the next.
struct FreePiece {
    CurveKind kind = CurveKind::Line;
    Dot a, b, c;       // ends and centre
    double r = 0;
    bool left = false; // an arc that runs counter-clockwise from a to b
};
struct FreePath { std::vector<FreePiece> pieces; bool closed = false; };

// Takes out the shaking of the hand. Nearly straight parts become lines, a nearly round loop a circle.
// Ends that are closer than `close` are joined; a negative one never joins them. No pieces when the stroke is too short.
FreePath smoothStroke(const std::vector<Dot>& points, double tolerance, double close);
// The outlines of the same stroke with a thick pen: one around it, and one for every hole.
std::vector<FreePath> outlineStroke(const FreePath& path, double width);
FreePath roundDot(Dot at, double width);

std::vector<Dot> sampled(const FreePath& path, double sag, std::vector<int>* owners = nullptr); // the arcs as short lines, at most `sag` away; `owners` gets the piece of each

// Draws the path with points where the pieces meet. The ends may be points that exist; 0 makes new ones.
std::vector<int> addPath(Sketch& s, const FreePath& path, int first = 0, int last = 0);

} // namespace tabcad
