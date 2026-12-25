#pragma once
#include <TopoDS_Shape.hxx>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Files that hold only triangles: STL, OBJ and 3MF. A closed one can become a body that can be edited.
namespace tabcad {

struct Triangles {
    std::vector<std::array<double, 3>> points;         // mm
    std::vector<std::array<std::uint32_t, 3>> corners; // counter-clockwise, seen from outside
    std::string error;
    bool metres = false; // the numbers were metres
};

// Detects the format from the content. An error that is empty and no triangles mean that it is none of them.
Triangles parseTriangles(const std::string& data);

// Flat parts become one face each, and round holes and pins become cylinders. A null shape when the triangles
// do not enclose anything or would give too many faces; `why` tells it.
TopoDS_Shape solidOf(const Triangles& mesh, std::string& why);

} // namespace tabcad
