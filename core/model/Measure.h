#pragma once
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <string>
#include <utility>
#include <vector>

namespace tabcad {

struct Measured {
    std::vector<std::pair<std::string, std::string>> rows; // a label with its value; a title has no value
    std::vector<std::pair<gp_Pnt, gp_Pnt>> lines;          // to be drawn; the first one is the distance
};
// Construction planes and axes reach so far to both sides, and have no size of their own
constexpr double kEndless = 100000; // mm
// Sizes of one face, edge or point, and with two of them also what is between them. With more only the sums.
Measured measure(const std::vector<TopoDS_Shape>& items);

} // namespace tabcad
