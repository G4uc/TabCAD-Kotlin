#include "TestPart.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <cmath>

namespace tabcad {

TopoDS_Shape TestPart::make() {
    const TopoDS_Shape box = BRepPrimAPI_MakeBox(length, width, height).Shape();
    BRepFilletAPI_MakeFillet corners(box);
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(box, TopAbs_EDGE, edges);
    for (int i = 1; i <= edges.Extent(); ++i) {
        const TopoDS_Edge& e = TopoDS::Edge(edges(i));
        if (std::abs(BRepAdaptor_Curve(e).Line().Direction().Z()) > 0.5) corners.Add(corner, e);
    }
    const gp_Ax2 floor(gp_Pnt(pocketX, pocketY, floorZ), gp::DZ());
    return BRepAlgoAPI_Cut(corners.Shape(), BRepPrimAPI_MakeCylinder(floor, pocketRadius, 2 * pocketDepth).Shape()).Shape();
}

} // namespace tabcad
