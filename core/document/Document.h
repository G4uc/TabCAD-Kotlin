#pragma once
#include "render/Camera.h"
#include "render/Mesh.h"
#include <TopoDS_Shape.hxx>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace tabcad {

// What the 3D view needs from a part. The only piece shared between threads.
class Scene {
public:
    struct Content { std::shared_ptr<const Mesh> mesh; int revision; };
    Content content() const { std::lock_guard<std::mutex> l(m_mutex); return {m_mesh, m_revision}; }
    void setMesh(std::shared_ptr<const Mesh> mesh, bool changed);

    Camera camera;            // used by the view only
    bool cameraReady = false;

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<const Mesh> m_mesh;
    int m_revision = 0; // changes with the model, unique across parts
};

// One open part with its history. All calls must come from one thread.
class Document {
public:
    static std::unique_ptr<Document> block();
    static std::unique_ptr<Document> testPart();
    static std::unique_ptr<Document> open(const std::string& data, std::string& error);

    // Both return an empty text, or the reason why nothing changed.
    std::string fillet(std::uint32_t edgeId, int revision, double radius);
    std::string goTo(int step);

    void setActive(bool active); // parts in the background keep no triangles
    bool meshOnly() const { return m_steps.empty(); }
    bool native() const { return m_native; }
    int step() const { return m_at; }
    std::vector<std::string> labels() const;
    std::string save() const { return meshOnly() ? std::string() : fileBytes(); }
    std::string exportStl();
    std::string backup() { return meshOnly() ? exportStl() : fileBytes(); }
    const std::shared_ptr<Scene>& scene() const { return m_scene; }

private:
    struct Step { TopoDS_Shape shape; std::string label; };
    explicit Document(const TopoDS_Shape& shape, const std::string& label);
    explicit Document(std::shared_ptr<const Mesh> mesh);
    std::string fileBytes() const;
    std::vector<Step> m_steps; // m_at is the one shown, later ones can be redone
    int m_at = 0;
    bool m_native = false;
    std::shared_ptr<Scene> m_scene = std::make_shared<Scene>();
};

} // namespace tabcad
