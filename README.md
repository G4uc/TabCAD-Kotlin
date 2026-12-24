# TabCAD (Kotlin)

Lightweight open-source CAD for Android tablets, with a familiar ribbon,
browser and timeline workflow and first-class pen input.

**Status:** experiment. A native Android version of TabCAD: Kotlin and Jetpack
Compose on top of a small C++ core.

- Geometry: [OpenCASCADE](https://github.com/Open-Cascade-SAS/OCCT) 7.9 (LGPL-2.1 with exception)
- UI: Kotlin, Jetpack Compose
- 3D view: OpenGL ES 3.0
- Android 14 or newer, arm64; other versions come later
- No permissions, no account, no telemetry, no Google Play Services

## Features so far

- Fusion-style layout with light and dark themes
- High contrast mode, infinite grid, view cube with sides, edges and corners
- Several parts open at once in tabs, automatic backup, autosave, recent files
- Opens `.tabcad`, `.brep` and `.stl` (view only), saves `.tabcad`, exports STL
- The whole timeline is saved in the `.tabcad` file
- Selection by pen, finger or mouse; hold one finger on the screen to select several
- Box and robust fillet with a live preview
- Pen hover, pen button with a customisable menu, and palm rejection through
  standard Android events; everything also works without a pen

Sketching, extrude and the other modelling tools come next.

## Source

- `core/`: geometry, files and history in C++17, no Android code
- `render/`: 3D view, picking and pointer input in C++17
- `app/`: the Android app in Kotlin

The core and the 3D view also build on a Linux PC with `cmake`, OpenCASCADE and
Mesa. The APK is built as described in `.github/workflows/android.yml`:
`scripts/build-occt-android.sh` once per ABI, then `gradle :app:assembleRelease`
with `TABCAD_OCCT_ROOT` set.

## License

GPL-3.0. TabCAD is an independent project, not affiliated with Autodesk.
