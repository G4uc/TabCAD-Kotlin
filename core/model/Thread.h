#pragma once
#include <TopoDS_Shape.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Wire.hxx>

namespace tabcad {

// ISO metric threads. The radii are those of the thread itself, whatever the shaft or hole had before.
struct ThreadSize {
    double nominal = 0, pitch = 0, deep = 0; // 0 = as deep as the standard says
    double depth() const { return deep > 0 ? deep : 0.541265877 * pitch; } // 5/8 of the height of the full triangle
    double major() const { return nominal / 2; }
    double minor() const { return nominal / 2 - depth(); }
};
double coarsePitch(double nominal);
double finePitch(double nominal);
// The size that belongs to a shaft or hole of this diameter: a hole can have the nominal or the drilled one.
ThreadSize threadFor(double diameter, bool hole, double pitch = 0, bool fine = false, double depth = 0); // 0 = the usual one

// The surface of a thread around the Z axis from 0 to `length`, facing away from the axis. `flat` is the width at the
// major radius, and the sides are 60 degrees apart. Its two ends are closed outlines in the planes there.
struct ThreadSides { TopoDS_Shell shell; TopoDS_Wire ends[2]; bool ok() const { return !shell.IsNull(); } };
ThreadSides threadSides(double major, double minor, double flat, double pitch, double length, bool left);

// A ring around the Z axis from 0 to `length`: threaded on one side, round with radius `smooth` on the other.
// `smooth` is below the thread of a shaft, or outside of the one of a hole. Null when it cannot be made.
TopoDS_Shape threadRing(double major, double minor, double flat, double smooth, double pitch, double length, bool left);

} // namespace tabcad
