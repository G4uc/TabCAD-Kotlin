#pragma once
#include "render/Mesh.h"
#include <string>

// Files for 3D printing. All of them are in millimetres.
namespace tabcad {

enum class MeshFormat { Stl, ThreeMf, Obj };
enum class Quality { Coarse, Medium, Fine };

struct PrintCheck {
    int triangles = 0;
    int open = 0;         // edges with a triangle on one side only; 0 = closed, as a printer needs it
    double volume = 0;    // mm³
    double size[3] = {};  // mm
};

std::shared_ptr<const Mesh> meshFor(const TopoDS_Shape& shape, Quality quality);
PrintCheck checkForPrint(const Mesh& mesh);
std::string meshBytes(const Mesh& mesh, MeshFormat format); // empty on failure

} // namespace tabcad
