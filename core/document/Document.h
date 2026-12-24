#pragma once
#include "render/Camera.h"
#include "core/document/FileFormats.h"
#include "core/kernel/Fillet.h"
#include "render/Mesh.h"
#include <TopoDS_Shape.hxx>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace tabcad {

// What the 3D view needs from a part. The only piece shared between threads.
class Scene {
public:
    struct Content {
        std::shared_ptr<const Mesh> mesh;
        int revision;
        std::shared_ptr<const Mesh> preview; // drawn in place of the mesh while a command is open
    };
    Content content() const { std::lock_guard<std::mutex> l(m_mutex); return {m_mesh, m_revision, m_preview}; }
    void setMesh(std::shared_ptr<const Mesh> mesh, bool changed); // also ends the preview
    void setPreview(std::shared_ptr<const Mesh> mesh) { std::lock_guard<std::mutex> l(m_mutex); m_preview = std::move(mesh); }

    Camera camera;            // used by the view only
    bool cameraReady = false, cameraEmpty = false; // set up at all, and for a file without a body

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<const Mesh> m_mesh, m_preview;
    int m_revision = 0; // changes with the model, unique across parts
};

// One open part with its history. All calls must come from one thread.
class Document {
public:
    static std::unique_ptr<Document> empty();
    static std::unique_ptr<Document> block();
    static std::unique_ptr<Document> testPart();
    static std::unique_ptr<Document> open(const std::string& data, std::string& error);

    // Commands return an empty text, or the reason why nothing changed. With `preview`
    // the part stays as it is and only the view shows what would happen.
    // `ids` are picked edges, or faces to round all their edges.
    std::string fillet(const std::vector<std::uint32_t>& ids, int revision, double radius, bool preview = false);
    std::string box(double length, double width, double height, bool preview = false);
    void endPreview();
    bool filletWorks(const std::vector<std::uint32_t>& ids, int revision, double radius) const;
    std::string goTo(int step);

    void setActive(bool active); // parts in the background keep no triangles
    bool meshOnly() const { return m_steps.empty(); }
    bool noBody() const { return !meshOnly() && m_steps[size_t(m_at)].shape.IsNull(); }
    bool native() const { return m_native; }
    int step() const { return m_at; }
    std::vector<std::string> labels() const;
    std::string save(); // empty on failure
    bool timelineSaved() const { return m_timelineSaved; } // false when the last save had to leave it out
    std::string exportStl();
    std::string backup() { return meshOnly() ? exportStl() : save(); }
    const std::shared_ptr<Scene>& scene() const { return m_scene; }

private:
    struct Result { std::string key, error; TopoDS_Shape shape; std::shared_ptr<const Mesh> mesh; };
    explicit Document(std::vector<Step> steps, int at = 0);
    explicit Document(std::shared_ptr<const Mesh> mesh);
    const TopoDS_Shape& shape() const { return m_steps[size_t(m_at)].shape; }
    std::vector<TopoDS_Edge> pickedEdges(const std::vector<std::uint32_t>& ids, int revision) const; // empty when one is not there
    std::string run(const std::string& key, const std::string& label, bool preview, const std::function<OpResult()>& make);
    std::vector<Step> m_steps; // m_at is the one shown, later ones can be redone
    int m_at = 0;
    bool m_native = false, m_timelineSaved = true;
    Result m_last; // of the last command, so that OK after a preview costs nothing
    std::shared_ptr<Scene> m_scene = std::make_shared<Scene>();
};

} // namespace tabcad
