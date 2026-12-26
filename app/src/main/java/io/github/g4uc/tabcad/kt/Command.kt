package io.github.g4uc.tabcad.kt

import io.github.g4uc.tabcad.kt.ui.Actions

/** Where a command makes sense. */
enum class Where { Model, Sketch, Both }

/**
 * Everything the marking menus and the toolbars can hold. The names are stored in the settings, so they must not
 * change. [tool] and [rule] are the numbers of SketchTool and Rule in C++.
 */
enum class Command(val title: String, val glyph: String, val place: Where = Where.Model, val kind: Kind? = null, val tool: Int = -1, val rule: Int = -1, val brief: String = title) {
    None("Empty", "", Where.Both),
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
    NewComponent("New Component", "newcomponent", brief = "Component"),
    Ground("Ground", "ground", kind = Kind.Ground),
    RigidGroup("Rigid Group", "rigidgroup", kind = Kind.RigidGroup, brief = "Group"),
    Joint("Joint", "joint", kind = Kind.Joint),
    AsBuiltJoint("As-Built Joint", "asbuilt", kind = Kind.AsBuilt, brief = "As-Built"),
    JointOrigin("Joint Origin", "jointorigin", kind = Kind.JointOrigin, brief = "Origin"),
    DriveJoints("Drive Joints", "drive", brief = "Drive"),
    MotionLink("Motion Link", "motionlink", brief = "Link"),
    ContactSet("Contact Set", "contact", kind = Kind.Contact, brief = "Contact"),
    Interference("Interference", "interference", brief = "Interfere"),
    PartsList("Parts List", "partslist", brief = "Parts List"),
    ExplodedView("Exploded View", "exploded", brief = "Exploded"),
    Measure("Measure", "measure"),
    Section("Section Analysis", "section", Where.Both, brief = "Section"),
    Parameters("Parameters", "fx"),
    Render("Render", "render"),
    Drawing("Drawing", "drawing"),
    Print("3D Print", "print"),
    Picture("Picture", "picture"),

    Select("Select", "select", Where.Sketch, tool = 0),
    Line("Line", "line", Where.Sketch, tool = 1),
    Rectangle("Rectangle", "rectangle", Where.Sketch, tool = 2),
    Circle("Circle", "circle", Where.Sketch, tool = 3),
    Arc("Arc", "arc", Where.Sketch, tool = 4),
    Polygon("Polygon", "polygon", Where.Sketch, tool = 5),
    Slot("Slot", "slot", Where.Sketch, tool = 6),
    Point("Point", "point", Where.Sketch, tool = 7),
    Trim("Trim", "trim", Where.Sketch, tool = 8),
    Corner("Fillet", "fillet", Where.Sketch, tool = 9),
    Mirror("Mirror", "mirror", Where.Sketch, tool = 10),
    Dimension("Dimension", "dimension", Where.Sketch, tool = 11),
    Freehand("Freehand", "freehand", Where.Sketch, tool = 13),
    /** Only a switch in the window of [Line]; it stands in no toolbar or list. */
    Centerline("Centerline", "centerline", Where.Sketch, tool = 14),
    Text("Text", "text", Where.Sketch, tool = 15),
    Ellipse("Ellipse", "ellipse", Where.Sketch, tool = 16),
    Spline("Spline", "spline", Where.Sketch, tool = 17),
    Offset("Offset", "offset", Where.Sketch, tool = 18),
    ImportSvg("Import SVG", "importsvg", Where.Both),
    Project("Project", "project", Where.Sketch),
    Coincident("Coincident", "coincident", Where.Sketch, rule = 0),
    Horizontal("Horizontal", "horizontal", Where.Sketch, rule = 2),
    Vertical("Vertical", "vertical", Where.Sketch, rule = 3),
    Parallel("Parallel", "parallel", Where.Sketch, rule = 4),
    Perpendicular("Perpendicular", "perpendicular", Where.Sketch, rule = 5),
    Equal("Equal", "equal", Where.Sketch, rule = 6),
    Tangent("Tangent", "tangent", Where.Sketch, rule = 7),
    Midpoint("Midpoint", "midpoint", Where.Sketch, rule = 8),
    Symmetric("Symmetry", "symmetric", Where.Sketch, rule = 9),
    Collinear("Collinear", "collinear", Where.Sketch, rule = 10),
    Concentric("Concentric", "concentric", Where.Sketch, rule = 11),
    Fix("Fix", "fix", Where.Sketch, rule = 12),
    Construction("Construction", "construction", Where.Sketch),
    Delete("Delete", "delete", Where.Sketch),
    LookAt("Look At", "lookat", Where.Sketch),
    Finish("Finish Sketch", "check", Where.Sketch),

    Undo("Undo", "undo", Where.Both),
    Redo("Redo", "redo", Where.Both),
    Clear("Clear", "close"),
    Fit("Fit", "fit", Where.Both),
    Top("Top", "cube"),
    Front("Front", "cube"),
    Right("Right", "cube"),
    Grid("Grid", "grid", Where.Both),
    Body("Body", "eye", Where.Both),
    Save("Save", "save", Where.Both),
    NewFile("New File", "file"),
    Open("Open", "folder");

    fun fits(sketching: Boolean) = place == Where.Both || place == if (sketching) Where.Sketch else Where.Model

    fun enabled(work: Workspace): Boolean {
        val part = work.current ?: return this == NewFile || this == Open
        val sketch = work.scene.sketch
        if (sketch != null && (this == Extrude || this == Revolve || this == Sweep || this == Loft)) return !part.busy && sketch.pickedAreas > 0 // it finishes the sketch
        if (!fits(sketch != null) || (work.sheet != null || work.picture != null) && this !in ON_PAPER || work.studio != null && this !in IN_STUDIO) return false
        return when (this) {
            None -> false
            Box -> part.canEdit && !part.hasBody
            Combine -> part.canEdit && part.browser.count { it.kind == "body" } > 1
            Fillet, Chamfer, Shell, Move, Thread, RectangularPattern, CircularPattern, MirrorBody, SplitBody, TangentPlane, Align, Ground, JointOrigin -> part.canEdit && part.hasBody
            Joint, AsBuiltJoint, RigidGroup, ContactSet -> part.canEdit && part.browser.count { it.kind == "body" } > 1
            Interference, ExplodedView -> !part.busy && part.browser.count { it.kind == "body" } > 1
            DriveJoints -> part.canEdit && part.steps.any { it.isJoint }
            MotionLink -> part.canEdit && part.steps.count { it.isJoint } > 1
            PartsList -> !part.busy && !part.isMesh && part.hasBody
            NewComponent -> part.canEdit
            OffsetPlane, AnglePlane, Midplane, CrossAxis, NormalAxis, AxisAlong, InsertPart -> part.canEdit
            Extrude, Revolve, Sweep, Loft -> part.canEdit && (part.hasBody || part.areas > 0)
            Sketch, Parameters, Save, ImportSvg, Picture -> part.canEdit
            Drawing -> part.canEdit && part.hasBody
            Measure -> !part.busy && !part.isMesh && (part.hasBody || part.areas > 0)
            Print, Render -> !part.busy && part.hasBody
            Section -> if (sketch != null) part.section != null else !part.busy && part.hasBody
            Undo -> work.picture?.run { before.isNotEmpty() } ?: sketch?.canUndo ?: part.canUndo
            Redo -> work.picture?.run { after.isNotEmpty() } ?: sketch?.canRedo ?: part.canRedo
            Clear -> work.scene.selected.isNotEmpty()
            Delete -> sketch != null && (sketch.selected > 0 || sketch.text != 0)
            Project -> part.hasBody
            Finish -> !part.busy
            else -> true
        }
    }

    /** Highlighted in the toolbar */
    fun lit(work: Workspace): Boolean {
        val s = work.scene.sketch ?: return if (this == Section) work.current?.section != null else if (this == Measure) work.measuring else if (work.bench != null) work.bench?.tool == this else kind != null && work.form?.kind == kind
        return when {
            work.scene.projecting -> this == Project
            tool >= 0 -> s.tool == tool || this == Line && s.tool == Centerline.tool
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
            NewComponent -> work.newComponent()
            DriveJoints, MotionLink, Interference, PartsList, ExplodedView -> work.toggleBench(this)
            InsertPart -> work.files = FileWindow(null, inserts = true)
            Measure -> if (work.measuring) work.closeMeasure() else work.openMeasure()
            Section -> work.toggleSection()
            Render -> work.openRender()
            Drawing -> work.openDrawing()
            Print -> work.exportOpen = true
            Picture -> work.openPicture()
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
            ImportSvg -> actions.pickSvg()
            else -> when {
                kind != null -> work.start(kind)
                rule >= 0 -> scene.constrain(rule)?.let { work.current?.say(it) }
                tool >= 0 -> scene.useTool(tool)
            }
        }
    }

    companion object {
        const val CONSTRAIN = 12
        private val ON_PAPER = setOf(Undo, Redo, Save, NewFile, Open) // while a drawing or a picture is shown
        private val IN_STUDIO = ON_PAPER + setOf(Fit, Top, Front, Right, Clear, Section) // in the Render mode
    }
}
