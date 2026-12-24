#pragma once
#include "Body.h"
#include "core/sketch/Regions.h"
#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>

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
Outcome fillet(const Body& in, const std::vector<TopoDS_Edge>& edges, double radius, const std::string& step);
Outcome chamfer(const Body& in, const std::vector<TopoDS_Edge>& edges, double distance, const std::string& step);

} // namespace tabcad
