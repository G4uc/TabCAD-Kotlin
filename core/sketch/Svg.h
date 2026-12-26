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
// How it lies in a sketch: turned by degrees after it was mirrored to the other side, or upside down
struct SvgPlace { Dot at; double scale = 1, angle = 0; bool aside = false, over = false; };
// Puts the picture into a sketch, with its middle at `at`. Returns the new curves.
std::vector<int> addSvg(Sketch& s, const Sketch& svg, const SvgPlace& place);

} // namespace tabcad
