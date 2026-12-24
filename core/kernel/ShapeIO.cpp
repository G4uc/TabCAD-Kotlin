#include "ShapeIO.h"
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BinTools.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <exception>
#include <sstream>

namespace tabcad {
namespace {
// OCCT ignores read errors and would go on for as many items as a damaged count says.
constexpr auto kStopAtDamage = std::ios::failbit | std::ios::badbit;
TopoDS_Shape usable(const TopoDS_Shape& s) {
    return !s.IsNull() && TopExp_Explorer(s, TopAbs_FACE).More() ? s : TopoDS_Shape();
}
}

std::string shapeToBytes(const TopoDS_Shape& shape) {
    std::ostringstream out(std::ios::binary);
    BinTools::Write(shape, out, Standard_False, Standard_False, BinTools_FormatVersion_CURRENT);
    return out.good() ? out.str() : std::string();
}
TopoDS_Shape shapeFromBytes(const std::string& bytes) {
    try {
        std::istringstream in(bytes, std::ios::binary);
        in.exceptions(kStopAtDamage);
        TopoDS_Shape s;
        BinTools::Read(s, in);
        return usable(s);
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {
    }
    return {};
}
TopoDS_Shape shapeFromBrepText(const std::string& text) {
    try {
        std::istringstream in(text);
        in.exceptions(kStopAtDamage);
        TopoDS_Shape s;
        BRep_Builder b;
        BRepTools::Read(s, in, b);
        return usable(s);
    } catch (const Standard_Failure&) {
    } catch (const std::exception&) {
    }
    return {};
}
} // namespace tabcad
