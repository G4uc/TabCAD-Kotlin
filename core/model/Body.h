#pragma once
#include <TopTools_DataMapOfShapeInteger.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <string>
#include <vector>

namespace tabcad {

// A shape whose faces have names that tell which step made them and from what. A name
// stays the same when sizes change, so later steps find their faces and edges again.
struct Body {
    TopoDS_Shape shape;             // a solid, or a compound of solids; null = no body
    std::vector<std::string> names; // of face i + 1 in TopExp::MapShapes order
    bool empty() const { return shape.IsNull(); }
};

// Names collected while an operation runs
class FaceNames {
public:
    void set(const TopoDS_Shape& face, const std::string& name) { if (!m_index.IsBound(face)) { m_index.Bind(face, int(m_names.size())); m_names.push_back(name); } }
    const std::string* find(const TopoDS_Shape& face) const { const int* i = m_index.Seek(face); return i ? &m_names[size_t(*i)] : nullptr; }
    void add(const Body& body);

private:
    TopTools_DataMapOfShapeInteger m_index;
    std::vector<std::string> m_names;
};

// Names every face of `shape`: a known name, else the one of the face of `before` that it
// is a part of, else a new one that is made of `step` and its neighbours.
Body nameBody(const TopoDS_Shape& shape, const FaceNames& known, const Body& before, const std::string& step);
Body baseBody(const TopoDS_Shape& shape, const std::string& step); // numbered faces

std::string shortened(const std::string& name); // long names become a checksum
std::string edgeName(const Body& body, const TopoDS_Edge& edge); // the two faces beside it
gp_Pnt middle(const TopoDS_Edge& edge);
gp_Pnt middle(const TopoDS_Face& face); // a point that is really in the face
// Null when it does not exist any more; `near` decides among several with this name.
TopoDS_Face findFace(const Body& body, const std::string& name, const gp_Pnt& near);
TopoDS_Edge findEdge(const Body& body, const std::string& name, const gp_Pnt& near);

double volumeOf(const TopoDS_Shape& shape);
// One solid, or a compound of solids; null when there is none.
TopoDS_Shape onlySolids(const TopoDS_Shape& shape);

} // namespace tabcad
