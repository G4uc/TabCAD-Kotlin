#include "Body.h"
#include <BOPTools_AlgoTools3D.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <IntTools_Context.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace tabcad {
namespace {
// Is `p`, a point of a new face of type `type`, on this old face?
bool isOn(const TopoDS_Face& old, GeomAbs_SurfaceType type, const gp_Pnt& p) {
    if (BRepAdaptor_Surface(old, Standard_False).GetType() != type) return false;
    GeomAPI_ProjectPointOnSurf on(p, BRep_Tool::Surface(old));
    if (on.NbPoints() < 1 || on.LowerDistance() > 1e-5) return false;
    return BRepClass_FaceClassifier(old, p, 1e-5).State() != TopAbs_OUT;
}
}

void FaceNames::add(const Body& body) {
    TopTools_IndexedMapOfShape faces;
    if (!body.empty()) TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent() && size_t(i) <= body.names.size(); ++i) set(faces(i), body.names[size_t(i - 1)]);
}

std::string shortened(const std::string& name) {
    if (name.size() <= 24) return name;
    std::uint64_t h = 14695981039346656037ull;
    for (unsigned char c : name) h = (h ^ c) * 1099511628211ull;
    char b[20];
    std::snprintf(b, sizeof b, "~%016llx", static_cast<unsigned long long>(h));
    return b;
}

Body baseBody(const TopoDS_Shape& shape, const std::string& step) {
    Body b{shape, {}};
    TopTools_IndexedMapOfShape faces;
    if (!shape.IsNull()) TopExp::MapShapes(shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) b.names.push_back(step + ":" + std::to_string(i));
    return b;
}

Body nameBody(const TopoDS_Shape& shape, const FaceNames& known, const Body& before, const std::string& step) {
    Body b{shape, {}};
    TopTools_IndexedMapOfShape faces, old;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    if (!before.empty()) TopExp::MapShapes(before.shape, TopAbs_FACE, old);
    b.names.resize(size_t(faces.Extent()));
    std::vector<int> unnamed;
    for (int i = 1; i <= faces.Extent(); ++i) {
        std::string& name = b.names[size_t(i - 1)];
        if (const auto* n = known.find(faces(i))) { name = *n; continue; }
        const TopoDS_Face face = TopoDS::Face(faces(i));
        const auto type = BRepAdaptor_Surface(face, Standard_False).GetType();
        const gp_Pnt p = middle(face);
        for (int k = 1; k <= old.Extent() && name.empty() && size_t(k) <= before.names.size(); ++k)
            if (isOn(TopoDS::Face(old(k)), type, p)) name = before.names[size_t(k - 1)];
        if (name.empty()) unnamed.push_back(i);
    }
    if (unnamed.empty()) return b;
    TopTools_IndexedDataMapOfShapeListOfShape owners;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, owners);
    while (!unnamed.empty()) { // new faces: what are they between?
        std::vector<std::pair<int, std::string>> found;
        std::vector<int> rest;
        for (int i : unnamed) {
            std::vector<std::string> beside;
            for (TopExp_Explorer e(faces(i), TopAbs_EDGE); e.More(); e.Next())
                for (const auto& f : owners.FindFromKey(e.Current())) if (const auto& n = b.names[size_t(faces.FindIndex(f) - 1)]; !n.empty()) beside.push_back(n);
            std::sort(beside.begin(), beside.end());
            beside.erase(std::unique(beside.begin(), beside.end()), beside.end());
            std::string all;
            for (const auto& n : beside) all += "/" + n;
            if (all.empty()) rest.push_back(i); else found.push_back({i, step + ":" + shortened(all)});
        }
        if (found.empty()) { for (int i : rest) b.names[size_t(i - 1)] = step + ":new"; break; }
        for (auto& [i, n] : found) b.names[size_t(i - 1)] = std::move(n);
        unnamed = std::move(rest);
    }
    return b;
}

std::string edgeName(const Body& body, const TopoDS_Edge& edge) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    std::vector<std::string> beside;
    for (int i = 1; i <= faces.Extent(); ++i)
        for (TopExp_Explorer e(faces(i), TopAbs_EDGE); e.More(); e.Next()) if (e.Current().IsSame(edge)) beside.push_back(body.names[size_t(i - 1)]);
    std::sort(beside.begin(), beside.end());
    std::string name;
    for (const auto& n : beside) name += (name.empty() ? "" : "|") + n;
    return name;
}

gp_Pnt middle(const TopoDS_Edge& edge) {
    const BRepAdaptor_Curve c(edge);
    return c.Value((c.FirstParameter() + c.LastParameter()) / 2);
}
gp_Pnt middle(const TopoDS_Face& face) {
    gp_Pnt p;
    gp_Pnt2d uv;
    Handle(IntTools_Context) context = new IntTools_Context;
    if (BOPTools_AlgoTools3D::PointInFace(face, p, uv, context) == 0) return p;
    GProp_GProps props;
    BRepGProp::SurfaceProperties(face, props);
    return props.CentreOfMass();
}

TopoDS_Face findFace(const Body& body, const std::string& name, const gp_Pnt& near) {
    TopoDS_Face best;
    if (body.empty()) return best;
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    std::vector<int> found;
    for (int i = 1; i <= faces.Extent() && size_t(i) <= body.names.size(); ++i) if (body.names[size_t(i - 1)] == name) found.push_back(i);
    double nearest = 1e300;
    for (int i : found) {
        const double d = found.size() == 1 ? 0 : middle(TopoDS::Face(faces(i))).Distance(near);
        if (d < nearest) { nearest = d; best = TopoDS::Face(faces(i)); }
    }
    return best;
}
TopoDS_Edge findEdge(const Body& body, const std::string& name, const gp_Pnt& near) {
    TopoDS_Edge best;
    if (body.empty()) return best;
    TopTools_IndexedMapOfShape faces;
    TopTools_IndexedDataMapOfShapeListOfShape owners;
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, owners);
    double nearest = 1e300;
    for (int i = 1; i <= owners.Extent(); ++i) {
        std::vector<std::string> beside;
        for (const auto& f : owners(i)) beside.push_back(body.names[size_t(faces.FindIndex(f) - 1)]);
        std::sort(beside.begin(), beside.end());
        std::string n;
        for (const auto& b : beside) n += (n.empty() ? "" : "|") + b;
        const TopoDS_Edge edge = TopoDS::Edge(owners.FindKey(i));
        if (n != name || BRep_Tool::Degenerated(edge)) continue;
        const double d = middle(edge).Distance(near);
        if (d < nearest) { nearest = d; best = edge; }
    }
    return best;
}

std::vector<Solids> solidsOf(const Body& body) {
    std::vector<Solids> all;
    if (body.empty()) return all;
    TopTools_IndexedMapOfShape faces, solids;
    TopExp::MapShapes(body.shape, TopAbs_FACE, faces);
    TopExp::MapShapes(body.shape, TopAbs_SOLID, solids);
    for (int i = 1; i <= solids.Extent(); ++i) {
        Solids s;
        for (TopExp_Explorer f(solids(i), TopAbs_FACE); f.More(); f.Next()) s.steps.push_back(std::atoi(body.names[size_t(faces.FindIndex(f.Current()) - 1)].c_str()));
        std::sort(s.steps.begin(), s.steps.end());
        s.steps.erase(std::unique(s.steps.begin(), s.steps.end()), s.steps.end());
        const std::string key = "b" + std::to_string(s.steps.empty() ? 0 : s.steps[0]);
        s.key = key;
        for (int n = 2; std::any_of(all.begin(), all.end(), [&](const Solids& o) { return o.key == s.key; }); ++n) s.key = key + "." + std::to_string(n);
        all.push_back(std::move(s));
    }
    return all;
}
std::vector<std::string> bodyKeys(const Body& body) {
    std::vector<std::string> keys;
    for (auto& s : solidsOf(body)) keys.push_back(std::move(s.key));
    return keys;
}
Body together(const Body& a, const Body& b) {
    if (a.empty() || b.empty()) return a.empty() ? b : a;
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    FaceNames known;
    for (const Body* k : {&a, &b}) { for (TopExp_Explorer s(k->shape, TopAbs_SOLID); s.More(); s.Next()) builder.Add(all, s.Current()); known.add(*k); }
    Body out{onlySolids(all), {}};
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) { const auto* n = known.find(faces(i)); out.names.push_back(n ? *n : "0:?"); }
    return out;
}
Body without(const Body& body, const std::vector<std::string>& gone) {
    const auto keys = bodyKeys(body);
    TopTools_IndexedMapOfShape solids;
    if (!body.empty()) TopExp::MapShapes(body.shape, TopAbs_SOLID, solids);
    TopoDS_Compound rest;
    BRep_Builder builder;
    builder.MakeCompound(rest);
    size_t kept = 0;
    for (size_t i = 0; i < keys.size(); ++i) if (std::find(gone.begin(), gone.end(), keys[i]) == gone.end()) { builder.Add(rest, solids(int(i) + 1)); ++kept; }
    if (kept == keys.size()) return body;
    Body out{onlySolids(rest), {}};
    if (out.shape.IsNull()) return out;
    FaceNames names;
    names.add(body);
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) { const auto* n = names.find(faces(i)); out.names.push_back(n ? *n : "0:?"); }
    return out;
}

double volumeOf(const TopoDS_Shape& shape) {
    GProp_GProps p;
    if (!shape.IsNull()) BRepGProp::VolumeProperties(shape, p);
    return p.Mass();
}
TopoDS_Shape onlySolids(const TopoDS_Shape& shape) {
    if (shape.IsNull()) return shape;
    TopTools_IndexedMapOfShape solids;
    TopExp::MapShapes(shape, TopAbs_SOLID, solids);
    if (solids.Extent() == 0) return {};
    if (solids.Extent() == 1) return solids(1);
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    for (int i = 1; i <= solids.Extent(); ++i) builder.Add(all, solids(i));
    return all;
}

} // namespace tabcad
