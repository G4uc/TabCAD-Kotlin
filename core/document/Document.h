#pragma once
#include "core/document/Export.h"
#include "core/document/FileFormats.h"
#include "core/model/Measure.h"
#include "core/model/Model.h"
#include "render/Camera.h"
#include "render/Mesh.h"
#include <list>
#include <map>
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
        std::shared_ptr<const std::vector<MeshBody>> bodies; // of the mesh, with the paints that they have now
    };
    Content content() const { std::lock_guard<std::mutex> l(m_mutex); return {m_mesh, m_revision, m_preview, m_bodies}; }
    void setMesh(std::shared_ptr<const Mesh> mesh, bool changed); // also ends the preview
    void setPreview(std::shared_ptr<const Mesh> mesh) { std::lock_guard<std::mutex> l(m_mutex); m_preview = std::move(mesh); }

    void setBodies(std::vector<MeshBody> bodies) { std::lock_guard<std::mutex> l(m_mutex); m_bodies = std::make_shared<const std::vector<MeshBody>>(std::move(bodies)); }

    Camera camera;            // used by the view only
    bool cameraReady = false, cameraEmpty = false; // set up at all, and for a file without a body

private:
    mutable std::mutex m_mutex;
    std::shared_ptr<const Mesh> m_mesh, m_preview;
    std::shared_ptr<const std::vector<MeshBody>> m_bodies;
    int m_revision = 0; // changes with the model, unique across parts
};

// One open part with its timeline. All calls must come from one thread.
//
// Commands are lines of text:
//   kind=extrude
//   distance=10 mm
//   operation=cut                  (also "auto")
//   @profile=4194305 4194306       picked ids, or names such as p:XY and a:Z
// A role that is missing keeps what the step had before.
class Document {
public:
    static std::unique_ptr<Document> empty();
    static std::unique_ptr<Document> block();
    static std::unique_ptr<Document> testPart();
    static std::unique_ptr<Document> open(const std::string& data, std::string& error);

    // Commands return an empty text, or the reason why nothing changed. With `preview`
    // the part stays as it is and only the view shows what would happen.
    // Step -1 adds a new step behind the current one, others are changed.
    std::string apply(int step, const std::string& spec, int revision, bool preview);
    // Only the shape that an extrusion adds or takes away, over the part as it is: soon enough to follow an arrow.
    std::string pulled(int step, const std::string& spec, int revision);
    bool works(int step, const std::string& spec, int revision) const;
    std::vector<double> shellLimits(int step) const; // see Operations.h
    // The bodies of another file, for the next step of the kind "insert" that has a line "offer=1".
    // `beside` is how far to the right they have to go to stand beside what is there.
    std::string offer(const std::string& data, const std::string& name, double& beside);
    // The same for a picture and the kind "canvas"
    std::string offerPicture(int width, int height, std::vector<std::uint8_t> rgba);
    // The same for an SVG file and the kind "svg"; `size` gets its width and height in mm.
    std::string offerSvg(const std::string& file, const std::string& name, Dot& size, bool* texts = nullptr); // `texts`: some were left out
    void withdraw() { m_offer = {}; }
    std::string loosen(int step); // an SVG becomes a sketch like any other
    void endPreview();
    // While a step is edited, the view shows the part as it was before that step.
    std::string edit(int step);
    void endEdit();
    std::string describe(int step) const; // in the form of apply(), with ids of what edit() shows

    // Sketches are drawn in an editor outside of the document, which gets them as text.
    std::string beginSketch(const std::string& spec, int revision, std::string& text); // new, on a plane
    std::string editSketch(int step, std::string& text);
    std::string project(const std::vector<std::uint32_t>& ids, int revision, std::string& text);
    std::string finishSketch(const std::string& text);
    void draft(const std::string& text) { m_draftText = text; } // so that a backup has the open sketch too
    void cancelSketch();
    bool sketching() const { return m_draft != nullptr; }
    gp_Ax3 sketchPlane() const { return m_draftPlane; }

    std::string goTo(int step); // moves the marker of the timeline
    std::string undo() { return travel(-1); }
    std::string redo() { return travel(1); }
    bool canUndo() const { return m_now > 0; }
    bool canRedo() const { return m_now + 1 < m_history.size(); }
    std::string remove(int step);
    std::string suppress(int step, bool on);
    std::string show(int step, bool visible); // a sketch
    bool visible(int step) const;

    // The tree at the side. Bodies are b1, b2 ..., sketches s and the id of their step, folders and components g1, g2 ...
    struct Entry { std::string kind, id, name; int depth = 0; bool visible = true; int step = -1; std::string paint; };
    std::vector<Entry> browser() const;
    // "hide b1 1", "name s4 Outline", "new folder", "new component b1 b2" (with these in it), "in b1 g1" ("in b1 -": out of it), "delete g1"
    std::string arrange(const std::string& command);
    // The Render mode. "paint b1,b2 steel" ("paint - plastic c0392b": every body that is shown), "backdrop 2",
    // "light 40" (degrees), "bright 1.2", "floor 0"
    std::string render(const std::string& command);
    StudioLook studio() const;
    std::vector<std::string> bodiesOf(const std::vector<std::uint32_t>& ids) const; // to which these faces and edges of the view belong
    std::string title(int step) const; // its label, or the name it was given
    // Where the arrows of the last preview start and point to
    const std::vector<gp_Ax1>& pulls() const { return m_last.step.pulls; }

    const Parameters& parameters() const { return model().parameters; }
    std::string setParameter(int index, const std::string& name, const std::string& text); // behind the last one: new
    std::string removeParameter(int index);

    // The 2D drawing. A command is one line, for example "paper A3", "view 2" (on or off),
    // "tap 120 80 3 1" (x, y, reach in mm, 1 = with the dimension tool) or "move 0 1 5 0".
    std::string draw(const std::string& command);
    bool hasDrawing() const { return !meshOnly() && m_history[m_now].drawing; }
    const Drawing* drawing() const { return hasDrawing() ? m_history[m_now].drawing.get() : nullptr; }
    const Chosen& chosen() const { return m_chosen; } // on the paper
    Plot plot(bool withChosen = true);
    std::vector<Dot> edgeNear(Dot at, double reach); // what a tap of the dimension tool would take

    void setActive(bool active); // parts in the background keep no triangles
    bool meshOnly() const { return m_history.empty(); }
    bool noBody() const { return !meshOnly() && body().empty(); }
    bool native() const { return m_native; }
    const std::string& note() const { return m_note; } // about a file of another program: its size, or why it is only shown
    int step() const { return meshOnly() ? 0 : m_history[m_now].at; }
    const std::vector<StepPtr>& steps() const { return model().steps; }
    std::vector<std::string> labels() const;
    // Ids of areas of a sketch in the view; `text` has one line for each: key, x and y of a point in it.
    std::vector<std::uint32_t> areaIds(int step, const std::string& text); // shows the sketch when it was hidden, until darken()
    bool darken();
    std::uint32_t centreOf(const std::vector<std::uint32_t>& areas) const; // the only centreline in the sketch of these areas, or 0
    std::vector<std::uint32_t> idsOf(const std::string& entry) const; // what of a body or sketch of the browser can be selected in the view
    // Sizes and distances of items in the view
    // The outward direction of a flat face of the view and how far along it the face lies; false for other faces
    bool facePlane(std::uint32_t id, int revision, gp_Dir& up, double& at) const;
    bool stepPlane(int step, gp_Dir& up, double& at) const; // the same for a step that makes a construction plane
    Measured measured(const std::vector<std::uint32_t>& ids, int revision) const;
    // Assemblies. A row for every joint that moves: step, label, the step of the joint that it follows or -1, and for each
    // motion its key, name, value, smallest and largest one, all with tabs between them
    std::vector<std::string> joints() const;
    // Moves a joint to "turn=30\nslide=5". A contact set can stop it before: `reached` is "Contact" or nothing, then key and value.
    std::string drive(int step, const std::string& values, int revision, bool preview, std::string& reached);
    // When the first joint moves by `a`, the second one does by `b`. Without an `a` the link ends.
    std::string link(int first, int second, const std::string& a, const std::string& b);
    std::vector<std::string> interference(); // of what is shown: name, name, mm³; and shows where, until endPreview()
    std::vector<std::string> partsList() const; // number, name, how many, mm³ of one, material
    std::string partsCsv() const;
    void explode(double factor); // only in the view, 0 = together
    int areas() const { return int(m_areas.size()); } // of sketches, in the view
    std::string save(); // empty on failure
    bool timelineSaved() const { return m_timelineSaved; } // false when the last save had to leave it out
    std::string exportStl() { return exportMesh(MeshFormat::Stl, Quality::Medium); }
    std::string exportMesh(MeshFormat format, Quality quality); // empty on failure
    PrintCheck printCheck(Quality quality);
    std::string backup();
    const std::shared_ptr<Scene>& scene() const { return m_scene; }

private:
    struct State { Model model; int at = 0; std::shared_ptr<const Drawing> drawing; };
    struct Result { std::string key; Step step; std::shared_ptr<const Mesh> mesh; };
    explicit Document(Model model, int at = 0);
    explicit Document(std::shared_ptr<const Mesh> mesh);
    static std::unique_ptr<Document> with(const TopoDS_Shape& shape, const char* kind, const std::string& name);

    const Model& model() const { return m_history[m_now].model; }
    const Body& body() const { return model().steps[size_t(step())]->body; }
    size_t base() const { return m_editing >= 0 ? size_t(m_editing) : size_t(step()) + 1; } // steps that the view shows
    const Body& shown() const { return seen(model().steps[base() - 1]->body); }
    const Body& seen(const Body& body) const; // without the hidden bodies
    std::string look(const std::string& key) const; // what the browser remembers
    std::vector<std::string> shownBodies() const;   // in the order of the mesh
    void paintBodies();
    std::vector<MeshBody> painted(const Mesh& mesh, const std::vector<std::string>& keys) const;
    std::string home(const std::string& id) const; // the folder that it is in
    bool folded(std::string id) const; // a folder around it is hidden
    std::vector<std::string> hiddenBodies() const;
    static void setLook(State& s, const std::map<std::string, std::string>& values); // empty ones are removed
    std::string feature(int step, const std::string& spec, int revision, std::shared_ptr<Feature>& out) const;
    bool item(std::uint32_t id, Item& out) const;
    std::uint32_t idOf(const Item& item) const;
    TopoDS_Shape shapeOf(std::uint32_t id) const; // null when there is none
    State changed(int step, StepPtr next) const; // the part with this step added or replaced
    void nameParts(State& s, const Step& inserted) const; // a new step: its bodies get the names and paints of the other file
    void withComponent(Feature& f) const; // the bodies that an aligned part takes with it
    std::vector<Item> wholeComponent(const TopoDS_Shape& picked) const; // a face of each body
    TopoDS_Shape pickedOf(const Item& item) const;
    std::string assembled(int step, Feature& f) const; // what a joint, group ... has to know besides what was picked
    std::string moveJoint(int step, const std::map<std::string, double>& values, State& s) const;
    void commit(State state);
    void record(State state);
    std::string travel(int by);
    const Projector& projector();
    std::shared_ptr<const Mesh> mesh(const Body& body);
    static void addConstruction(const Step& s, std::uint32_t id, const Mesh& around, Mesh& to); // as large as what is around it
    std::shared_ptr<const Mesh> printed(Quality quality);
    void refresh(bool changed = true);

    std::vector<State> m_history; // m_history[m_now] is the present, the others are for undo and redo
    size_t m_now = 0;
    int m_editing = -1;
    bool m_native = false, m_timelineSaved = true;
    std::string m_note;
    struct Seen { TopoDS_Shape of; std::vector<std::string> hidden; Body body; };
    mutable std::list<Seen> m_seen; // the last few
    std::vector<Item> m_areas, m_curves, m_planes; // of the sketches and the construction in the view, by id
    std::vector<gp_Pnt> m_points;
    // How a sketch looks, by the id of its step. It is worked out once, not after every change of something else.
    struct Drawn {
        std::shared_ptr<const Sketch> sketch;
        std::shared_ptr<const std::vector<Region>> regions;
        gp_Ax3 plane;
        struct Curve { std::vector<Segment> lines; gp_Pnt a, b; };
        std::vector<Curve> curves;                      // in the order of the sketch
        std::vector<std::shared_ptr<const Mesh>> areas; // and of its regions
    };
    std::map<int, std::shared_ptr<const Drawn>> m_drawn;
    static std::shared_ptr<const Drawn> draw(const Step& s);
    Result m_last; // of the last command, so that OK after a preview costs nothing
    struct Offer { std::shared_ptr<const Body> body; std::string name; std::vector<std::pair<std::string, std::string>> looks; std::shared_ptr<const Sketch> svg; Dot size; std::shared_ptr<const Picture> picture; }; // names and paints
    Offer m_offer;
    struct Driven { std::string key; std::map<std::string, double> at; std::vector<std::pair<std::string, std::string>> pairs; }; // the joint that is being moved, and what must not meet
    Driven m_driven;
    struct Flat { std::shared_ptr<const Mesh> mesh; gp_Dir up; };
    void addCurves(const Step& s, Mesh& to) const; // of an SVG that is being placed
    std::vector<Flat> m_flats; // the profiles of pulled(),
    std::string m_flatsKey;    // and what they were made from
    std::shared_ptr<Feature> m_draft; // the sketch that is open in the editor
    int m_draftStep = -1;
    int m_lit = 0; // the id of a sketch that is shown although a step has used it, until the next step is made or given up
    gp_Ax3 m_draftPlane;
    std::string m_draftText;
    std::map<std::string, std::string> m_looks; // of an opened mesh, which has no timeline that could keep them
    std::unique_ptr<Projector> m_projector;
    Chosen m_chosen;
    std::shared_ptr<Scene> m_scene = std::make_shared<Scene>();
};

} // namespace tabcad
