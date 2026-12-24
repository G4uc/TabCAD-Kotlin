#include "Operations.h"
#include "Shell.h"
#include "core/kernel/Fillet.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRepTools_History.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Geom_Circle.hxx>
#include <ShapeUpgrade_UnifySameDomain.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <algorithm>
#include <cmath>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

namespace tabcad {
namespace {
constexpr double kPi = 3.14159265358979323846;
Outcome failed(const std::string& why) { return {{}, why}; }

struct Solid { TopoDS_Shape shape; FaceNames names; };

// Runs an operation; whatever the kernel throws becomes `sorry`.
template <class F> Outcome guarded(const char* sorry, F f) {
    try { return f(); } catch (const Standard_Failure&) { return failed(sorry); }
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
TopoDS_Shape merged(const TopoDS_Shape& shape, const Body& before, FaceNames& names) {
    try {
        ShapeUpgrade_UnifySameDomain unify(shape, Standard_True, Standard_True, Standard_False);
        TopTools_IndexedMapOfShape edges, old;
        TopExp::MapShapes(shape, TopAbs_EDGE, edges);
        if (!before.empty()) TopExp::MapShapes(before.shape, TopAbs_EDGE, old);
        for (int i = 1; i <= edges.Extent(); ++i) if (old.Contains(edges(i))) unify.KeepShape(edges(i));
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

Outcome combine(const Body& in, std::vector<Solid> made, Combine how, const std::string& step) {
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
    if (tools.Extent() > 1) {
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
        const BRepExtrema_DistShapeShape gap(bodies(i), tool.shape);
        touched.push_back(bodies.Extent() == 1 || (gap.IsDone() && gap.Value() < 1e-6));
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
        result = onlySolids(merged(result, in, names));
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

TopoDS_Edge curveEdge(const Sketch& s, const SketchCurve& c, const gp_Ax3& plane) {
    if (c.kind == CurveKind::Line) return BRepBuilderAPI_MakeEdge(place(plane, s.at(c.a)), place(plane, s.at(c.b)));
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
            BRepPrimAPI_MakePrism prism(start.face, gp_Vec(p.up) * (to - from));
            Solid s{prism.Shape(), {}};
            nameAll(prism.FirstShape(), step + ":start", s.names);
            nameAll(prism.LastShape(), step + ":end", s.names);
            nameSides(prism, start, step, s.names);
            if (tapers) { // the profile keeps its size, the far end grows with a positive angle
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
            for (const auto join : {GeomAbs_Intersection, GeomAbs_Arc}) {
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
            if (hollow.IsNull()) {
                hollow = wallsOf(s.Current(), removed, thickness);
                if (hollow.IsNull() || !sound(hollow) || !wallsAreRight(s.Current(), removed, hollow, thickness)) return failed("This thickness is not possible here. Try a smaller one.");
                if (volumeOf(hollow) >= before * (1 - 1e-7)) return failed("Nothing would be hollow with this thickness. Try a smaller one.");
            }
            for (TopExp_Explorer h(hollow, TopAbs_SOLID); h.More(); h.Next()) builder.Add(all, h.Current());
            any = true;
        }
        if (!any) return failed("Select the faces that should be open.");
        names.add(in);
        return {nameBody(onlySolids(all), names, in, step), {}};
    });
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

} // namespace tabcad
