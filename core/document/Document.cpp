#include "Document.h"
#include "core/kernel/TestPart.h"
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRep_Tool.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <atomic>
#include <cmath>
#include <cstdio>

namespace tabcad {
namespace {
constexpr size_t kMaxSteps = 1000;
constexpr double kMaxSize = 100000; // mm
template <class... T> std::string format(const char* f, T... v) { char b[160]; std::snprintf(b, sizeof b, f, v...); return b; }
}

void Scene::setMesh(std::shared_ptr<const Mesh> mesh, bool changed) {
    static std::atomic<int> next{0};
    std::lock_guard<std::mutex> l(m_mutex);
    m_mesh = std::move(mesh);
    m_preview = nullptr;
    if (changed) m_revision = ++next;
}

Document::Document(std::vector<Step> steps, int at) : m_steps(std::move(steps)), m_at(at) { m_scene->setMesh(nullptr, true); }
Document::Document(std::shared_ptr<const Mesh> mesh) { m_scene->setMesh(std::move(mesh), true); }

std::unique_ptr<Document> Document::empty() { return std::unique_ptr<Document>(new Document({{{}, "New file", "new"}})); }
std::unique_ptr<Document> Document::block() { return std::unique_ptr<Document>(new Document({{BRepPrimAPI_MakeBox(60., 40., 20.).Shape(), "Block", "body"}})); }
std::unique_ptr<Document> Document::testPart() { return std::unique_ptr<Document>(new Document({{TestPart::make(), "Plate with pocket", "body"}})); }
std::unique_ptr<Document> Document::open(const std::string& data, std::string& error) {
    LoadedFile f = parseFile(data);
    error = f.error;
    if (!error.empty()) return nullptr;
    if (f.mesh) return std::unique_ptr<Document>(new Document(f.mesh));
    const auto mesh = buildMesh(f.shape);
    if (!f.shape.IsNull() && mesh->triangles.empty()) { error = "The file is damaged and cannot be displayed."; return nullptr; }
    if (f.steps.empty()) { f.steps = {{f.shape, f.timelineLost ? "Body, its timeline was damaged" : "Imported body", "body"}}; f.at = 0; }
    std::unique_ptr<Document> d(new Document(std::move(f.steps), f.at));
    d->m_scene->setMesh(mesh, false);
    d->m_native = f.native;
    return d;
}

void Document::setActive(bool active) {
    if (meshOnly()) return;
    m_last = {};
    if (!active) m_scene->setMesh(nullptr, false);
    else if (!m_scene->content().mesh) m_scene->setMesh(buildMesh(shape()), false);
}

// ---- commands --------------------------------------------------------------------

std::string Document::run(const std::string& key, const std::string& label, bool preview, const std::function<OpResult()>& make) {
    if (m_last.key != key) {
        const OpResult r = make();
        m_last = {key, r.error, r.shape, r.ok ? buildMesh(r.shape) : nullptr};
        if (r.ok && m_last.mesh->triangles.empty()) m_last.error = "The result cannot be displayed. The part is unchanged.";
    }
    if (!m_last.error.empty()) { m_scene->setPreview(nullptr); return m_last.error; }
    if (preview) { m_scene->setPreview(m_last.mesh); return {}; }
    if (m_steps.size() >= kMaxSteps) return "The timeline is full.";
    const Result done = std::move(m_last);
    m_last = {};
    m_steps.resize(size_t(m_at) + 1);
    m_steps.push_back({done.shape, label, key.substr(0, key.find('|'))});
    m_at = int(m_steps.size()) - 1;
    m_scene->setMesh(done.mesh, true);
    return {};
}
void Document::endPreview() {
    m_scene->setPreview(nullptr);
    m_last = {};
}

std::vector<TopoDS_Edge> Document::pickedEdges(const std::vector<std::uint32_t>& ids, int revision) const {
    if (meshOnly() || revision != m_scene->content().revision || shape().IsNull()) return {};
    TopTools_IndexedMapOfShape edges, faces, picked;
    TopExp::MapShapes(shape(), TopAbs_EDGE, edges);
    TopExp::MapShapes(shape(), TopAbs_FACE, faces);
    for (const std::uint32_t id : ids) {
        const bool isEdge = id & kEdgeBit;
        const auto& all = isEdge ? edges : faces;
        const int index = int(id & ~kEdgeBit);
        if (index < 1 || index > all.Extent()) return {};
        if (isEdge) { picked.Add(all(index)); continue; }
        const TopoDS_Face& face = TopoDS::Face(all(index));
        for (TopExp_Explorer e(face, TopAbs_EDGE); e.More(); e.Next()) {
            const TopoDS_Edge& edge = TopoDS::Edge(e.Current());
            if (!BRep_Tool::Degenerated(edge) && !BRep_Tool::IsClosed(edge, face)) picked.Add(edge); // no poles and seams
        }
    }
    std::vector<TopoDS_Edge> result;
    for (int i = 1; i <= picked.Extent(); ++i) result.push_back(TopoDS::Edge(picked(i)));
    return result;
}

std::string Document::fillet(const std::vector<std::uint32_t>& ids, int revision, double radius, bool preview) {
    if (meshOnly()) return "Meshes cannot be edited yet.";
    const auto edges = pickedEdges(ids, revision);
    if (edges.empty()) return "Select an edge first.";
    std::string key = "fillet items=";
    for (const std::uint32_t id : ids) key += format(id & kEdgeBit ? "e%u," : "f%u,", id & ~kEdgeBit);
    key.back() = ' ';
    return run(key + format("radius=%.12g|%d", radius, revision), format("Fillet %g mm", radius), preview,
               [&] { return filletEdges(shape(), edges, radius); });
}
bool Document::filletWorks(const std::vector<std::uint32_t>& ids, int revision, double radius) const {
    const auto edges = pickedEdges(ids, revision);
    return !edges.empty() && filletEdges(shape(), edges, radius).ok;
}

std::string Document::box(double length, double width, double height, bool preview) {
    if (!noBody()) return "This file already has a body.";
    for (double v : {length, width, height}) if (!(v >= 0.01 && v <= kMaxSize)) return "Sizes can be from 0.01 to 100000 mm.";
    return run(format("box length=%.12g width=%.12g height=%.12g|%d", length, width, height, m_scene->content().revision),
               format("Box %g x %g x %g mm", length, width, height), preview, [&] {
                   OpResult r;
                   r.shape = BRepPrimAPI_MakeBox(length, width, height).Shape();
                   r.ok = true;
                   return r;
               });
}

std::string Document::goTo(int step) {
    if (step < 0 || step >= int(m_steps.size()) || step == m_at) return "Nothing to change.";
    const TopoDS_Shape& wanted = m_steps[size_t(step)].shape;
    const auto mesh = buildMesh(wanted);
    if (!wanted.IsNull() && mesh->triangles.empty()) return "This step is damaged and cannot be shown.";
    m_at = step;
    m_last = {};
    m_scene->setMesh(mesh, true);
    return {};
}

std::vector<std::string> Document::labels() const {
    std::vector<std::string> l;
    for (const auto& s : m_steps) l.push_back(s.label);
    return l;
}

std::string Document::exportStl() {
    if (noBody()) return {};
    const auto mesh = m_scene->content().mesh;
    return stlBytes(mesh ? *mesh : *buildMesh(shape()));
}

std::string Document::save() {
    if (meshOnly()) return {};
    std::string bytes = nativeBytes(m_steps, m_at);
    m_timelineSaved = !bytes.empty();
    if (bytes.empty() && !noBody()) bytes = nativeBytes(shape()); // too long a history must not cost the part
    return bytes;
}
} // namespace tabcad
