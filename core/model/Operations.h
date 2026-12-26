#pragma once
#include "Body.h"
#include "core/sketch/Regions.h"
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>
#include <gp_Trsf.hxx>

namespace tabcad {

struct Outcome {
    Body body;
    std::string error; // for the user; the body is null then
    bool ok() const { return error.empty(); }
};
enum class Combine { Join, Cut, Intersect, NewBody };

// A flat face to start from, with a name for each of its edges
struct ProfileFace {
    TopoDS_Face face;
    gp_Dir up; // away from the material, or the normal of the sketch
    std::vector<std::pair<TopoDS_Shape, std::string>> edges;
};
gp_Pnt place(const gp_Ax3& plane, Dot p);
Dot flat(const gp_Ax3& plane, const gp_Pnt& p); // dropped onto the plane
ProfileFace profileFace(const Sketch& s, const Region& r, const gp_Ax3& plane);
TopoDS_Edge curveEdge(const Sketch& s, const SketchCurve& c, const gp_Ax3& plane);
bool profileFace(const Body& body, const TopoDS_Face& face, ProfileFace& out); // false when it is not flat

// `step` is the id of the step, the first part of every new name.
Outcome extrude(const Body& in, const std::vector<ProfileFace>& profiles, double from, double to, Combine how, const std::string& step, double taper = 0); // degrees
Outcome revolve(const Body& in, const std::vector<ProfileFace>& profiles, const gp_Ax1& axis, double fromDegrees, double toDegrees, Combine how, const std::string& step);
Outcome sweepAlong(const Body& in, const std::vector<ProfileFace>& profiles, const std::vector<TopoDS_Edge>& path, Combine how, const std::string& step);
Outcome loft(const Body& in, const std::vector<ProfileFace>& profiles, bool ruled, Combine how, const std::string& step);
Outcome shell(const Body& in, const std::vector<TopoDS_Face>& open, double thickness, const std::string& step);
// Where a shell can get impossible: at the distances between parallel faces and at half of them, and at radii. In order.
std::vector<double> shellLimits(const TopoDS_Shape& in);
Outcome fillet(const Body& in, const std::vector<TopoDS_Edge>& edges, double radius, const std::string& step);
Outcome chamfer(const Body& in, const std::vector<TopoDS_Edge>& edges, double distance, const std::string& step);

// Moves the bodies that these faces belong to: first turned around the middle of them (degrees around X, Y and Z),
// then shifted. With `copy` they also stay where they were.
Outcome move(const Body& in, const std::vector<TopoDS_Face>& of, const gp_Vec& by, const gp_Vec& turn, bool copy, const std::string& step);
gp_Pnt middleOf(const Body& in, const std::vector<TopoDS_Face>& of); // of the box around those bodies
gp_Pnt middleOf(const TopoDS_Shape& shape);
// Adds the bodies of another file: first turned around their middle, then shifted.
Outcome insertPart(const Body& in, const Body& part, const gp_Vec& by, const gp_Vec& turn, const std::string& step);
// A place where bodies are put together
struct Seat {
    gp_Pnt at;
    gp_Dir up;
    bool line = false; // only the axis counts: of a round face or a straight edge
    bool out = false;  // `up` leads out of the material
};
bool seatOn(const Body& body, const TopoDS_Shape& picked, Seat& seat); // a flat or round face, a straight or round edge
struct Fit { bool touch = false, flip = false; double offset = 0, angle = 0; }; // touch: only flush, not centre on centre; degrees
// Moves the bodies that `moving` belong to so that `from` comes to `to`: flat faces against each other, axes into one line.
Outcome align(const Body& in, const std::vector<TopoDS_Face>& moving, const Seat& from, const Seat& to, const Fit& fit, const std::string& step);
// The bodies with these keys at another place, the others as they are
Outcome carry(const Body& in, const std::vector<std::string>& keys, const gp_Trsf& where, const std::string& step);
// The bodies that a face or an edge belongs to, by their keys
std::vector<std::string> bodiesAt(const Body& in, const TopoDS_Shape& faceOrEdge);
// Copies of the bodies that these faces belong to, one at each of `places`: bodies of their own, or joined with them.
Outcome repeat(const Body& in, const std::vector<TopoDS_Face>& of, const std::vector<gp_Trsf>& places, bool join, const std::string& step);
// Joins, cuts or intersects whole bodies. With `keep` the tools also stay as they were.
Outcome combineBodies(const Body& in, const TopoDS_Face& target, const std::vector<TopoDS_Face>& tools, Combine how, bool keep, const std::string& step);
// Cuts the bodies in two along a plane; both sides stay.
Outcome split(const Body& in, const std::vector<TopoDS_Face>& of, const gp_Ax3& plane, const std::string& step);
struct ThreadSpec {
    double nominal = 0, pitch = 0;       // 0 = the one that fits the face, and its coarse pitch
    double turns = 0;                    // in place of the pitch: how many go into the length
    double groove = 0;                   // how wide the groove of the bolt is at the top, 0 = as the pitch wants it. The hole gets what fits it.
    bool fine = false;                   // the finer one of the usual pitches
    bool left = false, otherEnd = false; // a part of the length starts at one end or at the other one
    double length = 0, offset = 0;       // 0 = everything
    double gap = 0;                      // taken from the material, so that printed parts turn easily
};
// Cuts a real thread into a round shaft or hole. `name` tells its size.
Outcome thread(const Body& in, const TopoDS_Face& face, ThreadSpec spec, const std::string& step, std::string& name);

} // namespace tabcad
