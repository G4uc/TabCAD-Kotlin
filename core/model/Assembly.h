#pragma once
#include "Operations.h"
#include <array>

namespace tabcad {

// A place on a part that goes with it wherever the part is moved: `z` leads out of a flat face, or along an axis
struct Mount {
    gp_Ax3 frame;
    bool out = false; // z leads out of the material
};
// On a flat or round face, or a straight or round edge; false for others
bool mountOn(const Body& body, const TopoDS_Shape& picked, Mount& mount);
// From the origin of the file to the frame
gp_Trsf at(const gp_Ax3& frame);
// Where the part goes so that `from` meets `to`, turned as little as possible; flat faces against each other
gp_Trsf meeting(const Mount& from, const Mount& to);
// Twelve numbers in one line
std::string written(const gp_Trsf& t);
bool readPlace(const std::string& text, gp_Trsf& t);
bool still(const gp_Trsf& t); // moves nothing

// How the kinds of joints move. Angles in degrees.
enum class JointKind { Rigid, Revolute, Slider, Cylindrical, PinSlot, Planar, Ball, Count };
struct JointMove { const char *key, *name, *low, *high; }; // the value, how the user knows it, and its limits
JointKind jointKind(const std::string& type);
const char* jointName(JointKind kind);
const std::vector<JointMove>& movesOf(JointKind kind);
struct Pose { double turn = 0, slide = 0, slide2 = 0, turnx = 0, turny = 0, way = 0; bool upright = false; }; // upright: slides along the axis, else across it, turned by `way`
gp_Trsf moved(const Pose& pose);
double lean(const Pose& pose); // of a ball: degrees away from its axis

// Two bodies that are partly at the same place
struct Clash { std::string a, b; double volume = 0; TopoDS_Shape common; };
std::vector<Clash> clashes(const Body& body, const std::vector<std::string>& among);
bool clash(const Body& body, const std::string& a, const std::string& b); // is there one between these two?

// The same for bodies of the same shape, wherever they are; a left part is not the same as a right one
std::string likeness(const TopoDS_Shape& solid);

} // namespace tabcad
