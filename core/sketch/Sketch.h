#pragma once
#include "core/params/Expression.h"
#include "core/sketch/Solver.h"
#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace tabcad {

struct Dot { double x = 0, y = 0; }; // on the sketch plane, mm
inline Dot operator+(Dot a, Dot b) { return {a.x + b.x, a.y + b.y}; }
inline Dot operator-(Dot a, Dot b) { return {a.x - b.x, a.y - b.y}; }
inline Dot operator*(Dot a, double s) { return {a.x * s, a.y * s}; }
double dot(Dot a, Dot b);
double cross(Dot a, Dot b);
double size(Dot a);

enum class CurveKind { Line, Circle, Arc, Ellipse, Spline }; // stored in files as well
// The numbers are stored in files, so new ones only go to the end.
enum class Rule {
    Coincident, PointOn, Horizontal, Vertical, Parallel, Perpendicular, Equal, Tangent, Midpoint, Symmetric, Collinear, Concentric, Fix,
    Distance, DistanceX, DistanceY, Radius, Diameter, Angle, Offset, Count
};
inline bool isDimension(Rule r) { return r >= Rule::Distance; }

struct SketchPoint { int id = 0; Dot at; bool fixed = false; bool own = false; }; // `own`: stays without a curve
struct SketchCurve {
    int id = 0;
    CurveKind kind = CurveKind::Line;
    int a = 0, b = 0;  // ends of a line, or of an arc that runs counter-clockwise from a to b; 0 when it goes all round
    int c = 0;         // centre
    double r = 0;
    bool construction = false;
    bool fixed = false; // follows an edge of the body and cannot be changed here
    bool centre = false; // a construction line that is an axis
    int ink = 0;        // the same number: one shape of the thick pen, see InkShapes.h
    int text = 0;       // it is part of this text, see Sketch::full()
    bool back = false;  // the letter is on its right side, not on the left one
    bool hand = false;  // a thin line of the freehand pen; see Sketch::erasable()
    std::vector<int> through = {}; // an ellipse: the ends of its two half axes; a spline: all its points, the first one again at the end when it is closed
};
inline bool isBent(const SketchCurve& c) { return c.kind > CurveKind::Arc; } // see Bent.h; the others are lines and parts of circles
inline bool isClosed(const SketchCurve& c) { return c.kind == CurveKind::Circle || (isBent(c) && !c.a); }
// Outlines that are not drawn curve by curve: strokes of the pen and letters.
struct FreePiece {
    CurveKind kind = CurveKind::Line;
    Dot a, b, c;       // ends and centre
    double r = 0;
    bool left = false; // an arc that runs counter-clockwise from a to b
};
struct FreePath { std::vector<FreePiece> pieces; bool closed = false; };
struct SketchText {
    int id = 0;
    int at = 0;                              // the point it hangs on
    std::string text, font = "sans";         // the app knows the fonts
    int style = 0;                           // 1 bold, 2 italic
    bool centred = true;                     // the point is its middle, not the start of its line
    std::string height = "10", angle = "0";  // expressions; the height of a capital letter
    double h = 10, turn = 0;                 // and their results, mm and degrees
    std::vector<FreePath> outline;           // for the height 1, with the letters on the left side
    // The rectangle around it, of construction lines that can be dimensioned: bottom left, bottom right, top right, top
    // left, and the lines from each to the next. 0 when it has none, as in files of older versions.
    std::array<int, 4> corner{}, side{};
    bool freeSize = false, freeTurn = false; // rules about the rectangle decide, not `height` and `angle`, which only tell the result
    bool framed() const { return corner[0] != 0; }
};
struct SketchRule {
    int id = 0;
    Rule kind = Rule::Coincident;
    std::vector<int> items;   // points and curves
    std::string text;         // dimensions: the expression
    double value = 0;         // and its result
    bool driven = false;      // only shows the size, because other rules already decide it
    Dot label;                // where the number stands
};

// Points and curves on a plane together with the rules between them.
// Point 1 is the origin and never moves.
class Sketch {
public:
    static constexpr int kOrigin = 1;
    Sketch();

    std::vector<SketchPoint> points;
    std::vector<SketchCurve> curves;
    std::vector<SketchRule> rules;
    std::vector<SketchText> texts;
    bool handUnknown = false; // from a file of an older version, which does not tell what was drawn by hand

    const SketchPoint* point(int id) const;
    const SketchCurve* curve(int id) const;
    const SketchRule* rule(int id) const;
    const SketchText* words(int id) const; // a text
    Dot at(int pointId) const { const auto* p = point(pointId); return p ? p->at : Dot(); }

    // ---- drawing; every call returns the id of what it made. `from` and `to` are points.
    int addPoint(Dot at, bool own = false);
    int addLine(int from, int to, bool construction = false);
    int addCircle(int centre, double r, bool construction = false);
    int addArc(int centre, int from, int to, bool construction = false); // counter-clockwise
    int addArc3(int from, int to, Dot through);                          // 0 when the points are on a line
    std::vector<int> addRectangle(int corner, Dot opposite);
    std::vector<int> addPolygon(int centre, Dot corner, int sides);
    std::vector<int> addSlot(int from, int to, double r);
    int addEllipse(int centre, int major, int minor, int from = 0, int to = 0, bool construction = false); // points; the two axes stand upright on each other
    int addSpline(const std::vector<int>& through, bool construction = false); // closed when the last point is the first one
    // A copy beside these curves, which are connected: `distance` to the left of the first one, or to the right when it
    // is less than 0. Where lines, arcs and circles go on into each other by a rule, or meet at corners, one dimension
    // with this text holds the copy at its distance; it goes into `rule`. Other copies are curves of their own.
    std::string offset(const std::vector<int>& ids, double distance, const std::string& text, Dot label, const Parameters* parameters, std::vector<int>& made, int& rule);
    std::vector<int> chain(int curveId) const; // the curves that go on from this one, as long as there is one way only, in their order
    // A new text when its id is 0, otherwise the changed one. Returns what is wrong with it.
    std::string setText(SketchText t, const Parameters* parameters = nullptr, int* made = nullptr);
    void frame(int textId); // puts the rectangle around a text that has none
    const SketchText* framedBy(int id) const; // the text to whose rectangle this point or line belongs
    // What the eraser takes: only what the freehand pen has drawn, or everything when nobody knows that.
    bool erasable(const SketchCurve& c) const { return c.ink || c.hand || (handUnknown && !c.fixed && !c.text && !isBent(c) && !framedBy(c.id)); }
    // The same sketch with the outlines of its texts as fixed curves, whose ids start at kTextIds.
    static constexpr int kTextIds = 0x40000000;
    Sketch full() const;
    Dot inText(const SketchText& t, Dot p) const; // from the plane to the outline of a text

    // Adds a rule and moves the drawing so that it holds. Returns an empty text, or why not;
    // the sketch is unchanged then. Dimensions that add nothing new become driven.
    // A rule about the rectangle of a text takes the place of the height or angle that was entered for the text.
    std::string addRule(Rule kind, std::vector<int> items, const std::string& text = {}, Dot label = {}, const Parameters* parameters = nullptr);
    std::string setDimension(int ruleId, const std::string& text, const Parameters* parameters = nullptr);
    void erase(const std::vector<int>& ids); // with everything that cannot be without them
    void setConstruction(const std::vector<int>& ids);
    void setCentre(const std::vector<int>& ids); // makes centrelines of these lines, or usual lines again
    bool trim(int curveId, Dot near);                               // removes the piece between the nearest crossings
    void cut(int curveId, const std::vector<std::pair<double, double>>& keep); // leaves only these parts, as along() counts
    std::string roundCorner(int pointId, double r);                 // between two lines
    std::string mirror(const std::vector<int>& curveIds, int axis); // line `axis`
    // Moves a point, line, circle or arc as far as the rules allow.
    void drag(int id, Dot from, Dot to);

    std::string update(const Parameters& parameters); // new values of the dimensions, then solve
    bool solve() { return solve({}, 1); }
    double measure(Rule kind, const std::vector<int>& items) const;
    int freedoms() const; // 0 = nothing can move
    std::vector<int> movable(int* freedoms = nullptr) const; // curves and points that are not decided yet

    std::string text() const;
    static bool read(const std::string& text, Sketch& out);

private:
    int m_next = 2;
    std::string tryRule(Rule kind, std::vector<int> items, const std::string& text, Dot label, const Parameters* parameters, bool& driven);
    void fit(const SketchText& t);  // moves the rectangle to where the height, the angle and the point of the text put it
    void readFrames();              // and back: height and angle from the rectangle
    void settle();                  // what no rule decides any more is the height and angle of the text again
    int pointIndex(int id) const;
    int curveIndex(int id) const;
    bool uses(const SketchCurve& c, int pointId) const { return c.a == pointId || c.b == pointId || c.c == pointId || std::find(c.through.begin(), c.through.end(), pointId) != c.through.end(); }
    bool valid(Rule kind, const std::vector<int>& items) const;
    // The end that two curves have in common, as a point of each; false when there is none.
    bool commonEnd(const SketchCurve& a, const SketchCurve& b, int& ofA, int& ofB) const;
    bool solve(const std::vector<int>& held, double heldEase);
    std::vector<double> variables() const;
    void take(const std::vector<double>& x);
    std::vector<double> eases() const;
    std::vector<int> originals(const std::vector<int>& rules) const; // of the copies that these rules hold, with their points
    std::vector<double> branches() const;
    void equations(const std::vector<double>& x, const std::vector<double>& branch, std::vector<Equation>& out) const;
    int cutPoint(Dot at, int cutter);
    std::vector<int> partOf(const SketchCurve& spline, double from, double to, int first, int last); // points of a spline for a part of one
    void forgetLengths(const SketchCurve& c); // rules about a length that is gone
};

struct Box { // around a curve, a little too large
    Dot low, high;
    bool meets(const Box& o) const { return low.x <= o.high.x && o.low.x <= high.x && low.y <= o.high.y && o.low.y <= high.y; }
    bool holds(Dot p) const { return low.x <= p.x && p.x <= high.x && low.y <= p.y && p.y <= high.y; }
};
Box boxOf(const Sketch& s, const SketchCurve& c);
struct Crossing { Dot at; double t; int with; }; // t: 0..1 along a line, degrees from the start along a circle or arc, see Bent.h for others
std::vector<Crossing> crossings(const Sketch& s, int curveId, const std::vector<Box>* boxes = nullptr); // `boxes` around all curves save time
Dot along(const Sketch& s, const SketchCurve& c, double t); // the same t
double sweep(const Sketch& s, const SketchCurve& c);        // degrees of a circle or arc, or how far `t` goes on the others
double lengthOf(const Sketch& s, const SketchCurve& c, double from, double to);
double distanceTo(const Sketch& s, const SketchCurve& c, Dot p, double* t = nullptr);
double besideChain(const Sketch& s, const std::vector<int>& ids, Dot p); // how far beside these curves, for Sketch::offset()

} // namespace tabcad
