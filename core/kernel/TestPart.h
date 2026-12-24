#pragma once
#include <TopoDS_Shape.hxx>

namespace tabcad {

// The part to try the app with: a plate with rounded corners and a round pocket.
// Its hard spot is the edge where the pocket wall meets the floor.
struct TestPart {
    static constexpr double length = 60, width = 40, height = 10, corner = 6;
    static constexpr double pocketX = 42, pocketY = 20, pocketRadius = 10, pocketDepth = 6;
    static constexpr double floorZ = height - pocketDepth;
    static TopoDS_Shape make();
};

} // namespace tabcad
