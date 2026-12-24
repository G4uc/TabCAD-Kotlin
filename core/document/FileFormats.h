#pragma once
#include "render/Mesh.h"
#include <memory>
#include <string>

namespace tabcad {

struct LoadedFile {
    TopoDS_Shape shape;                // exact model, or
    std::shared_ptr<const Mesh> mesh;  // triangles only (STL)
    std::string error;
    bool native = false;               // our own format: Save may overwrite it
};

// Detects the format from the content, because Android often hides extensions.
LoadedFile parseFile(const std::string& data);
std::string nativeBytes(const TopoDS_Shape& shape); // empty on failure
std::string stlBytes(const Mesh& mesh);

} // namespace tabcad
