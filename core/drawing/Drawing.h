#pragma once
#include "core/model/Model.h"
#include <algorithm>
#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

// A sheet of paper with views of the part. All places on the paper are in millimetres
// from its lower left corner.
namespace tabcad {

enum class Side { Front, Top, Left, Right, Bottom, Back, Iso, Count }; // stored in files

struct DrawingView {
    Side side = Side::Front;
    Dot moved; // from its automatic place
};
struct DrawingDimension {
    int id = 0;
    Side side = Side::Front;
    Item a, b;  // one or two edges; a = "w:" or "h:" is the whole width or height
    // Where the number stands: -1 to 1 across the view, and millimetres beyond its border.
    // It keeps a sensible place when the scale or the part changes.
    Dot within, beyond;
};
// What the title block can hold: everything of EN ISO 7200, and what is usual beside it
struct BlockField {
    const char *key, *label;
    bool needed = false; // the standard wants it on every drawing
    bool made = false;   // the drawing knows it by itself
    double width = 30;   // about, in millimetres
};
const std::vector<BlockField>& blockFields();
const BlockField* blockField(const std::string& key);

struct Drawing {
    std::string paper = "A4";
    bool landscape = true, firstAngle = true, hidden = true, tangent = true;
    double scale = 0; // 0 = the largest usual one that fits
    std::map<std::string, std::string> words; // of the title block, by field
    std::vector<std::string> block;           // the fields that it shows
    std::vector<DrawingView> views; // at most one of each side
    std::vector<DrawingDimension> dimensions;

    static Drawing standard(const std::string& title);
    static std::vector<std::string> standardBlock(); // what EN ISO 7200 wants, with material, scale and projection
    std::string word(const std::string& field) const { const auto it = words.find(field); return it == words.end() ? "" : it->second; }
    bool shows(const std::string& field) const { return std::find(block.begin(), block.end(), field) != block.end(); }
    bool readBlock(const std::string& key, const std::string& rest); // a line of text(); false when it is about something else
    std::string text() const;
    static bool read(const std::string& text, Drawing& out);
    Dot size() const; // of the paper
    const DrawingView* view(Side s) const;
    int nextId() const;
    void setOverall(bool on); // width, height and depth of the part
    bool overall() const;
};

// ---- what is on the paper ----------------------------------------------------------------

enum class Pen { Visible, Hidden, Tangent, Centre, Dimension, Frame, Border, Picked, Lost, Count };
struct PlotLine {
    Pen pen = Pen::Visible;
    std::vector<Dot> points;
    bool filled = false;
    double r = 0, from = 0, sweep = 0; // r > 0: this is an arc around c (radians, counter-clockwise)
    Dot c;
};
struct PlotText {
    Pen pen = Pen::Dimension;
    Dot at;
    double height = 3.5, angle = 0; // degrees
    int align = 0;                  // the point is at the left, in the middle, at the right of the text
    std::string text;
};
struct PlotBox { bool dimension = false; int id = 0; Dot min, max; bool line = false; }; // what can be taken hold of; `line`: a piece of a dimension line
struct Plot {
    Dot size;
    double scale = 1;
    std::vector<PlotLine> lines;
    std::vector<PlotText> texts;
    std::vector<PlotBox> boxes;
};

// An edge of the body as one side shows it, in millimetres of the part from the middle of its box
struct FlatEdge {
    enum Kind { Straight, Round, Other } kind = Other;
    Dot a, b;             // straight
    Dot c;                // round
    double r = 0;
    bool full = false;    // a whole circle
    bool across = false;  // straight, but it is a circle seen from its side
    std::vector<Dot> points;
};

// Views of one body. Finding out what is hidden takes time, so it is done once for each side.
class Projector {
public:
    struct Axis { Dot a, b; };
    struct Result {
        std::vector<PlotLine> lines;
        Dot half;                       // half of the width and height
        std::vector<FlatEdge> edges;    // edge i + 1 in TopExp::MapShapes order
        std::vector<FlatEdge> circles;  // for centre marks
        std::vector<Axis> axes;
        std::vector<FlatEdge> seenCircles; // the same without what is behind something
        std::vector<Axis> seenAxes;
    };
    explicit Projector(const Body& body);
    ~Projector();
    Projector(const Projector&) = delete;
    const Result& side(Side s) const;
    bool of(const Body& body) const { return m_body.shape.IsSame(body.shape); }
    int find(const Item& edge) const;  // index of the edge, or -1
    Item item(int edge) const;
    bool empty() const { return m_body.empty(); }

private:
    Body m_body;
    gp_Pnt m_centre;
    TopTools_IndexedMapOfShape m_edges;
    mutable bool m_meshed = false;
    mutable std::array<std::unique_ptr<Result>, size_t(Side::Count)> m_sides;
};

struct Chosen { // what the user has selected on the paper
    std::vector<std::pair<Side, int>> edges;
    int view = -1, dimension = -1;
    bool empty() const { return edges.empty() && view < 0 && dimension < 0; }
};

double scaleOf(const Drawing& d, const Projector& p);
Dot placeOf(const Drawing& d, const Projector& p, Side s); // the middle of a view
Plot plot(const Drawing& d, const Projector& p, const Chosen& chosen = {});
// The edge under a point of the paper; false when there is none within `reach` millimetres
bool edgeAt(const Drawing& d, const Projector& p, Dot at, double reach, Side& side, int& edge);
// A dimension of one or two edges with its number at a point of the paper, or why it is not possible
std::string measure(const Drawing& d, const Projector& p, Side side, const std::vector<int>& edges, Dot at, DrawingDimension& out);
void moveLabel(const Drawing& d, const Projector& p, DrawingDimension& dimension, Dot by);
void moveView(Drawing& d, Side side, Dot by); // it catches where it is in line with the front view again
std::vector<Dot> outline(const Drawing& d, const Projector& p, Side side, int edge); // of an edge, on the paper
std::string dxf(const Plot& plot);

} // namespace tabcad
