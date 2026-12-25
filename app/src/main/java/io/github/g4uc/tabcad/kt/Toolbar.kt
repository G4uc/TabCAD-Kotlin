package io.github.g4uc.tabcad.kt

/** A section of the toolbar: what it holds, and the [shown] ones of it, as long as the user has not changed that. */
enum class ToolGroup(val title: String, val sketch: Boolean, val commands: List<Command>, val shown: Set<Command>) {
    Create("CREATE", false,
        listOf(Command.Sketch, Command.Extrude, Command.Revolve, Command.Sweep, Command.Loft, Command.Thread, Command.RectangularPattern, Command.CircularPattern, Command.MirrorBody, Command.Box),
        setOf(Command.Sketch, Command.Extrude, Command.Revolve, Command.Sweep, Command.Thread, Command.RectangularPattern)),
    Modify("MODIFY", false,
        listOf(Command.Fillet, Command.Chamfer, Command.Shell, Command.Move, Command.Combine, Command.SplitBody, Command.Parameters),
        setOf(Command.Fillet, Command.Chamfer, Command.Shell, Command.Move, Command.Combine, Command.Parameters)),
    Construct("CONSTRUCT", false,
        listOf(Command.OffsetPlane, Command.AnglePlane, Command.Midplane, Command.TangentPlane, Command.AxisAlong, Command.CrossAxis, Command.NormalAxis),
        setOf(Command.OffsetPlane)),
    Assemble("ASSEMBLE", false, listOf(Command.InsertPart, Command.Align), setOf(Command.InsertPart, Command.Align)),
    Inspect("INSPECT", false, listOf(Command.Measure, Command.Section), setOf(Command.Measure, Command.Section)),

    SketchSelect("SELECT", true, listOf(Command.Select, Command.Dimension), setOf(Command.Select, Command.Dimension)),
    SketchSolid("SOLID", true, listOf(Command.Extrude, Command.Revolve, Command.Sweep, Command.Loft), setOf(Command.Extrude, Command.Revolve)),
    SketchCreate("CREATE", true,
        listOf(Command.Freehand, Command.Line, Command.Centerline, Command.Rectangle, Command.Circle, Command.Arc, Command.Polygon, Command.Text, Command.Project, Command.Slot, Command.Point, Command.Construction),
        setOf(Command.Freehand, Command.Line, Command.Centerline, Command.Rectangle, Command.Circle, Command.Arc, Command.Polygon, Command.Text, Command.Project)),
    SketchModify("MODIFY", true, listOf(Command.Trim, Command.Corner, Command.Mirror, Command.Delete), setOf(Command.Trim, Command.Corner, Command.Mirror, Command.Delete)),
    SketchConstraints("CONSTRAINTS", true, Command.entries.filter { it.rule >= 0 }, Command.entries.filter { it.rule >= 0 }.toSet());

    /** Constraints are small icons in two rows. */
    val small get() = this == SketchConstraints
    val first get() = Tools(commands.filter { it in shown }, commands.filter { it !in shown })
}

/** The commands of a section in the order of the user: beside each other in the toolbar, and the rest in its menu. */
data class Tools(val shown: List<Command>, val more: List<Command>) {
    fun text() = shown.joinToString(",") { it.name } + "|" + more.joinToString(",") { it.name }

    /** Puts a command one place further up or down; at the border it goes over to the other list. */
    fun moved(command: Command, down: Boolean): Tools {
        val all = shown + more
        val at = all.indexOf(command)
        if (at < 0) return this
        if (command in shown && down && command == shown.last()) return Tools(shown - command, listOf(command) + more)
        if (command in more && !down && command == more.first()) return Tools(shown + command, more - command)
        val to = if (down) at + 1 else at - 1
        if (to !in all.indices) return this
        val next = all.toMutableList().also { it[at] = it[to]; it[to] = command }
        return Tools(next.take(shown.size), next.drop(shown.size))
    }
    /** From the toolbar into the menu, or back to the end of the toolbar */
    fun switched(command: Command) = if (command in shown) Tools(shown - command, listOf(command) + more) else Tools(shown + command, more - command)

    companion object {
        /** Commands that are not in [text], because they came with a newer version, stand where they do at first. */
        fun read(text: String?, section: ToolGroup): Tools {
            if (text == null || '|' !in text) return section.first
            val seen = HashSet<String>()
            fun list(names: String) = names.split(',').mapNotNull { n -> section.commands.firstOrNull { it.name == n && seen.add(n) } }
            val shown = list(text.substringBefore('|'))
            val more = list(text.substringAfter('|'))
            val new = section.commands.filter { it.name !in seen }
            return Tools(shown + new.filter { it in section.shown }, more + new.filter { it !in section.shown })
        }
    }
}
