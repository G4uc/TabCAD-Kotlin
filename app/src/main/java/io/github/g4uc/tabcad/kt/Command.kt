package io.github.g4uc.tabcad.kt

import io.github.g4uc.tabcad.kt.ui.Actions

/** Everything the marking menu can hold. The names are stored in the settings, so they must not change. */
enum class Command(val title: String, val glyph: String) {
    None("Empty", ""),
    Fillet("Fillet", "fillet"),
    Box("Box", "block"),
    Undo("Undo", "undo"),
    Redo("Redo", "redo"),
    Clear("Clear", "close"),
    Fit("Fit", "fit"),
    Top("Top", "cube"),
    Front("Front", "cube"),
    Right("Right", "cube"),
    Grid("Grid", "grid"),
    Body("Body", "eye"),
    Save("Save", "save"),
    NewFile("New File", "file"),
    Open("Open", "folder");

    fun enabled(work: Workspace): Boolean {
        val part = work.current
        return when (this) {
            None -> false
            Fillet -> part?.canEdit == true && part.hasBody
            Box -> part?.canEdit == true && !part.hasBody
            Undo -> part?.canUndo == true
            Redo -> part?.canRedo == true
            Clear -> work.scene.selected.isNotEmpty()
            Save -> part?.canEdit == true
            else -> true
        }
    }

    fun run(work: Workspace, actions: Actions) {
        if (!enabled(work)) return
        val scene = work.scene
        when (this) {
            None -> Unit
            Fillet, Box -> work.start(this)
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
        }
    }
}
