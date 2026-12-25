package io.github.g4uc.tabcad.kt

import io.github.g4uc.tabcad.kt.ui.Actions

/** Where a command makes sense. */
enum class Place { Model, Sketch, Both }

/**
 * Everything the marking menus and the toolbars can hold. The names are stored in the settings, so they must not
 * change. [tool] and [rule] are the numbers of SketchTool and Rule in C++.
 */
enum class Command(val title: String, val glyph: String, val place: Place = Place.Model, val kind: Kind? = null, val tool: Int = -1, val rule: Int = -1, val brief: String = title) {
    None("Empty", "", Place.Both),
    Sketch("Create Sketch", "sketch", kind = Kind.Sketch),
    Extrude("Extrude", "extrude", kind = Kind.Extrude),
    Revolve("Revolve", "revolve", kind = Kind.Revolve),
    Sweep("Sweep", "sweep", kind = Kind.Sweep),
    Loft("Loft", "loft", kind = Kind.Loft),
    Box("Box", "block", kind = Kind.Box),
    Fillet("Fillet", "fillet", kind = Kind.Fillet),
    Chamfer("Chamfer", "chamfer", kind = Kind.Chamfer),
    Shell("Shell", "shell", kind = Kind.Shell),
    Move("Move", "move", kind = Kind.Move),
    Thread("Thread", "thread", kind = Kind.Thread),
    RectangularPattern("Rectangular Pattern", "pattern", kind = Kind.Rectangular, brief = "Pattern"),
    CircularPattern("Circular Pattern", "circular", kind = Kind.Circular, brief = "Circular"),
    MirrorBody("Mirror", "mirror", kind = Kind.Mirror),
    Combine("Combine", "combine", kind = Kind.Combine),
    SplitBody("Split Body", "split", kind = Kind.Split, brief = "Split"),
    OffsetPlane("Offset Plane", "offsetplane", kind = Kind.OffsetPlane, brief = "Plane"),
    AnglePlane("Plane at Angle", "angleplane", kind = Kind.AnglePlane, brief = "At Angle"),
    Midplane("Midplane", "midplane", kind = Kind.Midplane),
    TangentPlane("Tangent Plane", "tangentplane", kind = Kind.TangentPlane, brief = "Tangent"),
    AxisAlong("Axis Along Edge or Cylinder", "axis", kind = Kind.Axis, brief = "Axis"),
    CrossAxis("Axis of Two Planes", "crossaxis", kind = Kind.CrossAxis, brief = "Cross Axis"),
    NormalAxis("Upright Axis on a Face", "normalaxis", kind = Kind.NormalAxis, brief = "Upright"),
    InsertPart("Insert Part", "insert", kind = Kind.Insert, brief = "Insert"),
    Align("Align", "align", kind = Kind.Align),
    Measure("Measure", "measure"),
    Section("Section Analysis", "section", Place.Both, brief = "Section"),
    Parameters("Parameters", "fx"),
    Render("Render", "render"),
    Drawing("Drawing", "drawing"),
    Print("3D Print", "print"),

    Select("Select", "select", Place.Sketch, tool = 0),
    Line("Line", "line", Place.Sketch, tool = 1),
    Rectangle("Rectangle", "rectangle", Place.Sketch, tool = 2),
    Circle("Circle", "circle", Place.Sketch, tool = 3),
    Arc("Arc", "arc", Place.Sketch, tool = 4),
    Polygon("Polygon", "polygon", Place.Sketch, tool = 5),
    Slot("Slot", "slot", Place.Sketch, tool = 6),
    Point("Point", "point", Place.Sketch, tool = 7),
    Trim("Trim", "trim", Place.Sketch, tool = 8),
    Corner("Fillet", "fillet", Place.Sketch, tool = 9),
    Mirror("Mirror", "mirror", Place.Sketch, tool = 10),
    Dimension("Dimension", "dimension", Place.Sketch, tool = 11),
    Freehand("Freehand", "freehand", Place.Sketch, tool = 13),
    Centerline("Centerline", "centerline", Place.Sketch, tool = 14),
    Text("Text", "text", Place.Sketch, tool = 15),
    Project("Project", "project", Place.Sketch),
    Coincident("Coincident", "coincident", Place.Sketch, rule = 0),
    Horizontal("Horizontal", "horizontal", Place.Sketch, rule = 2),
    Vertical("Vertical", "vertical", Place.Sketch, rule = 3),
    Parallel("Parallel", "parallel", Place.Sketch, rule = 4),
    Perpendicular("Perpendicular", "perpendicular", Place.Sketch, rule = 5),
    Equal("Equal", "equal", Place.Sketch, rule = 6),
    Tangent("Tangent", "tangent", Place.Sketch, rule = 7),
    Midpoint("Midpoint", "midpoint", Place.Sketch, rule = 8),
    Symmetric("Symmetry", "symmetric", Place.Sketch, rule = 9),
    Collinear("Collinear", "collinear", Place.Sketch, rule = 10),
    Concentric("Concentric", "concentric", Place.Sketch, rule = 11),
    Fix("Fix", "fix", Place.Sketch, rule = 12),
    Construction("Construction", "construction", Place.Sketch),
    Delete("Delete", "delete", Place.Sketch),
    LookAt("Look At", "lookat", Place.Sketch),
    Finish("Finish Sketch", "check", Place.Sketch),

    Undo("Undo", "undo", Place.Both),
    Redo("Redo", "redo", Place.Both),
    Clear("Clear", "close"),
    Fit("Fit", "fit", Place.Both),
    Top("Top", "cube"),
    Front("Front", "cube"),
    Right("Right", "cube"),
    Grid("Grid", "grid", Place.Both),
    Body("Body", "eye", Place.Both),
    Save("Save", "save", Place.Both),
    NewFile("New File", "file"),
    Open("Open", "folder");

    fun fits(sketching: Boolean) = place == Place.Both || place == if (sketching) Place.Sketch else Place.Model

    fun enabled(work: Workspace): Boolean {
        val part = work.current ?: return this == NewFile || this == Open
        val sketch = work.scene.sketch
        if (sketch != null && (this == Extrude || this == Revolve || this == Sweep || this == Loft)) return !part.busy && sketch.pickedAreas > 0 // it finishes the sketch
        if (!fits(sketch != null) || work.sheet != null && this !in ON_PAPER || work.studio != null && this !in IN_STUDIO) return false
        return when (this) {
            None -> false
            Box -> part.canEdit && !part.hasBody
            Combine -> part.canEdit && part.browser.count { it.kind == "body" } > 1
            Fillet, Chamfer, Shell, Move, Thread, RectangularPattern, CircularPattern, MirrorBody, SplitBody, TangentPlane, Align -> part.canEdit && part.hasBody
            OffsetPlane, AnglePlane, Midplane, CrossAxis, NormalAxis, AxisAlong, InsertPart -> part.canEdit
            Extrude, Revolve, Sweep, Loft -> part.canEdit && (part.hasBody || part.areas > 0)
            Sketch, Parameters, Save -> part.canEdit
            Drawing -> part.canEdit && part.hasBody
            Measure -> !part.busy && !part.isMesh && (part.hasBody || part.areas > 0)
            Print, Render -> !part.busy && part.hasBody
            Section -> if (sketch != null) part.section != null else !part.busy && part.hasBody
            Undo -> sketch?.canUndo ?: part.canUndo
            Redo -> sketch?.canRedo ?: part.canRedo
            Clear -> work.scene.selected.isNotEmpty()
            Delete -> sketch != null && (sketch.selected > 0 || sketch.text != 0)
            Project -> part.hasBody
            Finish -> !part.busy
            else -> true
        }
    }

    /** Highlighted in the toolbar */
    fun lit(work: Workspace): Boolean {
        val s = work.scene.sketch ?: return if (this == Section) work.current?.section != null else if (this == Measure) work.measuring else kind != null && work.form?.kind == kind
        return when {
            work.scene.projecting -> this == Project
            tool >= 0 -> s.tool == tool
            rule >= 0 -> s.tool == CONSTRAIN && s.rule == rule
            else -> this == Construction && s.construction
        }
    }

    fun run(work: Workspace, actions: Actions) {
        if (!enabled(work)) return
        val scene = work.scene
        when (this) {
            None -> Unit
            Parameters -> work.parametersOpen = true
            InsertPart -> work.files = FileWindow(null, inserts = true)
            Measure -> if (work.measuring) work.closeMeasure() else work.openMeasure()
            Section -> work.toggleSection()
            Render -> work.openRender()
            Drawing -> work.openDrawing()
            Print -> work.exportOpen = true
            Undo -> work.undo()
            Redo -> work.redo()
            Clear -> scene.clearSelection()
            Fit -> scene.fit()
            Top -> scene.turnTo(-90f, 90f)
            Front -> scene.turnTo(-90f, 0f)
            Right -> scene.turnTo(0f, 0f)
            Grid -> scene.toggleGrid()
            Body -> scene.toggleBody()
            Save -> work.current?.let(actions::save)
            NewFile -> work.newFile()
            Open -> actions.open()
            Project -> scene.project(true)
            Construction -> scene.sketchDo(Native.SKETCH_CONSTRUCTION)
            Delete -> scene.sketchDo(Native.SKETCH_DELETE)
            LookAt -> scene.lookAtSketch()
            Finish -> work.finishSketch()
            else -> when {
                kind != null -> work.start(kind)
                rule >= 0 -> scene.constrain(rule)?.let { work.current?.say(it) }
                tool >= 0 -> scene.useTool(tool)
            }
        }
    }

    companion object {
        const val CONSTRAIN = 12
        private val ON_PAPER = setOf(Undo, Redo, Save, NewFile, Open) // while a drawing is shown
        private val IN_STUDIO = ON_PAPER + setOf(Fit, Top, Front, Right, Clear, Section) // in the Render mode
    }
}
