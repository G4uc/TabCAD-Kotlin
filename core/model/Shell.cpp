#include "Shell.h"
#include "Body.h"
#include <BOPTools_AlgoTools3D.hxx>
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBndLib.hxx>
#include <Bnd_Box.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass_FaceClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <GProp_GProps.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <gp_Lin.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <IntTools_Context.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopTools_MapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <algorithm>
#include <cmath>
#include <vector>

namespace tabcad {
namespace {

// The two faces beside an edge at one of its points
struct Corner {
    gp_Pnt p;
    gp_Vec along, in[2], on[2]; // tangent; into the material; into the face
};
bool cornerAt(const TopoDS_Edge& e, const TopoDS_Face (&f)[2], double u, Corner& c) {
    const BRepAdaptor_Curve curve(e);
    curve.D1(u, c.p, c.along);
    if (c.along.Magnitude() < 1e-12) return false;
    c.along.Normalize();
    for (int i = 0; i < 2; ++i) {
        gp_Dir n;
        BOPTools_AlgoTools3D::GetNormalToFaceOnEdge(e, f[i], u, n); // of the surface, whatever side of it the material is
        if (f[i].Orientation() == TopAbs_REVERSED) n.Reverse();
        TopAbs_Orientation way = TopAbs_FORWARD;
        for (TopExp_Explorer x(f[i], TopAbs_EDGE); x.More(); x.Next()) if (x.Current().IsSame(e)) { way = x.Current().Orientation(); break; }
        c.in[i] = gp_Vec(n).Reversed();
        c.on[i] = gp_Vec(n).Crossed(way == TopAbs_REVERSED ? c.along.Reversed() : c.along);
    }
    return true;
}

double areaOf(const TopoDS_Shape& s) {
    GProp_GProps p;
    BRepGProp::SurfaceProperties(s, p);
    return std::abs(p.Mass());
}
// What of an outline is on the side of an axis to which `out` points; it may not be turned across the axis.
std::vector<gp_Pnt> beside(const std::vector<gp_Pnt>& all, const gp_Pnt& axis, const gp_Vec& out) {
    std::vector<gp_Pnt> kept;
    const auto far = [&](const gp_Pnt& q) { return gp_Vec(axis, q).Dot(out); };
    for (size_t i = 0; i < all.size(); ++i) {
        const gp_Pnt &q = all[i], &next = all[(i + 1) % all.size()];
        const double here = far(q), there = far(next);
        if (here >= 0) kept.push_back(q);
        if ((here > 1e-9 && there < -1e-9) || (here < -1e-9 && there > 1e-9)) kept.push_back(q.Translated(gp_Vec(q, next) * (here / (here - there))));
    }
    return kept;
}
// A flat outline moved along an edge that is a line or a circle
TopoDS_Shape along(const TopoDS_Edge& e, std::vector<gp_Pnt> outline, double before, double after) {
    const BRepAdaptor_Curve c(e);
    if (c.GetType() == GeomAbs_Circle) outline = beside(outline, c.Circle().Location(), gp_Vec(c.Circle().Location(), outline[0]).Normalized());
    BRepBuilderAPI_MakePolygon wire;
    for (const auto& p : outline) wire.Add(p);
    wire.Close();
    const TopoDS_Face face = BRepBuilderAPI_MakeFace(wire.Wire(), Standard_True);
    const double from = c.FirstParameter(), to = c.LastParameter();
    if (c.GetType() == GeomAbs_Line) {
        gp_Trsf back;
        const gp_Vec d(c.Line().Direction());
        back.SetTranslation(d * -before);
        return BRepPrimAPI_MakePrism(face.Moved(back), d * (to - from + before + after)).Shape();
    }
    if (to - from > 2 * M_PI - 1e-9) return BRepPrimAPI_MakeRevol(face, c.Circle().Axis()).Shape();
    return BRepPrimAPI_MakeRevol(face, c.Circle().Axis(), to - from).Shape();
}

// A cylinder or cone is turned from its outline, which may reach its axis.
TopoDS_Shape turnedSlab(const TopoDS_Face& face, const BRepAdaptor_Surface& s, double t) {
    const double u0 = s.FirstUParameter(), u1 = s.LastUParameter(), v0 = s.FirstVParameter(), v1 = s.LastVParameter();
    const gp_Ax1 axis = s.GetType() == GeomAbs_Cone ? s.Cone().Axis() : s.Cylinder().Axis();
    const gp_Pnt a = s.Value(u0, v0), b = s.Value(u0, v1);
    const auto radius = [&](const gp_Pnt& p) { return gp_Lin(axis).Distance(p); };
    const double whole = (u1 - u0) / 2 * (radius(a) + radius(b)) * a.Distance(b);
    if (std::abs(areaOf(face) - whole) > 1e-6 * whole) return {}; // cut by something else
    gp_Pnt p;
    gp_Vec du, dv;
    s.D1(u0, (v0 + v1) / 2, p, du, dv);
    gp_Vec in = dv.Crossed(du);
    if (face.Orientation() == TopAbs_REVERSED) in.Reverse();
    in.Normalize();
    gp_Vec out(axis.Location(), p);
    out -= gp_Vec(axis.Direction()) * out.Dot(gp_Vec(axis.Direction()));
    out.Normalize();
    const std::vector<gp_Pnt> all{a, b, b.Translated(in * t), a.Translated(in * t)};
    const std::vector<gp_Pnt> kept = beside(all, axis.Location(), out);
    BRepBuilderAPI_MakePolygon wire;
    for (const auto& q : kept) wire.Add(q);
    wire.Close();
    const TopoDS_Face outline = BRepBuilderAPI_MakeFace(wire.Wire(), Standard_True);
    // The parameter runs around the axis of the cone's own system, which may be left-handed.
    const gp_Ax1 way = du.Dot(gp_Vec(axis.Direction()).Crossed(out)) < 0 ? axis.Reversed() : axis;
    return u1 - u0 > 2 * M_PI - 1e-9 ? BRepPrimAPI_MakeRevol(outline, way).Shape() : BRepPrimAPI_MakeRevol(outline, way, u1 - u0).Shape();
}

// The radius of a face that is round towards the outside, such as a filleted edge; it has no more material than up to its middle.
double roundOf(const TopoDS_Face& face) {
    const BRepAdaptor_Surface s(face);
    double r = 1e300;
    const auto inwards = [&](double of, bool outer) { if (outer) r = of; };
    const double u = (s.FirstUParameter() + s.LastUParameter()) / 2, v = (s.FirstVParameter() + s.LastVParameter()) / 2;
    gp_Pnt p;
    gp_Vec du, dv;
    if (s.GetType() != GeomAbs_Cylinder && s.GetType() != GeomAbs_Sphere && s.GetType() != GeomAbs_Torus) return r;
    s.D1(u, v, p, du, dv);
    gp_Vec out = du.Crossed(dv);
    if (face.Orientation() == TopAbs_REVERSED) out.Reverse();
    switch (s.GetType()) {
    case GeomAbs_Cylinder: inwards(s.Cylinder().Radius(), out.Dot(gp_Vec(s.Cylinder().Location(), p)) > 0); break;
    case GeomAbs_Sphere: inwards(s.Sphere().Radius(), out.Dot(gp_Vec(s.Sphere().Location(), p)) > 0); break;
    case GeomAbs_Torus: {
        const gp_Torus k = s.Torus();
        const gp_Vec away(k.Location(), p), axis(k.Axis().Direction());
        gp_Vec flat = away - axis * away.Dot(axis);
        if (flat.Magnitude() > 1e-9) flat.Normalize();
        const gp_Vec tube = away - flat * k.MajorRadius();
        inwards(k.MinorRadius(), out.Dot(tube) > 0);
        break;
    }
    default: break;
    }
    return r;
}

TopoDS_Shape slab(const TopoDS_Face& face, double t) {
    const BRepAdaptor_Surface s(face);
    if (s.GetType() == GeomAbs_Plane) {
        gp_Vec n(s.Plane().Axis().Direction());
        if (!s.Plane().Direct()) n.Reverse();
        if (face.Orientation() != TopAbs_REVERSED) n.Reverse();
        return BRepPrimAPI_MakePrism(face, n * t).Shape();
    }
    const double most = roundOf(face) * (1 - 1e-4);
    double u = 0, v = 0;
    gp_Pnt p;
    gp_Vec du, dv;
    if (s.GetType() == GeomAbs_Cone || s.GetType() == GeomAbs_Cylinder) {
        const TopoDS_Shape turned = turnedSlab(face, s, t);
        if (!turned.IsNull()) return turned;
    }
    BRep_Builder b;
    TopoDS_Shell shell;
    b.MakeShell(shell);
    b.Add(shell, face);
    t = std::min(t, most);
    const double wanted = areaOf(face) * t;
    // A thick face has about this volume, and it lies on the side of the material.
    const gp_Pnt on = middle(face);
    GeomAPI_ProjectPointOnSurf where(on, BRep_Tool::Surface(face));
    if (where.NbPoints() < 1) return {};
    where.LowerDistanceParameters(u, v);
    s.D1(u, v, p, du, dv);
    gp_Vec in = dv.Crossed(du);
    if (in.Magnitude() < 1e-12) return {};
    if (face.Orientation() == TopAbs_REVERSED) in.Reverse();
    const gp_Pnt inner = p.Translated(in.Normalized() * (t * 0.1));
    const auto fits = [&](const TopoDS_Shape& s) {
        const TopoDS_Shape one = onlySolids(s);
        if (one.IsNull() || std::abs(volumeOf(one)) < 0.3 * wanted || !BRepCheck_Analyzer(one).IsValid()) return false;
        for (TopExp_Explorer x(one, TopAbs_SOLID); x.More(); x.Next()) {
            TopoDS_Shape part = x.Current();
            if (volumeOf(part) < 0) part.Reverse();
            if (BRepClass3d_SolidClassifier(part, inner, 1e-7).State() == TopAbs_IN) return true;
        }
        return false;
    };
    for (const double way : {-t, t}) {
        try {
            BRepOffsetAPI_MakeThickSolid simple;
            simple.MakeThickSolidBySimple(shell, way);
            if (simple.IsDone() && fits(simple.Shape())) return simple.Shape();
        } catch (const Standard_Failure&) {
        }
    }
    for (const double way : {-t, t}) {
        try {
            BRepOffset_MakeOffset thick;
            thick.Initialize(shell, way, 1e-5, BRepOffset_Skin, Standard_False, Standard_False, GeomAbs_Arc, Standard_True);
            thick.MakeOffsetShape();
            if (thick.IsDone() && fits(thick.Shape())) return thick.Shape();
        } catch (const Standard_Failure&) {
        }
    }
    return {};
}

bool addSolid(const TopoDS_Shape& s, TopTools_ListOfShape& to) {
    TopoDS_Shape one = onlySolids(s);
    if (one.IsNull()) return false;
    const double v = volumeOf(one);
    if (std::abs(v) < 1e-12) return true; // nothing there
    if (v < 0) one.Reverse();
    if (!BRepCheck_Analyzer(one).IsValid()) return false;
    for (TopExp_Explorer x(one, TopAbs_SOLID); x.More(); x.Next()) to.Append(x.Current());
    return true;
}
} // namespace

TopoDS_Shape wallsOf(const TopoDS_Shape& solid, const TopTools_ListOfShape& open, double t) {
    TopTools_MapOfShape opened;
    for (const auto& f : open) opened.Add(f);
    TopTools_ListOfShape parts;
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(solid, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i)
        if (!opened.Contains(faces(i)) && !addSolid(slab(TopoDS::Face(faces(i)), t), parts)) return {};

    // Beside an edge that sticks into the material there is a gap between the two walls.
    TopTools_IndexedDataMapOfShapeListOfShape owners, ends;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    struct Gap { TopoDS_Edge edge; std::vector<gp_Pnt> outline; };
    std::vector<Gap> gaps;
    TopTools_IndexedMapOfShape deep; // these edges
    for (int i = 1; i <= owners.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(owners.FindKey(i));
        if (BRep_Tool::Degenerated(e) || owners(i).Extent() != 2) continue;
        const TopoDS_Face f[2] = {TopoDS::Face(owners(i).First()), TopoDS::Face(owners(i).Last())};
        const bool gone[2] = {bool(opened.Contains(f[0])), bool(opened.Contains(f[1]))};
        if (gone[0] && gone[1]) continue;
        const BRepAdaptor_Curve c(e);
        const double from = c.FirstParameter(), to = c.LastParameter();
        Corner at[3];
        for (int k = 0; k < 3; ++k) if (!cornerAt(e, f, from + (to - from) * k / 2, at[k])) return {};
        if (gone[0] != gone[1]) { // a round that ends smoothly at the opening is thinner than thick walls: they go on up to the opening
            const int stays = gone[0] ? 1 : 0;
            const double r = roundOf(f[stays]);
            if (t > r * (1 + 1e-6) && at[1].on[1 - stays].Dot(at[1].in[stays]) < 0.01 && (c.GetType() == GeomAbs_Line || c.GetType() == GeomAbs_Circle)) {
                const gp_Vec in = at[0].in[stays] * r, on = at[0].on[1 - stays] * (t - r);
                gaps.push_back({e, {at[0].p, at[0].p.Translated(on), at[0].p.Translated(on + in), at[0].p.Translated(in)}});
                continue;
            }
        }
        const auto needs = [&](const Corner& x) {
            if (gone[0] || gone[1]) { const int stays = gone[0] ? 1 : 0; const double d = x.on[1 - stays].Dot(x.in[stays]); return d > 0.1 && x.on[1 - stays].Dot(x.on[stays]) < -1e-6; }
            return x.on[0].Dot(x.in[1].Reversed()) > 1e-6 && x.in[0].Angle(x.in[1]) > 1e-4;
        };
        const bool any = needs(at[0]) || needs(at[1]) || needs(at[2]);
        if (!any) continue;
        const bool line = c.GetType() == GeomAbs_Line, round = c.GetType() == GeomAbs_Circle;
        if (!line && !round) return {};
        for (int k = 1; k < 3; ++k) { // the same all the way?
            gp_Trsf turn;
            if (round) turn.SetRotation(c.Circle().Axis(), (to - from) * k / 2);
            for (int s = 0; s < 2; ++s) if (at[0].in[s].Transformed(turn).Angle(at[k].in[s]) > 1e-3) return {};
        }
        const Corner& x = at[0];
        Gap g{e, {x.p}};
        if (gone[0] || gone[1]) {
            const int stays = gone[0] ? 1 : 0;
            const gp_Vec &in = x.in[stays], &on = x.on[1 - stays];
            g.outline.push_back(x.p.Translated(in * t));
            g.outline.push_back(x.p.Translated(on * (t / on.Dot(in))));
        } else {
            const double k = 1 + x.in[0].Dot(x.in[1]);
            if (k < 0.1) return {};
            g.outline.push_back(x.p.Translated(x.in[0] * t));
            g.outline.push_back(x.p.Translated((x.in[0] + x.in[1]) * (t / k)));
            g.outline.push_back(x.p.Translated(x.in[1] * t));
            deep.Add(e);
        }
        gaps.push_back(std::move(g));
    }
    TopExp::MapShapesAndAncestors(solid, TopAbs_VERTEX, TopAbs_EDGE, ends);
    const auto beyond = [&](const TopoDS_Vertex& v) { // where only such edges meet there is a gap too
        if (v.IsNull() || !ends.Contains(v)) return 0.;
        TopTools_MapOfShape around;
        for (const auto& e : ends.FindFromKey(v)) { if (!deep.Contains(e)) return 0.; around.Add(e); }
        return around.Extent() >= 3 ? t : 0.;
    };
    for (const auto& g : gaps) {
        TopoDS_Vertex a, b;
        TopExp::Vertices(TopoDS::Edge(g.edge.Oriented(TopAbs_FORWARD)), a, b);
        const bool line = BRepAdaptor_Curve(g.edge).GetType() == GeomAbs_Line;
        if (!addSolid(along(g.edge, g.outline, line ? beyond(a) : 0, line ? beyond(b) : 0), parts)) return {};
    }
    if (parts.Extent() < 1) return {};

    // First what has to go: the solid without all the walls. Then the solid without that.
    const auto minus = [](const TopoDS_Shape& from, const TopTools_ListOfShape& tools, TopoDS_Shape& out) {
        TopTools_ListOfShape one;
        one.Append(from);
        BRepAlgoAPI_Cut cut;
        cut.SetArguments(one);
        cut.SetTools(tools);
        cut.SetCheckInverted(Standard_False); // addSolid() has turned them the right way
        cut.Build(); // on one core: such small cuts are slower on several, which then have no time for the screen either
        if (!cut.IsDone() || cut.HasErrors()) return false;
        out = onlySolids(cut.Shape());
        return true;
    };
    // Two walls that are apart from each other at a time: what is left gets simpler with every step, and walls that no
    // longer reach it cost nothing.
    std::vector<std::pair<double, TopoDS_Shape>> order;
    for (const auto& p : parts) order.push_back({-volumeOf(p), p});
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    const auto boxOf = [](const TopoDS_Shape& s) { Bnd_Box b; BRepBndLib::Add(s, b, Standard_False); return b; };
    struct Pair { TopoDS_Shape wall[2]; Bnd_Box box[2]; double size = 0; };
    std::vector<Pair> pairs;
    for (const auto& [size, wall] : order) {
        Bnd_Box box = boxOf(wall);
        box.SetGap(box.GetGap() + 1e-3);
        auto to = std::find_if(pairs.begin(), pairs.end(), [&](const Pair& p) { return p.wall[1].IsNull() && p.box[0].IsOut(box); });
        const int k = to == pairs.end() ? 0 : 1;
        if (!k) to = pairs.insert(to, Pair{});
        to->wall[k] = wall;
        to->box[k] = box;
        to->size += size;
    }
    const auto stepwise = [&](TopoDS_Shape& left) {
        left = solid;
        double volume = volumeOf(solid);
        for (const auto& p : pairs) {
            const Bnd_Box rest = boxOf(left);
            TopTools_ListOfShape walls;
            for (int k = 0; k < 2; ++k) if (!p.wall[k].IsNull() && !rest.IsOut(p.box[k])) walls.Append(p.wall[k]);
            if (walls.IsEmpty()) continue;
            TopoDS_Shape next;
            if (!minus(left, walls, next)) return false;
            const double now = next.IsNull() ? 0 : volumeOf(next), little = 1e-6 * (1 + volume);
            if (now > volume + little || now < volume + p.size - little) return false; // more than these walls cannot be gone
            left = next;
            volume = now;
            if (left.IsNull()) break;
        }
        return left.IsNull() || BRepCheck_Analyzer(left).IsValid();
    };
    TopoDS_Shape inside, result;
    bool done = false;
    try { done = stepwise(inside); } catch (const Standard_Failure&) {}
    if (!done && !minus(solid, parts, inside)) return {};
    TopTools_ListOfShape hollow;
    if (!inside.IsNull()) for (TopExp_Explorer x(inside, TopAbs_SOLID); x.More(); x.Next())
        if (std::abs(volumeOf(x.Current())) > 1e-3 * areaOf(x.Current())) hollow.Append(x.Current()); // no slits between walls that meet
    if (hollow.IsEmpty()) return solid;
    return minus(solid, hollow, result) ? result : TopoDS_Shape();
}

bool wallsAreRight(const TopoDS_Shape& solid, const TopTools_ListOfShape& open, const TopoDS_Shape& hollow, double t) {
    TopTools_MapOfShape opened;
    for (const auto& f : open) opened.Add(f);
    TopTools_IndexedMapOfShape old, now;
    TopExp::MapShapes(solid, TopAbs_FACE, old);
    TopExp::MapShapes(hollow, TopAbs_FACE, now);
    TopoDS_Compound closed;
    BRep_Builder b;
    b.MakeCompound(closed);
    for (int i = 1; i <= old.Extent(); ++i) if (!opened.Contains(old(i))) b.Add(closed, old(i));
    TopoDS_Compound skin;
    b.MakeCompound(skin);
    for (int i = 1; i <= old.Extent(); ++i) b.Add(skin, old(i));
    // Where a closed face runs smoothly into an open one, its wall ends with a cut across it.
    struct Lip { TopoDS_Edge edge; TopoDS_Face beside[2]; int stays; };
    std::vector<Lip> lips;
    TopTools_IndexedDataMapOfShapeListOfShape owners;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, owners);
    for (int i = 1; i <= owners.Extent(); ++i) {
        const TopoDS_Edge e = TopoDS::Edge(owners.FindKey(i));
        if (BRep_Tool::Degenerated(e) || owners(i).Extent() != 2) continue;
        Lip l{e, {TopoDS::Face(owners(i).First()), TopoDS::Face(owners(i).Last())}, 0};
        if (opened.Contains(l.beside[0]) == opened.Contains(l.beside[1])) continue;
        l.stays = opened.Contains(l.beside[0]) ? 1 : 0;
        const BRepAdaptor_Curve c(e);
        Corner at;
        if (cornerAt(e, l.beside, (c.FirstParameter() + c.LastParameter()) / 2, at) && at.on[1 - l.stays].Dot(at.in[l.stays]) < 0.2) lips.push_back(l);
    }
    const auto onLip = [&](const TopoDS_Shape& p) {
        for (const auto& l : lips) {
            const BRepExtrema_DistShapeShape near(p, l.edge);
            if (!near.IsDone() || near.Value() > t * (1 + 1e-6) + 1e-5) continue;
            if (near.Value() < 1e-5) return true;
            for (int k = 1; k <= near.NbSolution(); ++k) {
                double u = 0;
                if (near.SupportTypeShape2(k) != BRepExtrema_IsOnEdge) continue;
                near.ParOnEdgeS2(k, u);
                Corner at;
                if (!cornerAt(l.edge, l.beside, u, at)) continue;
                const gp_Vec by(at.p, near.PointOnShape1(k));
                if (by.Angle(at.in[l.stays]) < 1e-2) return true;
                const double r = roundOf(l.beside[l.stays]), deep = by.Dot(at.in[l.stays]);
                if (t > r && std::abs(by.Dot(at.on[1 - l.stays]) - (t - r)) < 1e-3 * std::max(1., t) && deep > -1e-4) return true;
            }
        }
        return false;
    };
    for (int i = 1; i <= now.Extent(); ++i) {
        const TopoDS_Face f = TopoDS::Face(now(i));
        if (old.Contains(f)) continue;
        double u0, u1, v0, v1;
        BRepTools::UVBounds(f, u0, u1, v0, v1);
        const BRepAdaptor_Surface s(f, Standard_False);
        for (int k = 0; k < 9; ++k) {
            const gp_Pnt2d uv(u0 + (u1 - u0) * (1 + 2 * (k % 3)) / 6, v0 + (v1 - v0) * (1 + 2 * (k / 3)) / 6);
            if (BRepClass_FaceClassifier(f, uv, 1e-7).State() != TopAbs_IN) continue;
            const TopoDS_Shape p = BRepBuilderAPI_MakeVertex(s.Value(uv.X(), uv.Y())).Shape();
            const BRepExtrema_DistShapeShape onSkin(p, skin);
            if (onSkin.IsDone() && onSkin.Value() < 1e-5) continue; // a piece of an old face
            const BRepExtrema_DistShapeShape far(p, closed);
            if (!far.IsDone() || (far.Value() < t - 1e-3 * std::max(1., t) && !onLip(p))) return false;
        }
    }
    return true;
}

} // namespace tabcad
