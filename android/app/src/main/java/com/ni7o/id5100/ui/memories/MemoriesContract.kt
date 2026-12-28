package com.ni7o.id5100.ui.memories

import com.ni7o.id5100.domain.Difference
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.MemoryFields
import com.ni7o.id5100.domain.MemoryRecord
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.mhz
import com.ni7o.id5100.domain.toneValues
import com.ni7o.id5100.domain.typedHz

data class MemoriesState(
    val radioName: String = "",
    val loading: Boolean = false,
    /** Null: not read yet. */
    val memories: List<MemoryEntry>? = null,
    val truncated: Boolean = false,
    val search: String = "",
    val bank: Char? = null,
    val note: String? = null,
    val favorites: List<Favorite> = emptyList(),
    val editor: MemoryEditor? = null,
    val undo: Undo? = null,
    val transfer: Transfer? = null,
)

/** What the owner types, before it is checked. */
data class MemoryForm(
    val hz: String = "",
    val name: String = "",
    val mode: String = "fm",
    val duplex: String = "off",
    val offset: String = "",
    val tone: String = "off",
    val toneValue: String = "",
    /** Empty: no bank. */
    val bank: String = "",
    val place: String = "",
    val skip: String = "off",
) {
    /** Unreadable numbers become -1, which the check refuses. The radio keeps an offset even with duplex off. */
    fun fields(before: MemoryFields?) = MemoryFields(
        hz = typedHz(hz) ?: -1,
        name = name.trimEnd(),
        mode = mode,
        duplex = duplex,
        offsetHz = if (duplex == "off") before?.offsetHz ?: 0 else typedHz(offset) ?: -1,
        tone = tone,
        toneValue = if (toneValues(tone).isEmpty()) "" else toneValue,
        memory = if (bank.isEmpty()) "" else bank + place,
        skip = skip,
    )

    companion object {
        fun of(fields: MemoryFields) = MemoryForm(
            mhz(fields.hz), fields.name, fields.mode, fields.duplex, mhz(fields.offsetHz), fields.tone,
            fields.toneValue, fields.memory.take(1), fields.memory.drop(1), fields.skip,
        )
    }
}

/** What will be written. [after] null clears the memory. */
data class MemoryPlan(val after: MemoryFields?, val differences: List<Difference>)

data class MemoryEditor(
    val channel: Int,
    /** Null while it is read. */
    val record: MemoryRecord? = null,
    val form: MemoryForm = MemoryForm(),
    /** Not null: waiting for the owner's yes. */
    val plan: MemoryPlan? = null,
    val writing: Boolean = false,
    /** It ended badly, or cannot be edited: there is only the way out. */
    val closed: Boolean = false,
    val note: String? = null,
)

/** Puts [was] back over what [etag] stands for. */
data class Undo(val channel: Int, val was: MemoryRecord, val etag: String, val label: String)

/** A backup or a restore under way. */
data class Transfer(
    val title: String,
    val note: String,
    val lines: List<String> = emptyList(),
    val running: Boolean = true,
    /** A backup that is ready to be saved. */
    val file: String? = null,
    /** A restore that waits for the owner's yes. */
    val restore: List<Restore> = emptyList(),
)

data class Restore(val wanted: MemoryFields, val now: MemoryRecord)

sealed interface MemoriesIntent {
    data object Open : MemoriesIntent
    data object Reload : MemoriesIntent
    data class Search(val text: String) : MemoriesIntent
    data class Bank(val bank: Char?) : MemoriesIntent
    data class Tune(val side: SideId, val memory: MemoryEntry) : MemoriesIntent
    data class ToggleFavorite(val memory: MemoryEntry) : MemoriesIntent
    data object Add : MemoriesIntent
    data class Edit(val channel: Int) : MemoriesIntent
    data class Form(val form: MemoryForm) : MemoriesIntent
    data object Review : MemoriesIntent
    data object ReviewClear : MemoriesIntent
    data object Write : MemoriesIntent
    /** From the review to the form, and from the form out. */
    data object Back : MemoriesIntent
    data object UndoLast : MemoriesIntent
    data object Backup : MemoriesIntent
    data class SaveBackup(val uri: String) : MemoriesIntent
    data class ReadBackup(val uri: String) : MemoriesIntent
    data object WriteRestore : MemoriesIntent
    data object StopTransfer : MemoriesIntent
}
