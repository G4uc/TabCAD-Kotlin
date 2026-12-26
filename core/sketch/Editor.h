#pragma once
#include "InkShapes.h"
#include "Regions.h"
#include "Svg.h"
#include <cstdint>
#include <functional>
#include <memory>

namespace tabcad {

enum class SketchTool { Select, Line, Rectangle, Circle, Arc, Polygon, Slot, Point, Trim, Corner, Mirror, Dimension, Constrain, Freehand, Centreline, Text, Ellipse, Spline, Offset, Svg };

// How something in the sketch is drawn; the app has a colour for each.
enum class Ink { Free, Fixed, Reference, Construction, Selected, Hover, Draft, Dimension, Driven, Area, Snap, Remove, Axis, Glyph, PickedArea, HoverArea, Centre };
struct Mark {
    // An open line, a filled outline, a dot, a text around a point, a line as wide as `width`. What comes between a Layer
    // and the next Band is what the eraser can take away; that Band wipes it out where it runs.
    enum Kind { Line, Area, Spot, Text, Band, Layer } kind = Line;
    Ink ink = Ink::Free;
    std::vector<Dot> points;
    std::string text;
    double width = 0;
};

// Drawing in a sketch: tools, snapping and selection. It works in millimetres on the plane;
// `mm` is the size of one dp on the screen, which decides how close a tap has to be.
class SketchEditor {
public:
    explicit SketchEditor(Sketch s, Parameters parameters = {});

    const Sketch& sketch() const { return m_sketch; }
    SketchTool tool() const { return m_tool; }
    void setTool(SketchTool tool, Rule rule = Rule::Coincident);
    void setSides(int n) { m_sides = n < 3 ? 3 : n > 64 ? 64 : n; }
    void setRadius(double r) { if (r > 0) m_radius = r; }
    void setWidth(double w) { if (w >= 0) m_width = w; } // of the freehand pen; 0 draws a line only
    void setEraser(double w) { m_eraser = w > 0 ? w : 0; } // the freehand pen rubs out as wide as this; 0: it draws
    void setJoin(bool joins) { m_join = joins; } // thick lines that touch become one shape
    void setGrid(bool snaps) { m_grid = snaps; }
    // How the tool draws. Circle: 0 from the centre, 1 through two points, 2 through three. Rectangle: 0 from corner to
    // corner, 1 from the middle, 2 along any direction. Arc: 0 through three points, 1 from the centre. Polygon: 0 up to
    // a corner, 1 up to the middle of a side. Offset: 0 all curves that go on from each other, 1 only the one that is tapped.
    void setWay(int way);
    // Offset: 0 a copy on one side, 1 on both sides with a distance for each, 2 on both sides with the same one
    void setCopies(int type) { m_copyType = type; }
    // Typed sizes of the next shapes; an empty text leaves it to the pointer. Circle and polygon: diameter. Rectangle:
    // width, height. Line: length, angle. Slot: length, width. Arc: radius, angle.
    // Ellipse: its two half axes. Offset: distance, and the one of the other side. Svg: width. Returns what is wrong with them.
    std::string setSizes(const std::string& first, const std::string& second);
    void sizesDone(); // draws the shape that has been begun, when the sizes say all about it, and ends a spline
    std::string setSvg(const std::string& file); // what the tool Svg places; says what is wrong with it
    Dot svgSize() const { return m_svg ? m_svg->size : Dot{}; }
    // The text that is selected gets these letters and sizes, or the next one that is drawn.
    std::string setText(SketchText t);
    const SketchText* pickedText() const; // when only a text is selected
    void setStraight(bool on) { m_straight = on; } // the next point lies in steps of 45 degrees from the one before
    bool straightens() const; // does the tool have a direction?
    void setAreasOnly(bool on) { m_areasOnly = on; } // Select finds no points, lines and signs then
    void setTime(std::int64_t ms) { m_ms = ms; } // of the next tap: two quick ones on a size ask for it
    void setReach(double dp) { m_reach = dp; } // of a tap: larger for a finger than for a pen

    // One pointer that draws. `add` keeps what is selected.
    void press(Dot p, double mm, bool add);
    void move(Dot p, double mm);
    void release(Dot p, double mm);
    void cancelStroke(); // another finger came down
    void hover(Dot p, double mm);
    void leave() { m_hovering = false; m_hoverId = 0; m_hoverArea.clear(); }
    void escape(); // ends the line that is being drawn, then the tool

    std::string constrain(Rule rule); // the selected items, or the ones tapped next
    // Mirror: taps choose what is copied, or the line
    void pickAxis(bool on) { if (m_tool == SketchTool::Mirror) m_onAxis = on; }
    bool picksAxis() const { return m_onAxis; }
    int axis() const { return m_axis; }
    void mirror(); // what was chosen, and ends the tool
    void erase();
    void toggleConstruction();
    bool construction() const; // of the selected curves, or without any of what is drawn next
    int centred() const; // the selected lines: 0 there are none, 1 not all are centrelines, 2 all are
    void undo();
    void redo();
    bool canUndo() const { return !m_undo.empty() || (m_tool == SketchTool::Spline && !m_placed.empty()); }
    bool canRedo() const { return !m_redo.empty(); }
    void replace(Sketch s); // edges of the body were added
    std::string setDimension(int rule, const std::string& text);

    const std::vector<int>& selection() const { return m_selected; }
    std::vector<Region> pickedAreas() const;
    std::vector<Rule> possible() const; // constraints for the selected items
    int freedoms() const { return m_freedoms; }
    int areas() const { return int(m_regions.size()); }
    int version() const { return m_version; } // different after every change of the drawing
    Rule rule() const { return m_rule; }
    int placed() const { return int(m_placed.size()); } // points of the shape that is being drawn
    bool hasNews() const { return m_editDimension || !m_message.empty(); }
    std::string takeMessage() { std::string m; m.swap(m_message); return m; }
    int takeDimension() { const int d = m_editDimension; m_editDimension = 0; return d; } // whose size should be asked for; below 0: a distance of the last offset that no rule holds
    std::string sizeOf(int id) const; // what is written there now
    std::string hint() const;
    double gridStep(double mm) const;

    std::vector<Mark> marks(double mm) const;

private:
    const Sketch& full() const { return m_sketch.texts.empty() ? m_sketch : m_full; }
    const SketchText* textAt(Dot p) const;
    struct Snap { Dot at; int point = 0, curve = 0, middle = 0; bool level = false, upright = false; };
    Snap snap(Dot p, double mm, const Dot* from = nullptr) const;
    Snap aim(Dot p, double mm) const; // the next point of the shape
    int hit(Dot p, double mm) const;      // a dimension, constraint, point or curve
    bool follows() const { return m_tool == SketchTool::Line || m_tool == SketchTool::Centreline || m_tool == SketchTool::Slot || m_tool == SketchTool::Arc || m_tool == SketchTool::Ellipse || (m_tool == SketchTool::Rectangle && m_way == 2); } // the next point likes to be level with the last one
    std::string areaAt(Dot p) const;      // the key of the area there
    int pointFor(const Snap& s);          // an existing point, or a new one tied to what it snapped to
    void attach(int point, const Snap& s);
    size_t needed() const; // points to tap
    size_t corners() const; // points that make the shape; typed sizes stand for the missing ones
    std::vector<Dot> fitted(std::vector<Dot> p) const; // to the typed sizes
    // Draws the shape through these points. `spot` gives the point of the sketch for one of them. `sizes` gets the dimensions.
    struct Typed { Rule kind; std::vector<int> items; int size; };
    std::string build(Sketch& s, const std::vector<Dot>& p, const std::function<int(size_t)>& spot, std::vector<int>& made, std::vector<Typed>& sizes) const;
    std::vector<Dot> pointsNow(double mm) const; // of the shape that is being drawn, with the pointer
    void place(const Snap& s);
    void create();
    bool closes(Dot p, double mm) const; // is this the first point of the spline again?
    void endSpline();
    double beside(Dot p, double mm) const; // the distance of the copy that a tap here makes, for the tool Offset
    void offsetTap(Dot p, double mm);
    struct Copies { Sketch before; std::vector<int> ids; double d[2] = {0, 0}; std::string text[2]; Dot label; int type = 0, rules[2] = {0, 0}, version = -1; };
    std::string copy(Copies& c); // into m_sketch
    std::string copyAgain(int side, const std::string& text);
    void addSize(std::vector<int> items, Rule kind, Dot label);
    bool addPair(double mm); // the size between the two selected items
    Dot placeFor(Rule kind, const std::vector<int>& items, double mm) const; // of the number
    double svgScale() const;
    void createStroke(double mm);
    void selectStrokes(); // the areas that the freehand pen has made
    void findJoints();
    void tap(Dot p, double mm, bool add);
    void dimensionTap(Dot p, double mm);
    bool ruleFor(Dot label, Rule& kind) const; // of the picked items
    Rule wayOf(Dot p, Dot q, Dot label) const; // which distance between two points a number there means
    void turnSize();                           // the size that was dragged measures another way now
    void sizeTap(int rule);
    void constrainTap(int id);
    void remember();
    void changed();
    std::vector<Dot> outline(const SketchCurve& c, double from, double to, double tolerance) const;
    bool crowded(int point, double mm) const; // it would only cover the spline, which has many points close together
    void draft(std::vector<Mark>& out, double mm) const;
    Mark band(Ink ink, double width, double mm) const; // the freehand line that is being drawn
    static void wordMarks(const Sketch& full, const SketchText& t, Ink ink, std::vector<Mark>& out);
    void dimension(std::vector<Mark>& out, Rule kind, const std::vector<int>& items, Dot label, const std::string& text, Ink ink, double mm) const;
    Dot glyphAt(size_t rule, double mm) const;
    std::string sizeText(const SketchRule& r) const;

    Sketch m_sketch;
    Parameters m_parameters;
    SketchTool m_tool = SketchTool::Select;
    Rule m_rule = Rule::Coincident;
    int m_sides = 6;
    double m_radius = 5, m_reach = 8, m_width = 0, m_eraser = 0;
    int m_way = 0;
    std::string m_sizeText[2];
    double m_size[2] = {0, 0};   // 0: not typed; the angle of a line has 360 added
    SketchText m_text;           // for the next text
    std::shared_ptr<const SvgDrawing> m_svg; // the next picture
    std::vector<std::vector<Dot>> m_svgLines; // and how it looks
    int m_typing = 0, m_typed = 0; // the text that was changed last, and the version it made
    Sketch m_full;               // with the curves of the texts
    int m_axis = 0; // the line for Mirror
    bool m_onAxis = false, m_straight = false, m_areasOnly = false, m_join = true, m_grid = true, m_construction = false;

    struct Stroke { std::vector<int> curves; std::vector<Dot> line; }; // without a width; `line` when it is closed
    std::vector<Dot> m_ink;       // the freehand stroke that is being drawn
    std::vector<Stroke> m_strokes; // the ones before it, since the tool was chosen
    std::vector<int> m_inked;      // and the shapes of the thick pen

    std::vector<Snap> m_placed;  // points of the shape that is being drawn
    bool m_pressed = false, m_moved = false, m_first = false, m_add = false;
    Dot m_grab;                  // where the label was that is dragged
    Dot m_pressAt, m_at;         // where the stroke began and where the pointer is
    double m_mm = 0.1;
    bool m_hovering = false;
    int m_hoverId = 0, m_dragId = 0;
    bool m_dragText = false;
    Sketch m_before;             // the drawing when the drag began
    std::vector<int> m_selected; // or the items picked for a dimension or constraint
    std::vector<std::string> m_areas; // the selected ones, by key
    std::string m_hoverArea;
    std::vector<Sketch> m_undo, m_redo;

    std::vector<int> m_free;     // not decided yet, sorted
    std::vector<std::pair<int, double>> m_dense; // points that only bend a spline of many, sorted, and how far they are apart
    std::vector<int> m_joints;   // points in the middle of a freehand line, which are not shown; sorted
    std::vector<Region> m_regions;
    Copies m_copies; // the last offset
    int m_copyType = 0, m_askNext = 0;
    Dot m_picks[2]; // where the selected items were tapped, for Dimension
    std::int64_t m_ms = 0, m_tapMs = 0;
    int m_tapRule = 0; // the size that was tapped last
    int m_freedoms = 0, m_editDimension = 0, m_version = 0;
    std::string m_message;
};

} // namespace tabcad
