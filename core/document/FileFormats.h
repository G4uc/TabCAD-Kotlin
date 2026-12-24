#pragma once
#include "render/Mesh.h"
#include <memory>
#include <string>
#include <vector>

namespace tabcad {

// One entry of the timeline.
struct Step {
    TopoDS_Shape shape; // the part after this step; null while it has no body
    std::string label;  // shown to the user, plain ASCII
    std::string data;   // how it was made, for example "fillet edge=27 radius=2"
};

struct LoadedFile {
    TopoDS_Shape shape;                // exact model, or
    std::shared_ptr<const Mesh> mesh;  // triangles only (STL)
    std::string error;
    bool native = false;               // our own format: Save may overwrite it
    std::vector<Step> steps;           // the timeline, when the file has a readable one
    int at = 0;                        // the step that `shape` belongs to
    bool timelineLost = false;         // it had one, but it is damaged
};

// Detects the format from the content, because Android often hides extensions.
LoadedFile parseFile(const std::string& data);
std::string nativeBytes(const TopoDS_Shape& shape); // empty on failure
// The current shape comes first and the timeline after it, so versions without a
// timeline still open the file.
std::string nativeBytes(const std::vector<Step>& steps, int at);
std::string stlBytes(const Mesh& mesh);

} // namespace tabcad
