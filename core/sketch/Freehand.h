#pragma once
#include "Sketch.h"

namespace tabcad {

// Strokes of the pen as lines and arcs, which go on smoothly from one to the next.

// Takes out the shaking of the hand. Nearly straight parts become lines, a nearly round loop a circle.
// Ends that are closer than `close` are joined; a negative one never joins them. No pieces when the stroke is too short.
FreePath smoothStroke(const std::vector<Dot>& points, double tolerance, double close);
// The outlines of the same stroke with a thick pen: one around it, and one for every hole.
std::vector<FreePath> outlineStroke(const FreePath& path, double width);
FreePath roundDot(Dot at, double width);

// The outline of something in a picture, no farther than `tolerance` pixels away. `ring` has a point for each pixel.
FreePath outlined(const std::vector<Dot>& ring, double tolerance);

// The same outline as lines and arcs. Rows of points become lines when they are longer than `straight`, and go on
// smoothly where they turn by less than `corner` degrees. The last point is joined to the first one.
FreePath traced(const std::vector<Dot>& ring, double tolerance, double straight, double corner);
// The outlines of letters. `contours` are closed rows of points, which do not cross each other and are dense where
// they are round; capital letters are 1 high. What is left of an outline is part of a letter.
std::vector<FreePath> textOutline(const std::vector<std::vector<Dot>>& contours);
Box textBox(const SketchText& t); // around its outline, see Sketch::inText()

std::vector<Dot> sampled(const FreePath& path, double sag, std::vector<int>* owners = nullptr); // the arcs as short lines, at most `sag` away; `owners` gets the piece of each

// Draws the path with points where the pieces meet. The ends may be points that exist; 0 makes new ones.
std::vector<int> addPath(Sketch& s, const FreePath& path, int first = 0, int last = 0);

} // namespace tabcad
