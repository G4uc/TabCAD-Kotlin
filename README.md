# TabCAD (Kotlin)

Lightweight open-source CAD for Android tablets, with a familiar ribbon,
browser and timeline workflow and first-class pen input. A native Android app:
Kotlin and Jetpack Compose on top of a small C++ core.

- Geometry: [OpenCASCADE](https://github.com/Open-Cascade-SAS/OCCT) 7.9 (LGPL-2.1 with exception)
- UI: Kotlin, Jetpack Compose
- 3D view: OpenGL ES 3.0
- Android 14 or newer, arm64; other versions come later
- No permissions, no account, no telemetry, no Google Play Services

## Features

**Sketch**
- Line, rectangle, circle, arc, polygon, slot, point; trim, fillet, mirror, project edges of the body
- Freehand drawing with a thin or a thick pen: strokes become smooth lines and arcs, thick ones can be extruded at once;
  strokes that touch join into one shape, and an eraser rubs out any part
- Constraints and dimensions, also with expressions; closed areas are found automatically

**Model**
- Extrude with taper, revolve, sweep, loft, box, shell, fillet, chamfer; join, cut, intersect, new body
- Rectangular and circular pattern, mirror, combine and split body
- Real metric threads, standard or fine, on a shaft or in a hole of any size, with a clearance for printing; move and copy, arrows to pull in the view
- Measure faces, edges, corners and what is between them; section analysis looks inside without a change
- Several bodies; folders and components in the browser
- Live preview, and the largest value that works when a fillet, a wall or a taper is too large
- Parameters with expressions such as `width / 2 + 3 mm`
- Timeline: edit, suppress, delete or insert steps; everything after them follows

**Drawing and export**
- 2D drawing with aligned views, isometric view, hidden and centre lines, dimensions and title block; PDF and DXF
- 3MF, STL and OBJ for 3D printing, with a check that the model is closed

**Tablet**
- Pen hover, pen button with a customisable menu, palm rejection through standard Android events;
  everything also works without a pen
- Hold one finger on the screen to select several items, for right- and left-handed people
- A small keypad with signs, brackets and parameters instead of the keyboard
- View cube with sides, edges and corners, infinite grid, light, dark and high contrast themes
- Several parts open at once in tabs, automatic backup, autosave, recent files
- Files are saved in `Documents/TabCAD` with folders of your own, or anywhere else through Android
- Opens `.tabcad`, `.brep` and `.stl` (view only)

## Source

- `core/`: geometry, sketches, timeline, drawings and files in C++17, no Android code
- `render/`: 3D view, picking and pointer input in C++17
- `app/`: the Android app in Kotlin

The core and the 3D view also build on a Linux PC with `cmake`, OpenCASCADE and
Mesa. The APK is built as described in `.github/workflows/android.yml`:
`scripts/build-occt-android.sh` once per ABI, then `gradle :app:assembleRelease`
with `TABCAD_OCCT_ROOT` set.

## License

GPL-3.0. TabCAD is an independent project, not affiliated with Autodesk.
