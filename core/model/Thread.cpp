#include "Thread.h"
#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <Geom2d_Line.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <ShapeFix_Face.hxx>
#include <TColStd_Array1OfInteger.hxx>
#include <TColStd_Array1OfReal.hxx>
#include <TColStd_HArray1OfReal.hxx>
#include <TColgp_Array2OfPnt.hxx>
#include <TColgp_HArray1OfPnt.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_ListOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <algorithm>
#include <cmath>
#include <gp_Circ.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>
#include <vector>

namespace tabcad {
namespace {
constexpr double kTurn = 2 * 3.14159265358979323846;
constexpr int kPoints = 24; // of a helix in one turn; the error is a few 1e-6 of the radius
constexpr double kPiece = 8; // turns in one face: long ones take much longer to turn into triangles
const struct { double d, p, fine; } kSizes[] = {
    {2, 0.4, 0.25}, {2.5, 0.45, 0.35}, {3, 0.5, 0.35}, {4, 0.7, 0.5}, {5, 0.8, 0.5}, {6, 1, 0.75}, {8, 1.25, 1}, {10, 1.5, 1.25},
    {12, 1.75, 1.25}, {14, 2, 1.5}, {16, 2, 1.5}, {18, 2.5, 1.5}, {20, 2.5, 1.5}, {22, 2.5, 1.5}, {24, 3, 2}, {27, 3, 2},
    {30, 3.5, 2}, {33, 3.5, 2}, {36, 4, 3}, {42, 4.5, 3}, {48, 5, 3}, {56, 5.5, 4}, {64, 6, 4}};

// The parameter is the angle, so that points of two of them belong together by it.
Handle(Geom_BSplineCurve) coil(double r, double z, double pitch, int from, int to, double hand) {
    const int n = to - from + 1;
    Handle(TColgp_HArray1OfPnt) p = new TColgp_HArray1OfPnt(1, n);
    Handle(TColStd_HArray1OfReal) t = new TColStd_HArray1OfReal(1, n);
    for (int i = 0; i < n; ++i) {
        const double a = kTurn * (from + i) / kPoints;
        t->SetValue(i + 1, a);
        p->SetValue(i + 1, gp_Pnt(r * std::cos(a), hand * r * std::sin(a), pitch * a / kTurn + z));
    }
    GeomAPI_Interpolate g(p, t, false, 1e-9);
    const auto way = [&](double a) { return gp_Vec(-r * std::sin(a), hand * r * std::cos(a), pitch / kTurn); };
    g.Load(way(t->Value(1)), way(t->Value(n)), false);
    g.Perform();
    return g.IsDone() ? g.Curve() : Handle(Geom_BSplineCurve)();
}
} // namespace

static double usualPitch(double nominal, bool fine) {
    double best = 0, off = 1e300;
    for (const auto& s : kSizes) if (std::abs(s.d - nominal) < off) { off = std::abs(s.d - nominal); best = fine ? s.fine : s.p; }
    return std::min(best, nominal / 4);
}
double coarsePitch(double nominal) { return usualPitch(nominal, false); }
double finePitch(double nominal) { return usualPitch(nominal, true); }
ThreadSize threadFor(double diameter, bool hole, double pitch, bool fine, double depth) {
    if (!hole) return {diameter, pitch > 0 ? pitch : usualPitch(diameter, fine), depth};
    ThreadSize best;
    double off = 0.3;
    for (const auto& s : kSizes) {
        const double p = pitch > 0 ? pitch : fine ? s.fine : s.p;
        for (double d : {s.d, depth > 0 ? s.d : s.d - p, s.d - 2 * ThreadSize{s.d, p, depth}.depth()}) if (std::abs(d - diameter) < off - 1e-9) { off = std::abs(d - diameter); best = {s.d, p, depth}; }
    }
    if (best.nominal > 0) return best;
    const double p = pitch > 0 ? pitch : usualPitch(diameter * 1.15, fine);
    return {diameter + 2 * ThreadSize{0, p, depth}.depth(), p, depth};
}

// Four strips wind around the axis: the crest, a flank, the root and the other flank. They are straight from one
// helix to the next, and a horizontal cut through one is a straight line in its parameters. So the ends are exact
// without any boolean operation on these surfaces.
ThreadSides threadSides(double major, double minor, double crest, double pitch, double length, bool left) {
    if (!(minor > 0) || !(major > minor) || !(crest > 0) || !(pitch > 0) || !(length > 0) || length / pitch > 300) return {};
    const double flank = (major - minor) / std::sqrt(3.), root = pitch - crest - 2 * flank;
    if (root < 0.03 * (major - minor)) return {};
    const double r[5] = {major, major, minor, minor, major}, z[5] = {0, crest, crest + flank, crest + flank + root, pitch};
    const int first = -kPoints - 6, last = int(std::ceil(length / pitch * kPoints)) + 6;
    const auto low = [&](int i) { return -kTurn * z[i] / pitch; };
    const auto high = [&](int i) { return kTurn * (length - z[i]) / pitch; };
    BRepBuilderAPI_Sewing sew(1e-4);
    std::vector<double> cuts; // angles where one face ends and the next one begins
    for (double a = kPiece * kTurn; a < high(4) - 2.5 * kTurn; a += kPiece * kTurn) cuts.push_back(a);
    for (int i = 0; i < 4; ++i) {
        const auto a = coil(r[i], z[i], pitch, first, last, left ? -1 : 1), b = coil(r[i + 1], z[i + 1], pitch, first, last, left ? -1 : 1);
        if (a.IsNull() || b.IsNull()) return {};
        TColgp_Array2OfPnt poles(1, 2, 1, a->NbPoles()); // V runs along the helix: the kernel measures volumes exactly only that way round
        for (int k = 1; k <= a->NbPoles(); ++k) { poles.SetValue(1, k, a->Pole(k)); poles.SetValue(2, k, b->Pole(k)); }
        TColStd_Array1OfReal knots(1, 2);
        knots(1) = 0; knots(2) = 1;
        TColStd_Array1OfInteger times(1, 2);
        times(1) = times(2) = 2;
        Handle(Geom_BSplineSurface) s = new Geom_BSplineSurface(poles, knots, a->Knots(), times, a->Multiplicities(), 1, a->Degree());
        // The last strip meets the first one a turn later, so both need the corners of the other one there.
        std::vector<double> lower = cuts, upper = cuts;
        if (i == 0) for (double c : cuts) lower.push_back(c + kTurn);
        if (i == 3) for (double c : cuts) upper.push_back(c - kTurn);
        for (size_t k = 0; k <= cuts.size(); ++k) {
            const double a0 = k ? cuts[k - 1] : low(i), a1 = k < cuts.size() ? cuts[k] : high(i), b0 = k ? cuts[k - 1] : low(i + 1), b1 = k < cuts.size() ? cuts[k] : high(i + 1);
            std::vector<gp_Pnt2d> c{{0, a0}};
            std::sort(lower.begin(), lower.end());
            std::sort(upper.rbegin(), upper.rend());
            for (double t : lower) if (t > a0 + 1e-9 && t < a1 - 1e-9) c.push_back({0, t});
            c.push_back({0, a1});
            c.push_back({1, b1});
            for (double t : upper) if (t > b0 + 1e-9 && t < b1 - 1e-9) c.push_back({1, t});
            c.push_back({1, b0});
            BRepBuilderAPI_MakeWire wire;
            for (size_t j = 0; j < c.size(); ++j) {
                const gp_Pnt2d p = c[j], q = c[(j + 1) % c.size()];
                TopoDS_Edge e = BRepBuilderAPI_MakeEdge(new Geom2d_Line(p, gp_Dir2d(gp_Vec2d(p, q))), s, 0, p.Distance(q));
                BRepLib::BuildCurves3d(e);
                wire.Add(e);
            }
            if (!wire.IsDone()) return {};
            sew.Add(BRepBuilderAPI_MakeFace(s, wire.Wire()).Face());
        }
    }
    sew.Perform();
    if (sew.SewedShape().IsNull() || sew.SewedShape().ShapeType() != TopAbs_SHELL) return {};
    ThreadSides out;
    out.shell = TopoDS::Shell(sew.SewedShape());
    // Which way does it look?
    const TopoDS_Face some = TopoDS::Face(TopExp_Explorer(out.shell, TopAbs_FACE).Current());
    const BRepAdaptor_Surface on(some);
    gp_Pnt p;
    gp_Vec du, dv;
    on.D1((on.FirstUParameter() + on.LastUParameter()) / 2, (on.FirstVParameter() + on.LastVParameter()) / 2, p, du, dv);
    if ((du.Crossed(dv).Dot(gp_Vec(p.X(), p.Y(), 0)) > 0) == (some.Orientation() == TopAbs_REVERSED)) out.shell.Reverse();
    TopTools_IndexedDataMapOfShapeListOfShape faces;
    TopExp::MapShapesAndAncestors(out.shell, TopAbs_EDGE, TopAbs_FACE, faces);
    TopTools_ListOfShape free[2];
    for (int i = 1; i <= faces.Extent(); ++i) if (faces(i).Extent() == 1) {
        const BRepAdaptor_Curve c(TopoDS::Edge(faces.FindKey(i)));
        free[c.Value((c.FirstParameter() + c.LastParameter()) / 2).Z() > length / 2].Append(faces.FindKey(i));
    }
    for (int k = 0; k < 2; ++k) {
        BRepBuilderAPI_MakeWire wire;
        wire.Add(free[k]);
        if (free[k].Extent() != 4 || !wire.IsDone() || !wire.Wire().Closed()) return {};
        out.ends[k] = wire.Wire();
    }
    return out;
}

TopoDS_Shape threadRing(double major, double minor, double flat, double smooth, double pitch, double length, bool left) {
    const ThreadSides sides = smooth > 0 ? threadSides(major, minor, flat, pitch, length, left) : ThreadSides();
    if (!sides.ok()) return {};
    BRepBuilderAPI_Sewing sew(1e-4);
    sew.Add(sides.shell);
    const bool shaft = smooth < minor;
    for (int k = 0; k < 2; ++k) {
        const gp_Pln plane(gp_Pnt(0, 0, k * length), gp_Dir(0, 0, 1));
        const TopoDS_Wire round = BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(gp_Pnt(0, 0, k * length), gp_Dir(0, 0, 1)), smooth)).Edge()).Wire();
        BRepBuilderAPI_MakeFace ring(plane, shaft ? sides.ends[k] : round, true);
        ring.Add(shaft ? round : sides.ends[k]);
        if (!ring.IsDone()) return {};
        ShapeFix_Face right(ring.Face()); // which way round the hole runs depends on the hand of the thread
        right.FixOrientation();
        sew.Add(right.Face());
    }
    sew.Add(BRepBuilderAPI_MakeFace(gp_Cylinder(gp_Ax3(), smooth), 0, kTurn, 0, length).Face());
    sew.Perform();
    if (sew.SewedShape().IsNull() || sew.SewedShape().ShapeType() != TopAbs_SHELL) return {};
    TopoDS_Solid solid = BRepBuilderAPI_MakeSolid(TopoDS::Shell(sew.SewedShape()));
    BRepLib::OrientClosedSolid(solid);
    return solid;
}

} // namespace tabcad
