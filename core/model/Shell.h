#pragma once
#include <TopTools_ListOfShape.hxx>
#include <TopoDS_Shape.hxx>

namespace tabcad {

// What is left of a solid when everything farther than `t` from its closed faces is taken out.
// Slower than the offset of the kernel, but walls may meet and faces may disappear on the way.
// Null when it cannot be built; the same volume as before means that nothing was hollow.
TopoDS_Shape wallsOf(const TopoDS_Shape& solid, const TopTools_ListOfShape& open, double t);

// Is every new face of `hollow` as far from the closed faces as it should be?
bool wallsAreRight(const TopoDS_Shape& solid, const TopTools_ListOfShape& open, const TopoDS_Shape& hollow, double t);

} // namespace tabcad
