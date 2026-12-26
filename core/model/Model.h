#pragma once
#include "Assembly.h"
#include "Operations.h"
#include "Picture.h"
#include "core/params/Expression.h"
#include <functional>
#include <map>
#include <memory>

namespace tabcad {

// Something that a step uses, by a name that survives changes of earlier steps:
//   f:<face>  e:<edge>  r:<sketch step>:<region key>  c:<sketch step>:<curve>
//   p:XY p:XZ p:YZ  a:X a:Y a:Z  w:<step of a construction plane>:  x:<step of a construction axis>:
struct Item {
    std::string role, name;
    gp_Pnt near; // decides when the name fits several; for regions in the plane of the sketch
};
struct Projection { int id = 0; Item edge; }; // the curve or point of the sketch that follows an edge

// What the user asked for in one step
struct Feature {
    int id = 0;
    std::string kind; // new body box sketch extrude revolve sweep loft shell fillet chamfer move thread mirror rectangular circular combine split
                      // insert align svg joint asbuilt rigidgroup ground contact jointorigin
                      // offsetplane angleplane midplane tangentplane axis crossaxis normalaxis canvas
    std::map<std::string, std::string> values; // expressions and choices
    std::vector<Item> items;
    bool suppressed = false;
    Sketch sketch;
    std::vector<Projection> projections;
    std::shared_ptr<const Body> part; // insert: the bodies as they were in the other file
    std::shared_ptr<const Picture> picture; // canvas

    std::string value(const std::string& key, const std::string& other = {}) const { const auto v = values.find(key); return v == values.end() ? other : v->second; }
    std::vector<const Item*> with(const std::string& role) const;
};

// A step with its result
struct Step {
    std::shared_ptr<const Feature> feature;
    Body body;                                      // the part after this step
    std::vector<Solids> bodies;                     // and its bodies
    std::string label, error;                       // with an error the step changes nothing
    std::vector<double> numbers;                    // what its expressions gave
    gp_Ax3 plane;                                   // construction planes, sketches and pictures: where it lies, for a picture its middle,
    std::shared_ptr<const Sketch> sketch;           // the drawing with the current sizes,
    std::shared_ptr<const std::vector<Region>> regions; // and its areas
    std::vector<gp_Ax1> pulls;                      // where the arrows to pull start, and their directions
    gp_Ax1 axis;                                    // construction axes
    std::vector<std::vector<std::string>> together; // bodies that hang together from this step on, by their keys
    std::vector<std::string> marked;                // bodies that a step of the kind ground or contact is about
    Pose pose;                                      // joints: how far it is moved, together with what it follows
    double wide = 0, high = 0, alpha = 1;           // pictures: millimetres, and how much hides what is behind
    bool isSketch() const { return feature->kind == "sketch" || isSvg(); }
    bool isSvg() const { return feature->kind == "svg"; } // the file is in feature->sketch, and stays as it was read
    bool isPlane() const { return ends("plane"); }
    bool isAxis() const { return ends("axis") || isOrigin(); }
    bool isOrigin() const { return feature->kind == "jointorigin"; } // it goes with its part, so later steps ask Model::originOf()
    bool isJoint() const { return feature->kind == "joint" || feature->kind == "asbuilt"; }
    bool isAssembly() const { return isJoint() || feature->kind == "rigidgroup" || feature->kind == "ground" || feature->kind == "contact"; }
    bool isCanvas() const { return feature->kind == "canvas"; }
    bool isConstruction() const { return isPlane() || isAxis() || isCanvas(); } // the body stays as it was
    bool stands() const { return error.empty() && !feature->suppressed; }
private:
    bool ends(const char* with) const { const std::string& k = feature->kind; const std::string w = with; return k.size() >= w.size() && k.compare(k.size() - w.size(), w.size(), w) == 0; }
};
using StepPtr = std::shared_ptr<const Step>;

struct Model {
    std::vector<StepPtr> steps;
    Parameters parameters;

    int find(int id) const; // index of the step with this id, or -1
    int nextId() const;
    // The result of `feature` after the first `count` steps
    Step compute(std::shared_ptr<const Feature> feature, size_t count) const;
    void computeFrom(size_t first, bool changed); // later steps; `changed` = something before them did
    void restore(); // sketches and numbers after reading a file; the bodies are kept
    bool uses(size_t step, int id) const; // the sketch, construction plane or axis
    // A new name in every expression that uses the parameter
    void rename(const std::string& from, const std::string& to);
    bool mentions(const std::string& name) const;
    // The flat faces that a step of the kind extrude, revolve ... starts from
    std::string profiles(const Feature& f, const Body& body, size_t count, bool separate, std::vector<ProfileFace>& out) const;
    // Assemblies, see Joints.cpp
    std::string originOf(const Feature& f, const Body& body, Mount& mount) const; // of a joint origin, where its part is in `body`
    std::vector<std::string> hanging(std::vector<std::string> keys, size_t count) const; // with all bodies that are joined with them
    std::vector<std::string> grounded(size_t count) const;
    // Remembers how the parts stand to each other. Everything else of the step is known already.
    std::string settle(Feature& f, const Body& body, size_t count) const;
    const Item* anchor(const Item& item) const; // the face or edge that a joint origin sits on; other items stay what they are
    std::string placeSvg(const Feature& f, const Body& body, size_t count, Step& out) const; // without its areas

private:
    std::vector<double> numbers(const Feature& f) const;
    std::string label(const Feature& f, size_t count, const std::map<std::string, double>& numbers) const;
    std::string planeOf(const Item& item, const Body& body, size_t count, gp_Ax3& plane) const; // of a plane, a flat face or a line of a sketch
    const Step* construction(const std::string& name, size_t count) const; // null when it is gone
    std::string mountOf(const Item& item, const Body& body, size_t count, Mount& mount) const;
    Outcome assemble(const Feature& f, const Body& before, size_t count, const std::string& step, Step& out) const;
    std::string poseOf(const Feature& f, size_t count, Pose& pose) const;
    std::string locate(const Feature& f, const Body& body, size_t count, Step& out) const;
    using AxisOf = std::function<std::string(const char* role, gp_Ax1& axis)>;
    using Number = std::function<double(const char* key, double low, double high)>;
    std::string construct(const Feature& f, const Body& before, size_t count, const AxisOf& axisOf, const Number& number, const std::string& problem, Step& out) const;
};

gp_Ax3 facePlane(const gp_Pnt& on, const gp_Dir& up);
// Adds the edge to the sketch as a fixed curve; false when its shape is not supported.
bool project(Sketch& s, const gp_Ax3& plane, const TopoDS_Edge& edge, int& id);

} // namespace tabcad
