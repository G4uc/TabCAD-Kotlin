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
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <algorithm>
#include <cmath>
#include <gp_Trsf.hxx>
#include <iterator>
#include <list>
#include <mutex>

namespace tabcad {

namespace {
// Adds the triangles and lines of a shape whose faces and edges have their numbers from its own maps.
void add(const TopoDS_Shape& shape, double deflection, double angle, Mesh* mesh) {
    Bnd_Box box;
    BRepBndLib::Add(shape, box, Standard_False);
    if (box.IsVoid() || box.IsOpen()) return;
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
}

// Bodies that did not change are not cut into triangles again. A body that only stands somewhere else is the same one.
struct Known { TopoDS_Shape solid; double deflection, angle; std::shared_ptr<const Mesh> mesh; };
constexpr size_t kMost = 900000; // corners of triangles, about 25 MB
std::mutex g_lock;
std::list<Known> g_known; // the last used one is the first

std::shared_ptr<const Mesh> meshOf(const TopoDS_Shape& solid, double deflection, double angle) {
    {
        const std::lock_guard<std::mutex> lock(g_lock);
        for (auto k = g_known.begin(); k != g_known.end(); ++k) if (k->solid.IsEqual(solid) && k->deflection == deflection && k->angle == angle) {
            g_known.splice(g_known.begin(), g_known, k);
            return k->mesh;
        }
    }
    auto mesh = std::make_shared<Mesh>();
    add(solid, deflection, angle, mesh.get());
    const std::lock_guard<std::mutex> lock(g_lock);
    g_known.push_front({solid, deflection, angle, mesh});
    size_t all = 0;
    for (auto k = g_known.begin(); k != g_known.end();) { all += k->mesh->triangles.size() + 1000; k = all > kMost && k != g_known.begin() ? g_known.erase(k) : std::next(k); }
    return mesh;
}
} // namespace

static std::shared_ptr<const Mesh> build(const TopoDS_Shape& shape, double deflection, double angle) {
    auto mesh = std::make_shared<Mesh>();
    if (shape.IsNull()) return mesh;
    TopTools_IndexedMapOfShape faces, edges, solids;
    TopExp::MapShapes(shape, TopAbs_SOLID, solids);
    if (solids.IsEmpty() || TopExp_Explorer(shape, TopAbs_FACE, TopAbs_SOLID).More()) {
        add(shape, deflection, angle, mesh.get());
        mesh->bodies.push_back({0, int(mesh->triangles.size()), 0, int(mesh->segments.size()), {}});
    }
    else {
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        for (int i = 1; i <= solids.Extent(); ++i) {
            const auto part = meshOf(solids(i).Located(TopLoc_Location()), deflection, angle);
            const gp_Trsf t = solids(i).Location().Transformation();
            const bool here = t.Form() == gp_Identity;
            TopTools_IndexedMapOfShape f, e;
            TopExp::MapShapes(solids(i), TopAbs_FACE, f);
            TopExp::MapShapes(solids(i), TopAbs_EDGE, e);
            std::vector<std::uint32_t> face{0}, edge{0};
            for (int k = 1; k <= f.Extent(); ++k) face.push_back(std::uint32_t(faces.FindIndex(f(k))));
            for (int k = 1; k <= e.Extent(); ++k) edge.push_back(std::uint32_t(edges.FindIndex(e(k))) | kEdgeBit);
            float m[3][4];
            for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) m[r][c] = float(t.Value(r + 1, c + 1));
            const auto move = [&](float* p, float w) {
                const float x = p[0], y = p[1], z = p[2];
                for (int r = 0; r < 3; ++r) p[r] = m[r][0] * x + m[r][1] * y + m[r][2] * z + m[r][3] * w;
            };
            mesh->triangles.reserve(mesh->triangles.size() + part->triangles.size());
            mesh->segments.reserve(mesh->segments.size() + part->segments.size());
            mesh->bodies.push_back({int(mesh->triangles.size()), int(part->triangles.size()), int(mesh->segments.size()), int(part->segments.size()), {}});
            for (TriVertex v : part->triangles) { v.id = face[v.id]; if (!here) { move(v.p, 1); move(v.n, 0); } mesh->triangles.push_back(v); }
            for (Segment l : part->segments) { l.id = edge[l.id & ~kEdgeBit]; if (!here) { move(l.a, 1); move(l.b, 1); } mesh->segments.push_back(l); }
        }
    }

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
