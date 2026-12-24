#include "Mesh.h"

#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <algorithm>
#include <cmath>
#include <gp_Trsf.hxx>

namespace tabcad {

static std::shared_ptr<const Mesh> build(const TopoDS_Shape& shape, double deflection, double angle) {
    auto mesh = std::make_shared<Mesh>();
    if (shape.IsNull()) return mesh;
    Bnd_Box box;
    BRepBndLib::Add(shape, box, Standard_False);
    if (box.IsVoid() || box.IsOpen()) return mesh;
    // Parts over a metre need no finer triangles than this; it keeps the memory use bounded.
    deflection = std::max(deflection, std::sqrt(box.SquareExtent()) * 5e-5);
    BRepMesh_IncrementalMesh(shape, deflection, Standard_False, angle, Standard_True);

    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    for (int fi = 1; fi <= faces.Extent(); ++fi) {
        const TopoDS_Face& face = TopoDS::Face(faces(fi));
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) continue;
        if (!tri->HasNormals()) tri->ComputeNormals();
        const gp_Trsf t = loc.Transformation();
        const bool rev = face.Orientation() == TopAbs_REVERSED;
        for (int i = 1; i <= tri->NbTriangles(); ++i) {
            int n[3];
            tri->Triangle(i).Get(n[0], n[1], n[2]);
            if (rev) std::swap(n[1], n[2]);
            for (int k : n) {
                const gp_Pnt p = tri->Node(k).Transformed(t);
                gp_Dir d = tri->Normal(k).Transformed(t);
                if (rev) d.Reverse();
                mesh->triangles.push_back({{float(p.X()), float(p.Y()), float(p.Z())},
                                           {float(d.X()), float(d.Y()), float(d.Z())},
                                           std::uint32_t(fi)});
            }
        }
    }

    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(shape, TopAbs_EDGE, edges);
    TopTools_IndexedDataMapOfShapeListOfShape owners;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int ei = 1; ei <= edges.Extent(); ++ei) {
        const TopoDS_Edge& edge = TopoDS::Edge(edges(ei));
        if (BRep_Tool::Degenerated(edge) || !owners.Contains(edge)) continue;
        const TopoDS_Face& face = TopoDS::Face(owners.FindFromKey(edge).First());
        if (BRep_Tool::IsClosed(edge, face)) continue; // seam: not a real edge
        TopLoc_Location loc;
        Handle(Poly_Triangulation) tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) continue;
        Handle(Poly_PolygonOnTriangulation) poly = BRep_Tool::PolygonOnTriangulation(edge, tri, loc);
        if (poly.IsNull()) continue;
        const gp_Trsf t = loc.Transformation();
        for (int i = 1; i < poly->NbNodes(); ++i) {
            const gp_Pnt a = tri->Node(poly->Node(i)).Transformed(t);
            const gp_Pnt b = tri->Node(poly->Node(i + 1)).Transformed(t);
            mesh->segments.push_back({{float(a.X()), float(a.Y()), float(a.Z())},
                                      {float(b.X()), float(b.Y()), float(b.Z())},
                                      std::uint32_t(ei) | kEdgeBit});
        }
    }

    BRepTools::Clean(shape); // our copy is enough; keep the undo history small

    if (!mesh->triangles.empty()) {
        std::copy_n(mesh->triangles[0].p, 3, mesh->min);
        std::copy_n(mesh->triangles[0].p, 3, mesh->max);
        for (const auto& v : mesh->triangles)
            for (int k = 0; k < 3; ++k) {
                mesh->min[k] = std::min(mesh->min[k], v.p[k]);
                mesh->max[k] = std::max(mesh->max[k], v.p[k]);
            }
    }
    return mesh;
}

std::shared_ptr<const Mesh> buildMesh(const TopoDS_Shape& shape, double deflection, double angle) {
    try {
        return build(shape, deflection, angle);
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {
    }
    return std::make_shared<Mesh>();
}

} // namespace tabcad
