#pragma once
#include "Sketch.h"

namespace tabcad {

// The shapes of an SVG file as curves of a sketch. The picture is as large as the file says, in millimetres, y goes
// up, and its middle is at the origin.
struct SvgDrawing {
    Sketch sketch;
    Dot size;         // of what it holds
    bool texts = false; // some were left out: only their letters as paths can be drawn
};
std::string readSvg(const std::string& file, SvgDrawing& out); // what is wrong with it
// Puts the picture into a sketch, with its middle at `at` and this many times as large. Returns the new curves.
std::vector<int> addSvg(Sketch& s, const SvgDrawing& svg, Dot at, double scale);

} // namespace tabcad
