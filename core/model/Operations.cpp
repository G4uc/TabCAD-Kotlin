#include "Operations.h"
#include "Shell.h"
#include "Taper.h"
#include "Thread.h"
#include "core/kernel/Fillet.h"
#include "core/sketch/Bent.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRepTools_History.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Ellipse.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColgp_Array1OfPnt.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Shell.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <ShapeFix_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Cone.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Torus.hxx>
#include <map>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
Outcome failed(const std::string& why) { return {{}, why}; }

struct Solid { TopoDS_Shape shape; FaceNames names; };

// Runs an operation; whatever the kernel throws becomes `sorry`.
template <class F> Outcome guarded(const char* sorry, F f) {
    try { return f(); } catch (const Standard_Failure&) { return failed(sorry); }
}
gp_Pnt centreOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::VolumeProperties(s, p);
    return p.CentreOfMass();
}
bool sound(const TopoDS_Shape& s) { return !s.IsNull() && BRepCheck_Analyzer(s).IsValid() && volumeOf(s) > 1e-9; }

template <class Op> void follow(Op& op, const Body& from, FaceNames& to) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(from.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const auto& changed = op.Modified(faces(i));
        if (changed.IsEmpty()) { if (!op.IsDeleted(faces(i))) to.set(faces(i), from.names[size_t(i - 1)]); }
        else for (const auto& f : changed) to.set(f, from.names[size_t(i - 1)]);
    }
}
// Joins faces that continue each other, but keeps every edge that was in the body before.
// Edges of `loose` may go too.
TopoDS_Shape merged(const TopoDS_Shape& shape, const Body& before, FaceNames& names, const TopoDS_Shape& loose = {}) {
    try {
        ShapeUpgrade_UnifySameDomain unify(shape, Standard_True, Standard_True, Standard_False);
        TopTools_IndexedMapOfShape edges, old, may;
        if (!loose.IsNull()) TopExp::MapShapes(loose, TopAbs_EDGE, may);
        TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        if (!before.empty()) TopExp::MapShapes(before.shape, TopAbs_EDGE, old);
        for (int i = 1; i <= edges.Extent(); ++i) if (old.Contains(edges(i)) && !may.Contains(edges(i))) unify.KeepShape(edges(i));
        // Walls made of straight lines are never one with their neighbour, and the kernel can crash when it tries.
        for (TopExp_Explorer f(shape, TopAbs_FACE); f.More(); f.Next()) if (BRepAdaptor_Surface(TopoDS::Face(f.Current())).GetType() == GeomAbs_BSplineSurface)
            for (TopExp_Explorer e(f.Current(), TopAbs_EDGE); e.More(); e.Next()) unify.KeepShape(e.Current());
        unify.Build();
        const TopoDS_Shape result = unify.Shape();
        if (result.IsNull() || !BRepCheck_Analyzer(result).IsValid() || std::abs(volumeOf(result) - volumeOf(shape)) > 1e-6 * std::abs(volumeOf(shape))) return shape;
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(shape, TopAbs_FACE, faces);
        std::vector<std::pair<std::string, TopoDS_Shape>> to; // of joined faces the first name in order stays
        for (int i = 1; i <= faces.Extent(); ++i) if (const auto* n = names.find(faces(i))) for (const auto& f : unify.History()->Modified(faces(i))) to.push_back({*n, f});
        std::stable_sort(to.begin(), to.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [n, f] : to) names.set(f, n);
        return result;
    } catch (const Standard_Failure&) {
        return shape;
    }
}

// Solids that keep clear of each other need no boolean operation, which takes most of the time while an arrow is pulled.
bool apart(const std::vector<Solid>& solids) {
    constexpr double kClear = 1e-4; // far more than the tolerance of any corner
    std::map<std::string, size_t> walls; // areas side by side have a curve of the sketch in common, which is quickly seen
    for (size_t i = 0; i < solids.size(); ++i) for (TopExp_Explorer f(solids[i].shape, TopAbs_FACE); f.More(); f.Next())
        if (const auto* n = solids[i].names.find(f.Current()); n && n->find(":start") == std::string::npos && n->find(":end") == std::string::npos && walls.emplace(*n, i).first->second != i) return false;
    std::vector<Bnd_Box> boxes(solids.size());
    for (size_t i = 0; i < solids.size(); ++i) { BRepBndLib::Add(solids[i].shape, boxes[i], Standard_False); boxes[i].Enlarge(kClear); }
    for (size_t i = 0; i < solids.size(); ++i) for (size_t k = i + 1; k < solids.size(); ++k) {
        if (boxes[i].IsOut(boxes[k])) continue;
        const BRepExtrema_DistShapeShape gap(solids[i].shape, solids[k].shape);
        if (!gap.IsDone() || gap.InnerSolution() || gap.Value() < kClear) return false;
    }
    return true;
}

Outcome combine(const Body& in, std::vector<Solid> made, Combine how, const std::string& step, const TopoDS_Shape& loose = {}) {
    FaceNames names;
    TopTools_ListOfShape tools;
    Body tool; // all of them, for their names
    for (auto& m : made) {
        m.shape = onlySolids(m.shape);
        if (m.shape.IsNull()) return failed("The profile makes no solid.");
        if (volumeOf(m.shape) < 0) m.shape.Reverse();
        if (!sound(m.shape)) return failed("The result would touch or cross itself.");
        tools.Append(m.shape);
    }
    if (in.empty() && (how == Combine::Cut || how == Combine::Intersect)) return failed("There is no body yet. Use Join or New Body.");
    // Several tools become one, which also drops the walls between them.
    if (tools.Extent() > 1 && apart(made)) {
        FaceNames all;
        TopoDS_Compound each;
        BRep_Builder builder;
        builder.MakeCompound(each);
        for (const auto& m : made) {
            all.add(nameBody(m.shape, m.names, {}, step));
            for (TopExp_Explorer s(m.shape, TopAbs_SOLID); s.More(); s.Next()) builder.Add(each, s.Current());
        }
        tool = nameBody(onlySolids(merged(each, {}, all)), all, {}, step);
    } else if (tools.Extent() > 1) {
        BRepAlgoAPI_Fuse fuse;
        TopTools_ListOfShape first, rest;
        for (const auto& t : tools) (first.IsEmpty() ? first : rest).Append(t);
        fuse.SetArguments(first);
        fuse.SetTools(rest);
        fuse.Build();
        if (!fuse.IsDone() || !sound(fuse.Shape())) return failed("The profiles cannot be joined.");
        FaceNames all;
        for (const auto& m : made) follow(fuse, nameBody(m.shape, m.names, {}, step), all);
        const TopoDS_Shape one = onlySolids(merged(fuse.Shape(), {}, all));
        double sum = 0, most = 0;
        for (const auto& m : made) { const double v = volumeOf(m.shape); sum += v; most = std::max(most, v); }
        if (const double v = volumeOf(one); !sound(one) || v > sum * (1 + 1e-6) || v < most * (1 - 1e-6)) return failed("The profiles cannot be joined.");
        tool = nameBody(one, all, {}, step);
    } else tool = nameBody(made[0].shape, made[0].names, {}, step);
    if (in.empty()) return {tool, {}};

    if (how == Combine::NewBody) {
        names.add(in);
        names.add(tool);
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        for (const Body* b : std::initializer_list<const Body*>{&in, &tool}) for (TopExp_Explorer s(b->shape, TopAbs_SOLID); s.More(); s.Next()) builder.Add(all, s.Current());
        return {nameBody(all, names, in, step), {}};
    }
    // Every body stays one of its own: only those that the tool touches take part.
    TopTools_ListOfShape cutters;
    for (TopExp_Explorer s(tool.shape, TopAbs_SOLID); s.More(); s.Next()) cutters.Append(s.Current());
    TopTools_IndexedMapOfShape bodies;
    TopExp::MapShapes(in.shape, TopAbs_SOLID, bodies);
    std::vector<TopoDS_Shape> parts;
    std::vector<bool> touched;
    for (int i = 1; i <= bodies.Extent(); ++i) {
        parts.push_back(bodies(i));
        if (bodies.Extent() == 1) { touched.push_back(true); break; }
        const BRepExtrema_DistShapeShape gap(bodies(i), tool.shape);
        touched.push_back(gap.IsDone() && gap.Value() < 1e-6);
    }
    const double before = volumeOf(in.shape);
    const auto run = [&](const TopTools_ListOfShape& on, TopoDS_Shape& result) -> std::string {
        BRepAlgoAPI_Fuse fuse;
        BRepAlgoAPI_Cut cut;
        BRepAlgoAPI_Common common;
        BRepAlgoAPI_BooleanOperation& op = how == Combine::Join ? static_cast<BRepAlgoAPI_BooleanOperation&>(fuse) : how == Combine::Cut ? static_cast<BRepAlgoAPI_BooleanOperation&>(cut) : common;
        op.SetArguments(on);
        op.SetTools(cutters);
        op.Build();
        if (!op.IsDone() || op.HasErrors()) return "The shapes cannot be combined.";
        result = onlySolids(op.Shape());
        if (result.IsNull()) return {};
        if (!sound(result)) return "The shapes cannot be combined.";
        follow(op, in, names);
        follow(op, tool, names);
        result = onlySolids(merged(result, in, names, loose));
        return {};
    };
    if (how == Combine::Join) {
        TopTools_ListOfShape on;
        size_t first = parts.size();
        for (size_t i = 0; i < parts.size(); ++i) if (touched[i]) { on.Append(parts[i]); first = std::min(first, i); }
        if (on.IsEmpty()) { names.add(tool); parts.push_back(tool.shape); }
        else {
            TopoDS_Shape result;
            if (const auto e = run(on, result); !e.empty() || result.IsNull()) return failed(e.empty() ? "The shapes cannot be combined." : e);
            for (size_t i = 0; i < parts.size(); ++i) if (touched[i]) parts[i] = i == first ? result : TopoDS_Shape();
        }
    } else for (size_t i = 0; i < parts.size(); ++i) if (touched[i]) {
        TopTools_ListOfShape on;
        on.Append(parts[i]);
        TopoDS_Shape result;
        if (const auto e = run(on, result); !e.empty()) return failed(e);
        parts[i] = result;
    }
    names.add(in);
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    int solids = 0;
    for (const auto& p : parts) if (!p.IsNull()) for (TopExp_Explorer s(p, TopAbs_SOLID); s.More(); s.Next()) { builder.Add(all, s.Current()); ++solids; }
    if (!solids) return failed(how == Combine::Cut ? "Nothing would be left of the body." : "The shapes do not touch.");
    const TopoDS_Shape result = onlySolids(all);
    const double after = volumeOf(result);
    if (how == Combine::Cut && std::abs(before - after) < 1e-7 * before) return failed("The cut does not reach the body.");
    if (how == Combine::Intersect && std::none_of(touched.begin(), touched.end(), [](bool t) { return t; })) return failed("The shapes do not touch.");
    if (how == Combine::Join && after < before * (1 - 1e-7)) return failed("The shapes cannot be combined.");
    return {nameBody(result, names, in, step), {}};
}

// Moves a profile before it is used; the names of its edges move along.
template <class Trsf> ProfileFace moved(const ProfileFace& p, const Trsf& t) {
    BRepBuilderAPI_Transform move(p.face, t, Standard_True);
    ProfileFace r{TopoDS::Face(move.Shape()), p.up, {}};
    for (const auto& [e, n] : p.edges) r.edges.push_back({move.ModifiedShape(e), n});
    return r;
}
// The side faces that each edge of the profile made
template <class Op> void nameSides(Op& op, const ProfileFace& p, const std::string& step, FaceNames& names) {
    for (const auto& [e, n] : p.edges) for (const auto& f : op.Generated(e)) if (f.ShapeType() == TopAbs_FACE) names.set(f, step + ":" + n);
}
void nameAll(const TopoDS_Shape& shape, const std::string& name, FaceNames& names) {
    for (TopExp_Explorer f(shape, TopAbs_FACE); f.More(); f.Next()) names.set(f.Current(), name);
}

double pathGap(const TopoDS_Wire& path, const gp_Pnt& p, bool end) {
    TopoDS_Vertex a, b;
    TopExp::Vertices(path, a, b);
    return a.IsNull() ? 1e300 : BRep_Tool::Pnt(end ? b : a).Distance(p);
}
} // namespace

gp_Pnt place(const gp_Ax3& plane, Dot p) { return plane.Location().Translated(gp_Vec(plane.XDirection()) * p.x + gp_Vec(plane.YDirection()) * p.y); }
Dot flat(const gp_Ax3& plane, const gp_Pnt& p) {
    const gp_Vec v(plane.Location(), p);
    return {v.Dot(plane.XDirection()), v.Dot(plane.YDirection())};
}

// An ellipse or a spline for the kernel, between two values of `t`. `from` and `to` become its parameters.
static Handle(Geom_Curve) bentCurve(const Bent& b, const gp_Ax3& plane, double& from, double& to) {
    if (b.round()) { // its first axis has to be the longer one
        const bool turned = size(b.v()) > size(b.u());
        const Dot x = turned ? b.v() : b.u();
        const gp_Vec along(place(plane, {0, 0}), place(plane, x));
        const double more = b.start() - (turned ? 90 : 0);
        from = (from + more) * kPi / 180;
        to = (to + more) * kPi / 180;
        return new Geom_Ellipse(gp_Ax2(place(plane, b.centre()), plane.Direction(), gp_Dir(along)), size(x), size(turned ? b.u() : b.v()));
    }
    std::vector<Dot> p;
    std::vector<double> k;
    b.poles(from, to, p, k);
    TColgp_Array1OfPnt poles(1, int(p.size()));
    for (size_t i = 0; i < p.size(); ++i) poles(int(i) + 1) = place(plane, p[i]);
    TColStd_Array1OfReal knots(1, int(k.size()));
    TColStd_Array1OfInteger times(1, int(k.size()));
    for (size_t i = 0; i < k.size(); ++i) { knots(int(i) + 1) = k[i]; times(int(i) + 1) = i && i + 1 < k.size() ? 1 : 4; }
    from = k.front();
    to = k.back();
    return new Geom_BSplineCurve(poles, knots, times, 3);
}

TopoDS_Edge curveEdge(const Sketch& s, const SketchCurve& c, const gp_Ax3& plane) {
    if (c.kind == CurveKind::Line) return BRepBuilderAPI_MakeEdge(place(plane, s.at(c.a)), place(plane, s.at(c.b)));
    if (isBent(c)) {
        double from = 0, to = sweep(s, c);
        const Handle(Geom_Curve) curve = bentCurve(*bentOf(s, c), plane, from, to);
        return BRepBuilderAPI_MakeEdge(curve, from, to);
    }
    const gp_Circ circle(gp_Ax2(place(plane, s.at(c.c)), plane.Direction(), plane.XDirection()), c.r);
    if (c.kind == CurveKind::Circle) return BRepBuilderAPI_MakeEdge(circle);
    const Dot d = s.at(c.a) - s.at(c.c);
    const double from = std::atan2(d.y, d.x);
    return BRepBuilderAPI_MakeEdge(circle, from, from + sweep(s, c) * kPi / 180);
}

ProfileFace profileFace(const Sketch& s, const Region& r, const gp_Ax3& plane) {
    ProfileFace out;
    out.up = plane.Direction();
    const auto wireOf = [&](const Loop& loop) {
        std::vector<TopoDS_Vertex> corners;
        BRep_Builder builder;
        for (const auto& p : loop) {
            TopoDS_Vertex v;
            builder.MakeVertex(v, place(plane, p.a), 2e-6); // ends may be up to 1e-6 apart
            corners.push_back(v);
        }
        BRepBuilderAPI_MakeWire wire;
        for (size_t i = 0; i < loop.size(); ++i) {
            const Piece& p = loop[i];
            const auto& c = *s.curve(p.curve);
            const TopoDS_Vertex a = corners[i], b = corners[(i + 1) % loop.size()];
            TopoDS_Edge e;
            if (c.kind == CurveKind::Line) e = BRepBuilderAPI_MakeEdge(a, b);
            else if (isBent(c)) {
                const bool forward = p.to > p.from;
                double u = std::min(p.from, p.to), v = std::max(p.from, p.to);
                const Handle(Geom_Curve) curve = bentCurve(*bentOf(s, c), plane, u, v);
                e = BRepBuilderAPI_MakeEdge(curve, forward ? a : b, forward ? b : a, u, v);
                if (!forward) e.Reverse();
            }
            else {
                const double start = c.kind == CurveKind::Arc ? std::atan2(s.at(c.a).y - s.at(c.c).y, s.at(c.a).x - s.at(c.c).x) : 0;
                const bool forward = p.to > p.from;
                const gp_Ax2 ax(place(plane, s.at(c.c)), plane.Direction(), plane.XDirection());
                const double u = start + std::min(p.from, p.to) * kPi / 180, v = start + std::max(p.from, p.to) * kPi / 180;
                const Handle(Geom_Circle) circle = new Geom_Circle(ax, c.r);
                e = BRepBuilderAPI_MakeEdge(circle, forward ? a : b, forward ? b : a, u, v);
                if (!forward) e.Reverse();
            }
            wire.Add(e);
            out.edges.push_back({wire.Edge(), "c" + std::to_string(p.curve)});
        }
        return wire.Wire();
    };
    BRepBuilderAPI_MakeFace face(gp_Pln(plane), wireOf(r.outer), Standard_True);
    for (const auto& h : r.holes) face.Add(wireOf(h));
    out.face = face.Face();
    return out;
}

bool profileFace(const Body& body, const TopoDS_Face& face, ProfileFace& out) {
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() != GeomAbs_Plane) return false;
    out.face = face;
    out.up = surface.Plane().Axis().Direction();
    if (!surface.Plane().Direct()) out.up.Reverse();
    if (face.Orientation() == TopAbs_REVERSED) out.up.Reverse();
    out.edges.clear();
    for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) out.edges.push_back({e.Current(), shortened("e" + edgeName(body, TopoDS::Edge(e.Current())))});
    return true;
}

Outcome extrude(const Body& in, const std::vector<ProfileFace>& profiles, double from, double to, Combine how, const std::string& step, double taper) {
    if (profiles.empty()) return failed("Select a profile first.");
    if (std::abs(to - from) < 1e-4) return failed("The distance is zero.");
    if (std::abs(taper) > 80) return failed("The taper angle can be from -80 to 80 degrees.");
    const bool tapers = std::abs(taper) > 1e-6;
    const char* sorry = tapers ? "This taper angle is not possible here. Try a smaller one or a shorter distance." : "This profile cannot be extruded.";
    return guarded(sorry, [&]() -> Outcome {
        std::vector<Solid> made;
        const auto add = [&](const ProfileFace& p, double from, double to) {
            gp_Trsf t;
            t.SetTranslation(gp_Vec(p.up) * from);
            const ProfileFace start = moved(p, t);
            Solid own; // with tapered walls made here
            if (tapers) {
                const Tapered t = taperedPrism(start, to > from ? p.up : p.up.Reversed(), std::abs(to - from), std::tan(taper * kPi / 180) * std::abs(to - from));
                if (t.known && (t.shape.IsNull() || !sound(t.shape))) return false;
                own.shape = t.shape;
                for (const auto& [f, n] : t.names) own.names.set(f, step + ":" + n);
                if (t.known && (t.exact || t.hard)) { made.push_back(std::move(own)); return true; }
            }
            BRepPrimAPI_MakePrism prism(start.face, gp_Vec(p.up) * (to - from));
            Solid s{prism.Shape(), {}};
            nameAll(prism.FirstShape(), step + ":start", s.names);
            nameAll(prism.LastShape(), step + ":end", s.names);
            nameSides(prism, start, step, s.names);
            if (tapers) { // the profile keeps its size, the far end grows with a positive angle
                const auto drafted = [&] {
                    const gp_Dir way = to > from ? p.up : p.up.Reversed();
                    BRepOffsetAPI_DraftAngle draft(s.shape);
                    const gp_Pln neutral(middle(start.face), way);
                    for (const auto& [e, n] : start.edges) for (const auto& f : prism.Generated(e)) if (f.ShapeType() == TopAbs_FACE) {
                        draft.Add(TopoDS::Face(f), way, -taper * kPi / 180, neutral);
                        if (!draft.AddDone()) return false;
                    }
                    draft.Build();
                    if (!draft.IsDone() || !sound(onlySolids(draft.Shape())) || BRepExtrema_DistShapeShape(draft.Shape(), start.face).Value() > 1e-6) return false;
                    FaceNames names;
                    follow(draft, nameBody(s.shape, s.names, {}, step), names);
                    s = {draft.Shape(), names};
                    return true;
                };
                bool done = false;
                try { done = drafted(); } catch (const Standard_Failure&) {}
                if (!done && own.shape.IsNull()) return false;
                if (!done) s = std::move(own);
            }
            made.push_back(std::move(s));
            return true;
        };
        for (const auto& p : profiles) {
            const bool both = tapers && from < -1e-9 && to > 1e-9; // each side tapers away from the profile
            if (both ? !add(p, 0, to) || !add(p, 0, from) : !(std::abs(to) < std::abs(from) ? add(p, to, from) : add(p, from, to))) return failed(sorry);
        }
        return combine(in, std::move(made), how, step);
    });
}

Outcome revolve(const Body& in, const std::vector<ProfileFace>& profiles, const gp_Ax1& axis, double from, double to, Combine how, const std::string& step) {
    if (profiles.empty()) return failed("Select a profile first.");
    const double angle = to - from;
    if (std::abs(angle) < 0.01 || std::abs(angle) > 360 + 1e-9) return failed("The angle can be from 0.01 to 360 degrees.");
    const bool full = std::abs(angle) > 360 - 1e-9;
    for (const auto& p : profiles) {
        if (std::abs(gp_Vec(p.up).Dot(axis.Direction())) > 1e-6) return failed("The axis has to lie in the plane of the profile.");
        const gp_Vec side = gp_Vec(p.up).Crossed(axis.Direction());
        double low = 0, high = 0;
        for (TopExp_Explorer e(p.face, TopAbs_EDGE); e.More(); e.Next()) {
            const BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
            for (int i = 0; i <= 16; ++i) {
                const gp_Vec v(axis.Location(), c.Value(c.FirstParameter() + (c.LastParameter() - c.FirstParameter()) * i / 16));
                if (std::abs(v.Dot(p.up)) > 1e-5) return failed("The axis has to lie in the plane of the profile.");
                low = std::min(low, v.Dot(side));
                high = std::max(high, v.Dot(side));
            }
        }
        if (low < -1e-5 && high > 1e-5) return failed("The profile crosses the axis.");
    }
    return guarded("This profile cannot be revolved.", [&] {
        std::vector<Solid> made;
        for (const auto& p : profiles) {
            gp_Trsf t;
            t.SetRotation(axis, full ? 0 : from * kPi / 180);
            const ProfileFace start = moved(p, t);
            BRepPrimAPI_MakeRevol turn = full ? BRepPrimAPI_MakeRevol(start.face, axis) : BRepPrimAPI_MakeRevol(start.face, axis, angle * kPi / 180);
            Solid s{turn.Shape(), {}};
            if (!full) { nameAll(turn.FirstShape(), step + ":start", s.names); nameAll(turn.LastShape(), step + ":end", s.names); }
            nameSides(turn, start, step, s.names);
            made.push_back(std::move(s));
        }
        return combine(in, std::move(made), how, step);
    });
}

Outcome sweepAlong(const Body& in, const std::vector<ProfileFace>& profiles, const std::vector<TopoDS_Edge>& path, Combine how, const std::string& step) {
    if (profiles.empty()) return failed("Select a profile first.");
    if (path.empty()) return failed("Select a path.");
    return guarded("The profile cannot follow this path.", [&]() -> Outcome {
        BRepBuilderAPI_MakeWire connect;
        TopTools_ListOfShape edges;
        for (const auto& e : path) edges.Append(e);
        connect.Add(edges);
        if (!connect.IsDone()) return failed("The parts of the path are not connected.");
        TopoDS_Wire spine = connect.Wire();
        int used = 0;
        for (BRepTools_WireExplorer e(spine); e.More(); e.Next()) ++used;
        if (used != int(path.size())) return failed("The path must be one line without branches.");
        std::vector<Solid> made;
        for (const auto& p : profiles) {
            const gp_Pnt centre = middle(p.face);
            if (!spine.Closed() && pathGap(spine, centre, true) < pathGap(spine, centre, false)) spine.Reverse();
            const TopoDS_Wire outer = BRepTools::OuterWire(p.face);
            std::vector<TopoDS_Wire> wires{outer};
            for (TopoDS_Iterator w(p.face); w.More(); w.Next()) if (w.Value().ShapeType() == TopAbs_WIRE && !w.Value().IsSame(outer)) wires.push_back(TopoDS::Wire(w.Value()));
            Body whole;
            for (size_t i = 0; i < wires.size(); ++i) {
                BRepOffsetAPI_MakePipeShell pipe(spine);
                pipe.SetMode(Standard_False);
                pipe.SetTransitionMode(BRepBuilderAPI_RightCorner);
                pipe.Add(wires[i], Standard_False, Standard_False);
                if (!pipe.IsReady()) return failed("The profile cannot follow this path.");
                pipe.Build();
                if (!pipe.IsDone() || !pipe.MakeSolid()) return failed("The profile is too large for the bends of the path.");
                FaceNames names;
                if (!spine.Closed()) { nameAll(pipe.FirstShape(), step + ":start", names); nameAll(pipe.LastShape(), step + ":end", names); }
                nameSides(pipe, p, step, names);
                TopoDS_Shape solid = onlySolids(pipe.Shape());
                if (solid.IsNull()) return failed("The profile cannot follow this path.");
                if (volumeOf(solid) < 0) solid.Reverse();
                if (!sound(solid)) return failed("The profile is too large for the bends of the path.");
                if (i == 0) { whole = nameBody(solid, names, {}, step); continue; }
                const Outcome cut = combine(whole, {{solid, names}}, Combine::Cut, step);
                if (!cut.ok()) return cut;
                whole = cut.body;
            }
            FaceNames names;
            names.add(whole);
            made.push_back({whole.shape, names});
        }
        return combine(in, std::move(made), how, step);
    });
}

Outcome loft(const Body& in, const std::vector<ProfileFace>& profiles, bool ruled, Combine how, const std::string& step) {
    if (profiles.size() < 2) return failed("Select at least two profiles, one after the other.");
    return guarded("These profiles cannot be connected.", [&]() -> Outcome {
        BRepOffsetAPI_ThruSections through(Standard_True, ruled);
        for (const auto& p : profiles) {
            int wires = 0;
            for (TopoDS_Iterator w(p.face); w.More(); w.Next()) wires += w.Value().ShapeType() == TopAbs_WIRE;
            if (wires != 1) return failed("Profiles with holes cannot be connected yet.");
            through.AddWire(BRepTools::OuterWire(p.face));
        }
        through.Build();
        if (!through.IsDone()) return failed("These profiles cannot be connected.");
        Solid s{through.Shape(), {}};
        nameAll(through.FirstShape(), step + ":start", s.names);
        nameAll(through.LastShape(), step + ":end", s.names);
        for (const auto& [e, n] : profiles[0].edges) if (const TopoDS_Shape f = through.GeneratedFace(e); !f.IsNull() && f.ShapeType() == TopAbs_FACE) s.names.set(f, step + ":" + n);
        std::vector<Solid> made;
        made.push_back(std::move(s));
        return combine(in, std::move(made), how, step);
    });
}

Outcome shell(const Body& in, const std::vector<TopoDS_Face>& open, double thickness, const std::string& step) {
    if (in.empty()) return failed("There is no body yet.");
    if (open.empty()) return failed("Select the faces that should be open.");
    if (!(thickness > 0)) return failed("The thickness must be greater than zero.");
    return guarded("This thickness is not possible here. Try a smaller one.", [&]() -> Outcome {
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        FaceNames names, old;
        old.add(in);
        bool any = false;
        for (TopExp_Explorer s(in.shape, TopAbs_SOLID); s.More(); s.Next()) {
            TopTools_IndexedMapOfShape faces;
            TopExp::MapShapes(s.Current(), TopAbs_FACE, faces);
            TopTools_ListOfShape removed;
            for (const auto& f : open) if (faces.Contains(f)) removed.Append(f);
            if (removed.IsEmpty()) { builder.Add(all, s.Current()); continue; }
            const double before = volumeOf(s.Current());
            TopoDS_Shape hollow;
            // The kernel is fast, but beside rounded edges its walls can come out wrong. There they are cut out one by one.
            bool plain = true;
            for (int i = 1; i <= faces.Extent(); ++i) {
                const BRepAdaptor_Surface f(TopoDS::Face(faces(i)));
                plain = plain && (f.GetType() == GeomAbs_Plane || (f.GetType() == GeomAbs_Cylinder && f.LastUParameter() - f.FirstUParameter() > 2 * kPi - 1e-6));
            }
            const auto good = [&](const TopoDS_Shape& walls) { return !walls.IsNull() && sound(walls) && wallsAreRight(s.Current(), removed, walls, thickness); };
            if (!plain) if (hollow = wallsOf(s.Current(), removed, thickness); !good(hollow)) hollow = {};
            for (const auto join : {GeomAbs_Intersection, GeomAbs_Arc}) {
                if (!hollow.IsNull()) break;
                try {
                    BRepOffsetAPI_MakeThickSolid make;
                    make.MakeThickSolidByJoin(s.Current(), removed, -thickness, 1e-4, BRepOffset_Skin, Standard_False, Standard_False, join, Standard_True);
                    if (!make.IsDone()) continue;
                    const TopoDS_Shape result = onlySolids(make.Shape());
                    if (!sound(result) || volumeOf(result) >= before * (1 - 1e-7) || !wallsAreRight(s.Current(), removed, result, thickness)) continue;
                    hollow = result;
                    for (int i = 1; i <= faces.Extent(); ++i) if (const auto* n = old.find(faces(i)))
                        for (const auto& f : make.Generated(faces(i))) if (f.ShapeType() == TopAbs_FACE) names.set(f, step + ":" + shortened(*n));
                    break;
                } catch (const Standard_Failure&) {
                }
            }
            if (hollow.IsNull() && plain) if (hollow = wallsOf(s.Current(), removed, thickness); !good(hollow)) hollow = {};
            if (hollow.IsNull()) return failed("This thickness is not possible here. Try a smaller one.");
            if (volumeOf(hollow) >= before * (1 - 1e-7)) return failed("Nothing would be hollow with this thickness. Try a smaller one.");
            for (TopExp_Explorer h(hollow, TopAbs_SOLID); h.More(); h.Next()) builder.Add(all, h.Current());
            any = true;
        }
        if (!any) return failed("Select the faces that should be open.");
        names.add(in);
        return {nameBody(onlySolids(all), names, in, step), {}};
    });
}

std::vector<double> shellLimits(const TopoDS_Shape& in) {
    std::vector<double> v;
    for (TopExp_Explorer s(in, TopAbs_SOLID); s.More(); s.Next()) {
        std::vector<gp_Pln> planes;
        std::vector<gp_Cylinder> rounds;
        for (TopExp_Explorer x(s.Current(), TopAbs_FACE); x.More(); x.Next()) {
            const BRepAdaptor_Surface f(TopoDS::Face(x.Current()), Standard_False);
            if (f.GetType() == GeomAbs_Plane && planes.size() < 200) planes.push_back(f.Plane());
            if (f.GetType() == GeomAbs_Cylinder && rounds.size() < 200) rounds.push_back(f.Cylinder());
        }
        const auto add = [&](double d) { v.push_back(d); v.push_back(d / 2); };
        for (size_t i = 0; i < planes.size(); ++i) for (size_t k = i + 1; k < planes.size(); ++k)
            if (planes[i].Axis().Direction().IsParallel(planes[k].Axis().Direction(), 1e-6)) add(planes[i].Distance(planes[k].Location()));
        for (size_t i = 0; i < rounds.size(); ++i) {
            v.push_back(rounds[i].Radius());
            for (size_t k = i + 1; k < rounds.size(); ++k) if (rounds[i].Axis().IsCoaxial(rounds[k].Axis(), 1e-6, 1e-6)) add(std::abs(rounds[i].Radius() - rounds[k].Radius()));
        }
    }
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end(), [](double a, double b) { return b - a < 0.02; }), v.end());
    v.erase(v.begin(), std::find_if(v.begin(), v.end(), [](double d) { return d > 0.02; }));
    return v;
}

Outcome fillet(const Body& in, const std::vector<TopoDS_Edge>& edges, double radius, const std::string& step) {
    if (in.empty() || edges.empty()) return failed("Select an edge first.");
    const OpResult r = filletEdges(in.shape, edges, radius);
    if (!r.ok) return failed(r.error);
    FaceNames same;
    same.add(in);
    return {nameBody(r.shape, same, in, step), {}};
}

Outcome chamfer(const Body& in, const std::vector<TopoDS_Edge>& edges, double distance, const std::string& step) {
    if (in.empty() || edges.empty()) return failed("Select an edge first.");
    if (!(distance > 0)) return failed("The distance must be greater than zero.");
    const char* sorry = "This size is not possible for the selected edges. Try a smaller one.";
    return guarded(sorry, [&]() -> Outcome {
        BRepFilletAPI_MakeChamfer make(in.shape);
        for (const auto& e : edges) make.Add(distance, e);
        make.Build();
        if (!make.IsDone()) return failed(sorry);
        const TopoDS_Shape result = onlySolids(make.Shape());
        if (!sound(result) || std::abs(volumeOf(result) - volumeOf(in.shape)) < 1e-9) return failed(sorry);
        FaceNames same;
        same.add(in);
        return {nameBody(result, same, in, step), {}};
    });
}

namespace {
// The bodies that the faces belong to, by their keys
std::vector<std::string> owners(const Body& in, const std::vector<TopoDS_Face>& of) {
    std::vector<std::string> keys, all = bodyKeys(in);
    TopTools_IndexedMapOfShape solids;
    if (!in.empty()) TopExp::MapShapes(in.shape, TopAbs_SOLID, solids);
    for (int i = 1; i <= solids.Extent(); ++i) {
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(solids(i), TopAbs_FACE, faces);
        if (std::any_of(of.begin(), of.end(), [&](const TopoDS_Face& f) { return faces.Contains(f); })) keys.push_back(all[size_t(i - 1)]);
    }
    return keys;
}
// The bodies with these keys make room for `made`; the others keep their order, and so the keys of all stay the same.
Body replaced(const Body& in, const std::vector<std::string>& gone, const Body& made) {
    const auto keys = bodyKeys(in);
    TopTools_IndexedMapOfShape solids, faces;
    TopExp::MapShapes(in.shape, TopAbs_SOLID, solids);
    TopoDS_Compound all;
    BRep_Builder builder;
    builder.MakeCompound(all);
    bool placed = false;
    const auto put = [&] { if (!placed) for (TopExp_Explorer s(made.shape, TopAbs_SOLID); s.More(); s.Next()) builder.Add(all, s.Current()); placed = true; };
    for (size_t i = 0; i < keys.size(); ++i) if (std::find(gone.begin(), gone.end(), keys[i]) == gone.end()) builder.Add(all, solids(int(i) + 1)); else put();
    put();
    FaceNames known;
    known.add(in);
    known.add(made);
    Body out{onlySolids(all), {}};
    TopExp::MapShapes(out.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) { const auto* n = known.find(faces(i)); out.names.push_back(n ? *n : "0:?"); }
    return out;
}
Body only(const Body& in, const std::vector<std::string>& keys);
gp_Trsf turned(const gp_Pnt& around, const gp_Vec& degrees) {
    gp_Trsf x, y, z;
    x.SetRotation(gp_Ax1(around, gp::DX()), degrees.X() * kPi / 180);
    y.SetRotation(gp_Ax1(around, gp::DY()), degrees.Y() * kPi / 180);
    z.SetRotation(gp_Ax1(around, gp::DZ()), degrees.Z() * kPi / 180);
    return z * y * x;
}
gp_Trsf shifted(const gp_Vec& by) { gp_Trsf t; t.SetTranslation(by); return t; }
// The same geometry at another place: nothing to check or to cut into triangles again. New names when it is a copy.
Body placed(const Body& of, const gp_Trsf& where, bool copy, const std::string& step) {
    BRepBuilderAPI_Transform moved(of.shape, where, Standard_False);
    if (moved.Shape().IsNull()) return {};
    FaceNames names;
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(of.shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) names.set(moved.ModifiedShape(faces(i)), copy ? step + ":" + shortened(of.names[size_t(i - 1)]) : of.names[size_t(i - 1)]);
    return nameBody(onlySolids(moved.Shape()), names, {}, step);
}
Body only(const Body& in, const std::vector<std::string>& keys) {
    std::vector<std::string> others;
    for (const auto& k : bodyKeys(in)) if (std::find(keys.begin(), keys.end(), k) == keys.end()) others.push_back(k);
    return without(in, others);
}
// Puts the thread in the place of the smooth round face of the notch that was made for it. Only the outlines of the
// flat faces at its ends change, so nothing has to be intersected. Empty when the ends are of another kind.
Body threaded(const Body& notch, const ThreadSides& sides, const gp_Ax2& place, double smooth, double length, bool hole, const std::string& step) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(notch.shape, TopAbs_FACE, faces);
    TopTools_IndexedDataMapOfShapeListOfShape around;
    TopExp::MapShapesAndAncestors(notch.shape, TopAbs_EDGE, TopAbs_FACE, around);
    TopoDS_Shape old;
    for (int i = 1; i <= faces.Extent() && old.IsNull(); ++i) {
        const BRepAdaptor_Surface s(TopoDS::Face(faces(i)));
        if (s.GetType() != GeomAbs_Cylinder || std::abs(s.Cylinder().Radius() - smooth) > 1e-6 || std::abs(s.LastVParameter() - s.FirstVParameter() - length) > 1e-6) continue;
        const gp_Pnt middle = s.Cylinder().Axis().Location().Translated(gp_Vec(s.Cylinder().Axis().Direction()) * ((s.FirstVParameter() + s.LastVParameter()) / 2));
        if (middle.Distance(place.Location().Translated(gp_Vec(place.Direction()) * (length / 2))) < 1e-5) old = faces(i);
    }
    if (old.IsNull()) return {};
    gp_Trsf t;
    t.SetTransformation(gp_Ax3(place), gp_Ax3());
    BRepBuilderAPI_Transform there(sides.shell, t, Standard_True);
    BRep_Builder builder;
    std::vector<std::pair<TopoDS_Shape, TopoDS_Shape>> changed;
    int circles = 0;
    for (TopExp_Explorer e(old, TopAbs_EDGE); e.More(); e.Next()) {
        const BRepAdaptor_Curve c(TopoDS::Edge(e.Current()));
        if (c.GetType() != GeomAbs_Circle) continue;
        if (++circles > 2) return {};
        TopoDS_Shape flat;
        for (const auto& f : around.FindFromKey(e.Current())) if (!f.IsSame(old)) flat = f;
        if (flat.IsNull() || BRepAdaptor_Surface(TopoDS::Face(flat)).GetType() != GeomAbs_Plane) return {};
        const int end = c.Circle().Location().Distance(place.Location()) > length / 2;
        TopTools_ListOfShape edges;
        for (TopExp_Explorer o(sides.ends[end], TopAbs_EDGE); o.More(); o.Next()) edges.Append(there.ModifiedShape(o.Current()));
        BRepBuilderAPI_MakeWire outline;
        outline.Add(edges);
        if (!outline.IsDone()) return {};
        const TopoDS_Shape forward = flat.Oriented(TopAbs_FORWARD);
        TopoDS_Shape made = forward.EmptyCopied();
        bool found = false;
        for (TopoDS_Iterator w(forward); w.More(); w.Next()) {
            TopTools_IndexedMapOfShape its;
            TopExp::MapShapes(w.Value(), TopAbs_EDGE, its);
            const bool this_ = its.Contains(e.Current());
            if (this_ && its.Extent() != 1) return {};
            found = found || this_;
            builder.Add(made, this_ ? TopoDS_Shape(outline.Wire()) : w.Value());
        }
        ShapeFix_Face right(TopoDS::Face(made));
        right.FixOrientation();
        made = right.Face().Oriented(flat.Orientation());
        if (!found || !BRepCheck_Analyzer(made).IsValid()) return {};
        changed.push_back({flat, made});
    }
    if (circles != 2 || changed[0].first.IsSame(changed[1].first)) return {};
    FaceNames names;
    names.add(notch);
    for (const auto& [from, to] : changed) names.set(to, *names.find(from));
    TopoDS_Shape skin = there.Shape();
    if (hole) skin.Reverse();
    int n = 0;
    for (TopExp_Explorer f(skin, TopAbs_FACE); f.More(); f.Next()) names.set(f.Current(), step + ":thread" + std::to_string(n++));
    TopoDS_Compound all;
    builder.MakeCompound(all);
    for (TopExp_Explorer body(notch.shape, TopAbs_SOLID); body.More(); body.Next()) {
        TopoDS_Solid solid;
        builder.MakeSolid(solid);
        for (TopExp_Explorer s(body.Current(), TopAbs_SHELL); s.More(); s.Next()) {
            TopoDS_Shell shell;
            builder.MakeShell(shell);
            for (TopExp_Explorer f(s.Current(), TopAbs_FACE); f.More(); f.Next()) {
                if (f.Current().IsSame(old)) { for (TopExp_Explorer x(skin, TopAbs_FACE); x.More(); x.Next()) builder.Add(shell, x.Current()); continue; }
                TopoDS_Shape face = f.Current();
                for (const auto& [from, to] : changed) if (face.IsSame(from)) face = to;
                builder.Add(shell, face);
            }
            shell.Closed(Standard_True);
            builder.Add(solid, shell);
        }
        builder.Add(all, solid);
    }
    const TopoDS_Shape result = onlySolids(all);
    if (!sound(result)) return {};
    return nameBody(result, names, notch, step);
}
} // namespace

gp_Pnt middleOf(const Body& in, const std::vector<TopoDS_Face>& of) { return middleOf(only(in, owners(in, of)).shape); }
gp_Pnt middleOf(const TopoDS_Shape& shape) {
    Bnd_Box box;
    if (!shape.IsNull()) BRepBndLib::AddOptimal(shape, box, Standard_False, Standard_False);
    if (box.IsVoid()) return {};
    const gp_Pnt a = box.CornerMin(), b = box.CornerMax();
    return gp_Pnt((a.X() + b.X()) / 2, (a.Y() + b.Y()) / 2, (a.Z() + b.Z()) / 2);
}
Outcome move(const Body& in, const std::vector<TopoDS_Face>& of, const gp_Vec& by, const gp_Vec& turn, bool copy, const std::string& step) {
    if (in.empty() || of.empty()) return failed("Select a body first.");
    if (by.Magnitude() < 1e-7 && turn.Magnitude() < 1e-7) return copy ? failed("The copy would be at the same place.") : Outcome{in, {}};
    return guarded("This body cannot be moved.", [&]() -> Outcome {
        const auto keys = owners(in, of);
        const Body moving = only(in, keys);
        if (moving.empty()) return failed("Select a body first.");
        const Body there = placed(moving, shifted(by) * turned(middleOf(moving.shape), turn), copy, step);
        if (there.empty()) return failed("This body cannot be moved.");
        return {copy ? together(in, there) : replaced(in, keys, there), {}};
    });
}
Outcome insertPart(const Body& in, const Body& part, const gp_Vec& by, const gp_Vec& turn, const std::string& step) {
    const char* sorry = "This part cannot be inserted.";
    return guarded(sorry, [&]() -> Outcome {
        const Body there = placed(part, shifted(by) * turned(middleOf(part.shape), turn), true, step);
        return there.empty() ? failed(sorry) : Outcome{together(in, there), {}};
    });
}

// ---- putting parts together ------------------------------------------------------------

std::vector<std::string> bodiesAt(const Body& in, const TopoDS_Shape& picked) {
    std::vector<std::string> keys, all = bodyKeys(in);
    TopTools_IndexedMapOfShape solids;
    if (!in.empty()) TopExp::MapShapes(in.shape, TopAbs_SOLID, solids);
    for (int i = 1; i <= solids.Extent(); ++i) {
        TopTools_IndexedMapOfShape its;
        TopExp::MapShapes(solids(i), picked.ShapeType(), its);
        if (its.Contains(picked)) keys.push_back(all[size_t(i - 1)]);
    }
    return keys;
}
bool seatOn(const Body& body, const TopoDS_Shape& picked, Seat& seat) {
    if (picked.ShapeType() == TopAbs_FACE) {
        const TopoDS_Face& face = TopoDS::Face(picked);
        if (ProfileFace p; profileFace(body, face, p)) { // the middle of the box around it, as it lies: a hole in it changes nothing
            const gp_Ax3 plane = gp_Ax3(gp_Pnt(), p.up);
            gp_Trsf flat;
            flat.SetTransformation(gp_Ax3(), plane);
            Bnd_Box box;
            BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(face, flat, Standard_False).Shape(), box, Standard_False, Standard_False);
            if (box.IsVoid()) return false;
            const gp_Pnt a = box.CornerMin(), b = box.CornerMax();
            seat = {gp_Pnt((a.X() + b.X()) / 2, (a.Y() + b.Y()) / 2, (a.Z() + b.Z()) / 2).Transformed(flat.Inverted()), p.up, false, true};
            return true;
        }
        const BRepAdaptor_Surface s(face);
        const auto type = s.GetType();
        gp_Ax1 axis;
        if (type == GeomAbs_Cylinder) axis = s.Cylinder().Axis();
        else if (type == GeomAbs_Cone) axis = s.Cone().Axis();
        else if (type == GeomAbs_Torus) axis = s.Torus().Axis();
        else if (type == GeomAbs_SurfaceOfRevolution) axis = s.AxeOfRevolution();
        else return false;
        const gp_Vec way(axis.Direction());
        seat = {axis.Location().Translated(way * gp_Vec(axis.Location(), middleOf(face)).Dot(way)), axis.Direction(), true, false};
        return true;
    }
    if (picked.ShapeType() != TopAbs_EDGE) return false;
    const BRepAdaptor_Curve c(TopoDS::Edge(picked));
    if (c.GetType() == GeomAbs_Line) {
        seat = {c.Value((c.FirstParameter() + c.LastParameter()) / 2), c.Line().Direction(), true, false};
        return true;
    }
    if (c.GetType() != GeomAbs_Circle) return false;
    seat = {c.Circle().Location(), c.Circle().Axis().Direction(), false, false};
    TopTools_IndexedDataMapOfShapeListOfShape around;
    if (!body.empty()) TopExp::MapShapesAndAncestors(body.shape, TopAbs_EDGE, TopAbs_FACE, around);
    if (around.Contains(picked)) for (const auto& f : around.FindFromKey(picked)) // the end of a pin or the rim of a hole: up is out of the flat face
        if (ProfileFace p; profileFace(body, TopoDS::Face(f), p) && p.up.IsParallel(seat.up, 1e-6)) { seat.up = p.up; seat.out = true; }
    return true;
}
Outcome align(const Body& in, const std::vector<TopoDS_Face>& of, const Seat& from, const Seat& to, const Fit& fit, const std::string& step) {
    const char* sorry = "This body cannot be moved.";
    return guarded(sorry, [&]() -> Outcome {
        const auto keys = owners(in, of);
        const Body moving = only(in, keys);
        if (moving.empty()) return failed("Select a body first.");
        // Faces look at each other. Axes have no front: the part is turned as little as possible.
        const bool against = from.out && to.out ? true : from.up.Dot(to.up) < 0;
        const gp_Dir aim = against != fit.flip ? to.up.Reversed() : to.up;
        gp_Trsf turn, spin;
        if (from.up.IsOpposite(aim, 1e-9)) turn.SetRotation(gp_Ax1(from.at, std::abs(aim.Z()) < 0.9 ? gp_Dir(gp_Vec(gp::DZ()) - gp_Vec(aim) * aim.Z()) : gp_Dir(gp_Vec(gp::DX()) - gp_Vec(aim) * aim.X())), kPi); // over, but standing if it can
        else if (!from.up.IsEqual(aim, 1e-12)) turn.SetRotation(gp_Ax1(from.at, from.up.Crossed(aim)), from.up.Angle(aim));
        spin.SetRotation(gp_Ax1(from.at, to.up), fit.angle * kPi / 180);
        const gp_Vec up(to.up);
        const double along = gp_Vec(to.at, from.at).Dot(up);
        gp_Pnt there = to.at.Translated(up * fit.offset);
        if (from.line || to.line) there.Translate(up * along);              // it stays where it is along the axis
        else if (fit.touch) there = from.at.Translated(up * (fit.offset - along)); // and here beside it
        const Body put = placed(moving, shifted(gp_Vec(from.at, there)) * spin * turn, false, step);
        return put.empty() ? failed(sorry) : Outcome{replaced(in, keys, put), {}};
    });
}

Outcome carry(const Body& in, const std::vector<std::string>& keys, const gp_Trsf& where, const std::string& step) {
    const char* sorry = "This body cannot be moved.";
    return guarded(sorry, [&]() -> Outcome {
        const Body moving = only(in, keys);
        if (moving.empty()) return failed("Select a body first.");
        const Body put = placed(moving, where, false, step);
        return put.empty() ? failed(sorry) : Outcome{replaced(in, keys, put), {}};
    });
}

Outcome repeat(const Body& in, const std::vector<TopoDS_Face>& of, const std::vector<gp_Trsf>& places, bool join, const std::string& step) {
    const char* sorry = "The copies cannot be made.";
    if (in.empty() || of.empty()) return failed("Select a body first.");
    return guarded(sorry, [&]() -> Outcome {
        const auto keys = owners(in, of);
        const Body one = only(in, keys);
        if (one.empty()) return failed("Select a body first.");
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(one.shape, TopAbs_FACE, faces);
        std::vector<Solid> copies;
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        FaceNames names;
        for (size_t k = 0; k < places.size(); ++k) {
            BRepBuilderAPI_Transform moved(one.shape, places[k], join);
            const bool same = !join && places[k].VectorialPart().Determinant() > 0; // not mirrored
            const auto called = [&](int i) { return step + ":" + std::to_string(k + 2) + "." + shortened(one.names[size_t(i - 1)]); };
            for (TopExp_Explorer s(moved.Shape(), TopAbs_SOLID); s.More(); s.Next()) {
                Solid copy{s.Current(), {}};
                if (!same && volumeOf(copy.shape) < 0) copy.shape.Reverse(); // a mirrored one
                if (!same && !sound(copy.shape)) return failed(sorry);
                if (join) for (int i = 1; i <= faces.Extent(); ++i) copy.names.set(moved.ModifiedShape(faces(i)), called(i));
                builder.Add(all, copy.shape);
                copies.push_back(std::move(copy));
            }
            if (!join) for (int i = 1; i <= faces.Extent(); ++i) names.set(moved.ModifiedShape(faces(i)), called(i));
        }
        if (copies.empty()) return failed(sorry);
        if (!join) return {together(in, nameBody(onlySolids(all), names, {}, step)), {}};
        const Outcome joined = combine(one, copies, Combine::Join, step, one.shape);
        return joined.ok() ? Outcome{replaced(in, keys, joined.body), {}} : joined;
    });
}
Outcome combineBodies(const Body& in, const TopoDS_Face& target, const std::vector<TopoDS_Face>& tools, Combine how, bool keep, const std::string& step) {
    if (in.empty() || target.IsNull()) return failed("Select the target body.");
    return guarded("The bodies cannot be combined.", [&]() -> Outcome {
        const auto aim = owners(in, {target});
        auto others = owners(in, tools);
        others.erase(std::remove_if(others.begin(), others.end(), [&](const std::string& k) { return k == aim.at(0); }), others.end());
        if (others.empty()) return failed("Select another body as the tool.");
        const Body with = only(in, others);
        TopTools_IndexedMapOfShape faces;
        TopExp::MapShapes(with.shape, TopAbs_FACE, faces);
        std::vector<Solid> made;
        for (TopExp_Explorer s(with.shape, TopAbs_SOLID); s.More(); s.Next()) {
            Solid tool{s.Current(), {}};
            for (TopExp_Explorer f(s.Current(), TopAbs_FACE); f.More(); f.Next()) {
                const std::string& name = with.names[size_t(faces.FindIndex(f.Current()) - 1)];
                tool.names.set(f.Current(), keep ? step + ":" + shortened(name) : name);
            }
            made.push_back(std::move(tool));
        }
        const Body body = only(in, aim);
        const Outcome done = combine(body, made, how, step, body.shape);
        if (!done.ok()) return done;
        if (how == Combine::Join && bodyKeys(done.body).size() > others.size()) return failed("The bodies do not touch each other.");
        const Body rest = keep ? in : without(in, others);
        return {replaced(rest, owners(rest, {target}), done.body), {}};
    });
}
Outcome split(const Body& in, const std::vector<TopoDS_Face>& of, const gp_Ax3& plane, const std::string& step) {
    const char* sorry = "This body cannot be split here.";
    if (in.empty() || of.empty()) return failed("Select a body first.");
    return guarded(sorry, [&]() -> Outcome {
        const auto keys = owners(in, of), every = bodyKeys(in);
        Bnd_Box box;
        BRepBndLib::Add(in.shape, box);
        const gp_Pnt low = box.CornerMin(), high = box.CornerMax(), centre((low.XYZ() + high.XYZ()) / 2);
        const double reach = low.Distance(high) + 1;
        // A piece of the plane that is larger than everything, beside the bodies also when its origin is far away
        const gp_Pln cut(gp_Ax3(centre.Translated(gp_Vec(plane.Direction()) * -gp_Vec(plane.Location(), centre).Dot(gp_Vec(plane.Direction()))), plane.Direction(), plane.XDirection()));
        const TopoDS_Face knife = BRepBuilderAPI_MakeFace(cut, -reach, reach, -reach, reach).Face();
        TopTools_IndexedMapOfShape solids;
        TopExp::MapShapes(in.shape, TopAbs_SOLID, solids);
        TopoDS_Compound all;
        BRep_Builder builder;
        builder.MakeCompound(all);
        FaceNames names;
        bool any = false;
        for (int i = 1; i <= solids.Extent(); ++i) {
            const auto stays = [&] { builder.Add(all, solids(i)); };
            if (std::find(keys.begin(), keys.end(), every[size_t(i - 1)]) == keys.end()) { stays(); continue; }
            BRepAlgoAPI_Splitter op;
            TopTools_ListOfShape on, with;
            on.Append(solids(i));
            with.Append(knife);
            op.SetArguments(on);
            op.SetTools(with);
            op.Build();
            if (!op.IsDone() || op.HasErrors()) return failed(sorry);
            std::vector<TopoDS_Shape> pieces;
            for (TopExp_Explorer s(op.Shape(), TopAbs_SOLID); s.More(); s.Next()) pieces.push_back(s.Current());
            if (pieces.size() < 2) { stays(); continue; }
            FaceNames old;
            follow(op, in, old);
            double sum = 0;
            for (const auto& p : pieces) { // the pieces share the wall between them until each one gets a copy
                BRepBuilderAPI_Copy copy(p);
                const TopoDS_Shape own = copy.Shape();
                if (!sound(own)) return failed(sorry);
                sum += volumeOf(own);
                const bool over = gp_Vec(cut.Location(), centreOf(own)).Dot(gp_Vec(plane.Direction())) > 0;
                for (TopExp_Explorer f(p, TopAbs_FACE); f.More(); f.Next()) {
                    const std::string* name = old.find(f.Current());
                    names.set(copy.ModifiedShape(f.Current()), name ? *name : step + (over ? ":over" : ":under"));
                }
                builder.Add(all, own);
            }
            if (std::abs(sum - volumeOf(solids(i))) > 1e-6 * sum) return failed(sorry);
            any = true;
        }
        if (!any) return failed("The plane does not go through the body.");
        names.add(in);
        return {nameBody(all, names, {}, step), {}};
    });
}
Outcome thread(const Body& in, const TopoDS_Face& face, ThreadSpec spec, const std::string& step, std::string& name) {
    const char* sorry = "This thread cannot be made here.";
    if (in.empty() || face.IsNull()) return failed("Select a round face.");
    const BRepAdaptor_Surface s(face);
    if (s.GetType() != GeomAbs_Cylinder || s.LastUParameter() - s.FirstUParameter() < 2 * kPi - 1e-6) return failed("Select a round face that goes all the way around.");
    return guarded(sorry, [&]() -> Outcome {
        const gp_Cylinder round = s.Cylinder();
        const double radius = round.Radius(), from = s.FirstVParameter(), high = s.LastVParameter() - from;
        gp_Dir way = round.Axis().Direction();
        const auto keys = owners(in, {face});
        const Body one = only(in, keys);
        // Is the material outside? The axis is enough to tell, because the face goes all the way around.
        const gp_Pnt beside = s.Value(s.FirstUParameter(), from + high / 2), centre = round.Axis().Location().Translated(gp_Vec(way) * (from + high / 2));
        const gp_Vec out(centre, beside);
        const BRepClass3d_SolidClassifier inside(one.shape, beside.Translated(out.Normalized() * std::min(1e-3, radius / 100)), 1e-7);
        const bool hole = inside.State() == TopAbs_IN;
        double start = 0, length = high;
        if (spec.length > 0) {
            length = std::min(spec.length, high - spec.offset);
            start = spec.otherEnd ? high - spec.offset - length : spec.offset;
        }
        if (start < -1e-9 || length <= 0) return failed("The thread is shorter than one turn.");
        if (spec.turns > 0) spec.pitch = length / spec.turns;
        constexpr double kDeep = 0.541265877 / 0.875; // the depth for a groove of width 1, in the proportions of the standard
        ThreadSize size = threadFor(2 * radius, hole, spec.pitch, spec.fine, spec.groove * kDeep);
        if (spec.nominal > 0) size = {spec.nominal, spec.pitch > 0 ? spec.pitch : spec.fine ? finePitch(spec.nominal) : coarsePitch(spec.nominal), spec.groove * kDeep};
        const auto shown = [](double v, double to) { return std::round(v * to) / to; };
        char text[80], groove[40] = "";
        if (spec.groove > 0) std::snprintf(groove, sizeof groove, ", groove %g", shown(spec.groove, 1000));
        std::snprintf(text, sizeof text, "%s%g x %g%s%s", spec.groove > 0 ? "" : "M", shown(size.nominal, 100), shown(size.pitch, 1000), groove, spec.left ? " LH" : "");
        name = text;
        if (spec.groove > 0.96 * size.pitch) return failed("The groove is wider than the pitch. Make it narrower, or take fewer turns.");
        if (size.pitch > size.nominal * (spec.groove > 0 ? 3 : 0.4)) return failed(spec.turns > 0 ? "Too few turns for this diameter. Take more, or set the width of the groove." : "The pitch is too large for this diameter.");
        const double unit = std::min(size.pitch, size.depth() / 0.541265877), gap = hole ? spec.gap : -spec.gap, air = 0.05 * unit, hair = 0.01 * unit;
        double big = size.major() + gap, small = size.minor() + gap, flat = spec.groove > 0 ? size.pitch - spec.groove : size.pitch / 8;
        if (small <= 0.05 * big) return failed(spec.groove > 0 ? "The groove is too deep for this diameter. Make it narrower." : "The pitch is too large for this diameter.");
        // A thread stays just inside of the shaft, and a drilled hole keeps its diameter, as when it is really cut.
        // A shaft or hole of another size gets the size of the thread: it becomes thinner or thicker first.
        if (!hole && big > radius - hair && big < radius + hair) { flat += 2 * (big - radius + hair) / std::sqrt(3.); big = radius - hair; }
        if (hole && small < radius + hair && radius + hair < (small + big) / 2) small = radius + hair;
        // A hole of the nominal size or a larger one is filled up to the inner diameter first, a shaft that is too thin as well.
        const bool thicker = !hole && small - air > radius - hair, fill = thicker || (hole && small < radius && big < radius + 2 * hair);
        if (hole && fill && big > radius - hair) { flat += 2 * (big - radius + hair) / std::sqrt(3.); big = radius - hair; }
        if (length < size.pitch * (1 - 1e-9)) return failed("The thread is shorter than one turn.");
        if (length / size.pitch > 200) return failed("This thread has too many turns. Take fewer, or a shorter length.");
        // The zone around the face is taken out, and a ring with the thread is put in its place.
        const double smooth = thicker ? std::max(small - air, radius + hair) : fill ? small : hole ? std::max(big, radius) + air : small - air, free = fill ? radius : hole ? std::min(radius, small) - air : radius + air;
        if (smooth <= 0.02 * big || free <= 0) return failed("The pitch is too large for this diameter.");
        const gp_Ax2 place(round.Axis().Location().Translated(gp_Vec(way) * (from + start)), way, round.XAxis().Direction());
        const auto cylinder = [&](double r) { return BRepPrimAPI_MakeCylinder(place, r, length).Shape(); };
        const TopoDS_Shape zone = BRepAlgoAPI_Cut(cylinder(std::max(smooth, free)), cylinder(std::min(smooth, free))).Shape();
        const Outcome notch = combine(one, {{zone, {}}}, fill ? Combine::Join : Combine::Cut, step, face);
        const char* thin = hole ? "The wall around the hole is too thin, or something is in the way of the thread." : "The shaft is too thin inside, or something is in the way of the thread.";
        if (!notch.ok()) return failed(thin);
        const double wanted = kPi * std::abs(smooth * smooth - radius * radius) * length, taken = std::abs(volumeOf(one.shape) - volumeOf(notch.body.shape));
        if (std::abs(wanted - taken) > 1e-4 * wanted) return failed(thin);
        const double flank = (big - small) / std::sqrt(3.), root = size.pitch - flat - 2 * flank;
        const double area = kPi * ((big * big * flat + small * small * root + 2 * flank * (big * big + big * small + small * small) / 3) / size.pitch - smooth * smooth);
        const double expected = volumeOf(notch.body.shape) + (hole ? -area : area) * length; // the kernel must agree with this
        const auto right = [&](const Body& b) { return !b.empty() && std::abs(volumeOf(b.shape) - expected) < 2e-3 * std::abs(area) * length; };
        const ThreadSides sides = threadSides(big, small, flat, size.pitch, length, spec.left);
        if (!sides.ok()) return failed(sorry);
        if (const Body quick = threaded(notch.body, sides, place, smooth, length, hole, step); right(quick)) return {together(without(in, keys), quick), {}};
        if (fill) return failed(sorry);
        gp_Trsf t;
        t.SetTransformation(gp_Ax3(place), gp_Ax3());
        const TopoDS_Shape made = threadRing(big, small, flat, smooth, size.pitch, length, spec.left);
        if (!sound(made)) return failed(sorry);
        const TopoDS_Shape ring = BRepBuilderAPI_Transform(made, t, Standard_True).Shape();
        const Outcome done = combine(notch.body, {{ring, {}}}, Combine::Join, step);
        if (!done.ok()) return done;
        if (!right(done.body)) return failed(sorry);
        return {together(without(in, keys), done.body), {}};
    });
}

} // namespace tabcad
