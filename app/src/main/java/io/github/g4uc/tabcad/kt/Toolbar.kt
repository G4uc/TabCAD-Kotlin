package io.github.g4uc.tabcad.kt

/** What the toolbar is for: making bodies, putting parts together, or drawing a sketch. */
enum class ToolTab(val title: String) { Solid("Solid"), Assemble("Assemble"), Sketch("Sketch") }

/** A section of the toolbar: what it holds, and the [shown] ones of it, as long as the user has not changed that. */
enum class ToolGroup(val title: String, val tab: ToolTab, val commands: List<Command>, val shown: Set<Command>) {
    Create("CREATE", ToolTab.Solid,
        listOf(Command.Sketch, Command.Extrude, Command.Revolve, Command.Sweep, Command.Loft, Command.Thread, Command.RectangularPattern, Command.CircularPattern, Command.MirrorBody, Command.Box, Command.ImportSvg),
        setOf(Command.Sketch, Command.Extrude, Command.Revolve, Command.Sweep, Command.Thread, Command.RectangularPattern)),
    Modify("MODIFY", ToolTab.Solid,
        listOf(Command.Fillet, Command.Chamfer, Command.Shell, Command.Move, Command.Combine, Command.SplitBody, Command.Parameters),
        setOf(Command.Fillet, Command.Chamfer, Command.Shell, Command.Move, Command.Combine, Command.Parameters)),
    Construct("CONSTRUCT", ToolTab.Solid,
        listOf(Command.OffsetPlane, Command.AnglePlane, Command.Midplane, Command.TangentPlane, Command.AxisAlong, Command.CrossAxis, Command.NormalAxis),
        setOf(Command.OffsetPlane)),
    Assemble("PARTS", ToolTab.Assemble, listOf(Command.InsertPart, Command.NewComponent, Command.Align, Command.Ground, Command.RigidGroup, Command.Move), setOf(Command.InsertPart, Command.NewComponent, Command.Align, Command.Ground, Command.RigidGroup)),
    Joints("JOINTS", ToolTab.Assemble, listOf(Command.Joint, Command.AsBuiltJoint, Command.JointOrigin), setOf(Command.Joint, Command.AsBuiltJoint, Command.JointOrigin)),
    Motion("MOTION", ToolTab.Assemble, listOf(Command.DriveJoints, Command.MotionLink, Command.ContactSet), setOf(Command.DriveJoints, Command.MotionLink, Command.ContactSet)),
    AssembleInspect("INSPECT", ToolTab.Assemble, listOf(Command.Interference, Command.PartsList, Command.ExplodedView, Command.Measure, Command.Section), setOf(Command.Interference, Command.PartsList, Command.ExplodedView, Command.Measure, Command.Section)),
    Inspect("INSPECT", ToolTab.Solid, listOf(Command.Measure, Command.Section), setOf(Command.Measure, Command.Section)),

    SketchSelect("SELECT", ToolTab.Sketch, listOf(Command.Select, Command.Dimension), setOf(Command.Select, Command.Dimension)),
    SketchSolid("SOLID", ToolTab.Sketch, listOf(Command.Extrude, Command.Revolve, Command.Sweep, Command.Loft), setOf(Command.Extrude, Command.Revolve)),
    SketchCreate("CREATE", ToolTab.Sketch,
        listOf(Command.Freehand, Command.Line, Command.Rectangle, Command.Circle, Command.Arc, Command.Polygon, Command.Ellipse, Command.Spline, Command.Text, Command.Project, Command.ImportSvg, Command.Slot, Command.Point, Command.Construction),
        setOf(Command.Freehand, Command.Line, Command.Rectangle, Command.Circle, Command.Arc, Command.Polygon, Command.Ellipse, Command.Spline, Command.Text, Command.Project)),
    SketchModify("MODIFY", ToolTab.Sketch, listOf(Command.Trim, Command.Corner, Command.Offset, Command.Mirror, Command.Delete), setOf(Command.Trim, Command.Corner, Command.Offset, Command.Mirror, Command.Delete)),
    SketchConstraints("CONSTRAINTS", ToolTab.Sketch, Command.entries.filter { it.rule >= 0 }, Command.entries.filter { it.rule >= 0 }.toSet());

    /** Constraints are small icons in two rows. */
    val small get() = this == SketchConstraints
    val first get() = Tools(commands.filter { it in shown }, commands.filter { it !in shown }.byName())
}

/** The commands of a section: beside each other in the toolbar in the order of the user, and the rest in its menu, from A to Z. */
data class Tools(val shown: List<Command>, val more: List<Command>) {
    fun text() = shown.joinToString(",") { it.name } + "|" + more.joinToString(",") { it.name }

    companion object {
        /** All sections. A tool may stand in another section of its tab; one that is stored nowhere, because it came with a newer version, stands where it does at first. */
        fun read(stored: (ToolGroup) -> String?): Map<ToolGroup, Tools> {
            val all = LinkedHashMap<ToolGroup, Tools>()
            for (tab in ToolGroup.entries.groupBy { it.tab }.values) {
                val known = tab.flatMap { it.commands }
                val seen = HashSet<Command>()
                fun list(names: String) = names.split(',').mapNotNull { n -> known.firstOrNull { it.name == n && seen.add(it) } }
                for (section in tab) stored(section)?.takeIf { '|' in it }?.let { all[section] = Tools(list(it.substringBefore('|')), list(it.substringAfter('|'))) }
                for (section in tab) {
                    val new = section.commands.filter { it !in seen }
                    val old = all[section]
                    all[section] = Tools(old?.shown.orEmpty() + new.filter { it in section.shown }, (old?.more.orEmpty() + new.filter { it !in section.shown }).byName())
                }
            }
            return all
        }

        /** [command] taken from where it is and put into [section], at place [at] of the toolbar or into the menu */
        fun moved(all: Map<ToolGroup, Tools>, command: Command, section: ToolGroup, shown: Boolean, at: Int): Map<ToolGroup, Tools> = all.mapValues { (s, t) ->
            if (s.tab != section.tab) return@mapValues t
            val left = Tools(t.shown - command, t.more - command)
            if (s != section) left
            else if (shown) left.copy(shown = left.shown.toMutableList().also { it.add(at.coerceIn(0, it.size), command) })
            else left.copy(more = (left.more + command).byName())
        }
    }
}

/** From A to Z, as they are called on the screen; the empty place comes first. */
fun List<Command>.byName() = sortedWith(compareBy({ it != Command.None }, { it.title.lowercase() }))
