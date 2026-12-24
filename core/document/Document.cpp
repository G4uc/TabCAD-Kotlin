#include "Document.h"
#include "FileFormats.h"
#include "core/kernel/Fillet.h"
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace tabcad {
namespace {
constexpr size_t kUndoSteps = 50;
TopoDS_Shape makeBlock() { return BRepPrimAPI_MakeBox(60., 40., 20.).Shape(); }
}

void Scene::setMesh(std::shared_ptr<const Mesh> mesh, bool changed) {
    static std::atomic<int> next{0};
    std::lock_guard<std::mutex> l(m_mutex);
    m_mesh = std::move(mesh);
    if (changed) m_revision = ++next;
}

Document::Document(const TopoDS_Shape& shape, const std::string& label) : m_steps{{shape, label}} { m_scene->setMesh(nullptr, true); }
Document::Document(std::shared_ptr<const Mesh> mesh) { m_scene->setMesh(std::move(mesh), true); }

std::unique_ptr<Document> Document::block() { return std::unique_ptr<Document>(new Document(makeBlock(), "Block")); }
std::unique_ptr<Document> Document::testPart() {
    return std::unique_ptr<Document>(new Document(
        BRepAlgoAPI_Cut(makeBlock(), BRepPrimAPI_MakeSphere(gp_Pnt(30, 0, 20), 10.).Shape()).Shape(), "Block with cut"));
}
std::unique_ptr<Document> Document::open(const std::string& data, std::string& error) {
    LoadedFile f = parseFile(data);
    error = f.error;
    if (!error.empty()) return nullptr;
    if (f.mesh) return std::unique_ptr<Document>(new Document(f.mesh));
    const auto mesh = buildMesh(f.shape);
    if (mesh->triangles.empty()) { error = "The file is damaged and cannot be displayed."; return nullptr; }
    std::unique_ptr<Document> d(new Document(f.shape, "Imported body"));
    d->m_scene->setMesh(mesh, false);
    d->m_native = f.native;
    return d;
}

void Document::setActive(bool active) {
    if (meshOnly()) return;
    if (!active) m_scene->setMesh(nullptr, false);
    else if (!m_scene->content().mesh) m_scene->setMesh(buildMesh(m_steps[m_at].shape), false);
}

std::string Document::fillet(std::uint32_t edgeId, int revision, double radius) {
    if (meshOnly()) return "Meshes cannot be edited yet.";
    if (!(edgeId & kEdgeBit) || revision != m_scene->content().revision) return "Select an edge first.";
    const TopoDS_Shape body = m_steps[m_at].shape;
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(body, TopAbs_EDGE, edges);
    const int index = int(edgeId & ~kEdgeBit);
    if (index < 1 || index > edges.Extent()) return "Select an edge first.";
    const OpResult r = filletEdges(body, {TopoDS::Edge(edges(index))}, radius);
    if (!r.ok) return r.error;
    const auto mesh = buildMesh(r.shape);
    if (mesh->triangles.empty()) return "The result cannot be displayed. The part is unchanged.";
    m_steps.resize(size_t(m_at) + 1);
    char label[48];
    std::snprintf(label, sizeof label, "Fillet %g mm", radius);
    m_steps.push_back({r.shape, label});
    if (m_steps.size() > kUndoSteps + 1) m_steps.erase(m_steps.begin());
    m_at = int(m_steps.size()) - 1;
    m_scene->setMesh(mesh, true);
    return {};
}

std::string Document::goTo(int step) {
    if (step < 0 || step >= int(m_steps.size()) || step == m_at) return "Nothing to change.";
    m_at = step;
    m_scene->setMesh(buildMesh(m_steps[m_at].shape), true);
    return {};
}

std::vector<std::string> Document::labels() const {
    std::vector<std::string> l;
    for (const auto& s : m_steps) l.push_back(s.label);
    return l;
}

std::string Document::fileBytes() const { return nativeBytes(m_steps[m_at].shape); }
std::string Document::exportStl() {
    const auto mesh = m_scene->content().mesh;
    return stlBytes(mesh ? *mesh : *buildMesh(m_steps[m_at].shape));
}
} // namespace tabcad
