#include "Fillet.h"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom_SphericalSurface.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <ShapeFix_Face.hxx>
#include <BRepTools_History.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_HSequenceOfShape.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <cmath>

namespace tabcad {
namespace {

double volumeOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::VolumeProperties(s, p);
    return p.Mass();
}
double areaOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(s, p);
    return p.Mass();
}

bool tryFillet(const TopoDS_Shape& body, const std::vector<TopoDS_Edge>& edges, double r, TopoDS_Shape& out) {
    try {
        BRepFilletAPI_MakeFillet mk(body);
        for (const auto& e : edges) mk.Add(r, e);
        mk.Build();
        if (!mk.IsDone() || mk.Shape().IsNull()) return false;
        if (!BRepCheck_Analyzer(mk.Shape()).IsValid() || volumeOf(mk.Shape()) <= 0.0) return false;
        out = mk.Shape();
        return true;
    } catch (const Standard_Failure&) {
        return false;
    }
}

// Rebuild one spherical face around `axis`, reusing its real boundary edges.
bool reseamFace(const TopoDS_Face& face, const gp_Dir& axis, TopoDS_Face& out) {
    const gp_Sphere old = BRepAdaptor_Surface(face).Sphere();
    Handle(TopTools_HSequenceOfShape) edges = new TopTools_HSequenceOfShape;
    for (TopExp_Explorer x(face, TopAbs_EDGE); x.More(); x.Next()) {
        const TopoDS_Edge& e = TopoDS::Edge(x.Current());
        if (!BRep_Tool::Degenerated(e) && !BRep_Tool::IsClosed(e, face)) edges->Append(e);
    }
    if (edges->IsEmpty()) return false; // a complete sphere has no rim
    Handle(TopTools_HSequenceOfShape) wires;
    ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1e-6, Standard_True, wires);
    if (wires.IsNull() || wires->Length() != 1) return false;

    Handle(Geom_SphericalSurface) surf =
        new Geom_SphericalSurface(gp_Ax3(old.Location(), axis), old.Radius());
    const double wanted = std::abs(areaOf(face));
    for (bool flip : {false, true}) {
        TopoDS_Wire w = TopoDS::Wire(wires->Value(1));
        if (flip) w.Reverse();
        BRepBuilderAPI_MakeFace mk(surf, w, Standard_True);
        if (!mk.IsDone()) continue;
        ShapeFix_Face fix(mk.Face());
        fix.FixOrientationMode() = 0; // we choose the side by area below
        fix.Perform();
        TopoDS_Face f = fix.Face();
        if (f.IsNull() || std::abs(std::abs(areaOf(f)) - wanted) > 1e-4 * wanted) continue;
        f.Orientation(face.Orientation());
        out = f;
        return true;
    }
    return false;
}

} // namespace

OpResult filletEdges(const TopoDS_Shape& body, const std::vector<TopoDS_Edge>& edges, double radius) {
    OpResult res;
    if (body.IsNull() || edges.empty()) { res.error = "Select at least one edge."; return res; }
    if (!(radius > 0.0)) { res.error = "Radius must be greater than zero."; return res; }
    if (tryFillet(body, edges, radius, res.shape)) { res.ok = true; return res; }

    TopTools_IndexedMapOfShape before;
    TopExp::MapShapes(body, TopAbs_EDGE, before);
    std::vector<int> picked;
    for (const auto& e : edges) picked.push_back(before.FindIndex(e));

    const double volume = volumeOf(body);
    const gp_Dir axes[] = {{1, 1, -1}, {-1, -1, 1}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, -1, 1}, {-1, 1, 1}};
    for (const gp_Dir& axis : axes) {
        try {
            // Work on a copy: adding pcurves would otherwise touch the caller's edges.
            BRepBuilderAPI_Copy copier(body);
            // A seam can also cut one sphere into two faces. Merge those first and
            // keep every other edge, so the user's own faces stay as they are.
            ShapeUpgrade_UnifySameDomain merge(copier.Shape(), Standard_True, Standard_True, Standard_False);
            TopTools_IndexedDataMapOfShapeListOfShape owners;
            TopExp::MapShapesAndAncestors(copier.Shape(), TopAbs_EDGE, TopAbs_FACE, owners);
            for (int i = 1; i <= owners.Extent(); ++i) {
                bool interior = true;
                for (const auto& f : owners(i))
                    interior = interior && BRepAdaptor_Surface(TopoDS::Face(f)).GetType() == GeomAbs_Sphere;
                if (!interior) merge.KeepShape(owners.FindKey(i));
            }
            merge.Build();
            const TopoDS_Shape copy = merge.Shape();
            BRepTools_ReShape reshape;
            bool changed = false;
            for (TopExp_Explorer x(copy, TopAbs_FACE); x.More(); x.Next()) {
                const TopoDS_Face f = TopoDS::Face(x.Current());
                TopoDS_Face g;
                if (BRepAdaptor_Surface(f).GetType() == GeomAbs_Sphere && reseamFace(f, axis, g)) {
                    reshape.Replace(f, g);
                    changed = true;
                }
            }
            if (!changed) break; // no sphere involved, other axes will not help
            const TopoDS_Shape reseamed = reshape.Apply(copy);
            // The old seam split the rim into several arcs; join them again.
            ShapeUpgrade_UnifySameDomain unify(reseamed, Standard_True, Standard_False, Standard_False);
            unify.Build();
            const TopoDS_Shape fixed = unify.Shape();
            if (!BRepCheck_Analyzer(fixed).IsValid() ||
                std::abs(volumeOf(fixed) - volume) > 1e-5 * std::abs(volume)) continue;

            TopTools_IndexedMapOfShape after;
            TopExp::MapShapes(fixed, TopAbs_EDGE, after);
            std::vector<TopoDS_Edge> mapped;
            for (int i : picked) {
                if (i == 0) { mapped.clear(); break; }
                TopoDS_Shape e = copier.ModifiedShape(before(i));
                const TopTools_ListOfShape& merged = merge.History()->Modified(e);
                if (!merged.IsEmpty()) e = merged.First();
                const TopTools_ListOfShape& joined = unify.History()->Modified(e);
                if (!joined.IsEmpty()) e = joined.First();
                if (!after.Contains(e)) { mapped.clear(); break; }
                bool known = false;
                for (const auto& k : mapped) known = known || k.IsSame(e);
                if (!known) mapped.push_back(TopoDS::Edge(e));
            }
            if (mapped.empty()) continue;
            if (tryFillet(fixed, mapped, radius, res.shape)) {
                res.ok = res.usedReseam = true;
                return res;
            }
        } catch (const Standard_Failure&) {
        }
    }
    res.shape.Nullify();
    res.error = "This radius cannot be applied to the selected edges. Try a different radius.";
    return res;
}

} // namespace tabcad
