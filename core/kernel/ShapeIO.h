#pragma once
#include <TopoDS_Shape.hxx>
#include <string>

namespace tabcad {
// Exact geometry as bytes, without display triangles.
std::string shapeToBytes(const TopoDS_Shape& shape);
// Accept TabCAD binary geometry or a text .brep file. Null shape when unreadable.
TopoDS_Shape shapeFromBytes(const std::string& bytes);
TopoDS_Shape shapeFromBrepText(const std::string& text);
}
