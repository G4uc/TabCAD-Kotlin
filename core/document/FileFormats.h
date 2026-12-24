#pragma once
#include "core/drawing/Drawing.h"
#include "core/model/Model.h"
#include "render/Mesh.h"
#include <memory>
#include <string>
#include <vector>

namespace tabcad {

struct LoadedFile {
    TopoDS_Shape shape;                // exact model, or
    std::shared_ptr<const Mesh> mesh;  // triangles only (STL)
    std::string error;
    bool native = false;               // our own format: Save may overwrite it
    Model model;                       // the timeline, when the file has a readable one
    int at = 0;                        // the step that `shape` belongs to
    bool timelineLost = false;         // it had one, but it is damaged
    std::shared_ptr<const Drawing> drawing; // null when there is none
};

// Detects the format from the content, because Android often hides extensions.
LoadedFile parseFile(const std::string& data);
std::string nativeBytes(const TopoDS_Shape& shape); // empty on failure
// The current shape comes first and the timeline after it, so versions without a
// timeline still open the file.
std::string nativeBytes(const Model& model, int at, const Drawing* drawing = nullptr);
std::string stlBytes(const Mesh& mesh);

} // namespace tabcad
