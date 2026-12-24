#pragma once
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shape.hxx>
#include <string>
#include <vector>

namespace tabcad {

struct OpResult {
    bool ok = false;
    TopoDS_Shape shape;      // set only when ok; the input is never modified
    std::string error;       // user-facing reason when !ok
    bool usedReseam = false; // the spherical-face fallback was needed
};

// Constant-radius fillet. The result is validated before it is returned.
// When OCCT refuses, spherical faces are rebuilt with their seam and poles
// elsewhere (same geometry, same boundary edges) and the fillet is retried.
OpResult filletEdges(const TopoDS_Shape& body, const std::vector<TopoDS_Edge>& edges, double radius);

} // namespace tabcad
