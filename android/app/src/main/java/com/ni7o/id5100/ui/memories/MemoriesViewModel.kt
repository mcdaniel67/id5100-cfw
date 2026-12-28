package com.ni7o.id5100.ui.memories

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.Documents
import com.ni7o.id5100.data.RadioApi
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.BadBackup
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.MemoryFields
import com.ni7o.id5100.domain.MemoryRecord
import com.ni7o.id5100.domain.cannotWrite
import com.ni7o.id5100.domain.clearRequest
import com.ni7o.id5100.domain.differences
import com.ni7o.id5100.domain.mhz
import com.ni7o.id5100.domain.problemWith
import com.ni7o.id5100.domain.readBackup
import com.ni7o.id5100.domain.title
import com.ni7o.id5100.domain.whyText
import com.ni7o.id5100.domain.writeBackup
import com.ni7o.id5100.domain.writeRequest
import dagger.hilt.android.lifecycle.HiltViewModel
import java.io.IOException
import java.util.Locale
import javax.inject.Inject
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

private const val SHARING_STOP_TIMEOUT_MILLIS = 5_000L
private const val CHANNELS = 1_000

/** The outcomes after which the radio's content is in doubt, so it is read again. */
private val IN_DOUBT = setOf("no_answer", "unverified")

private fun editText(code: String): String = when (code) {
    "refused" -> "The radio refused it and changed nothing. Check the frequency, offset and bank place, " +
        "or whether the memory changed or a side is showing it."
    "busy" -> "The radio stayed busy, so nothing was written"
    "changed" -> "This memory has changed since it was read, so it was left alone. Open it again."
    "no_answer" -> "The radio did not confirm it. Open this memory again to see what it holds."
    "unverified" -> "The radio wrote it but holds something else. Open this memory again to see what it holds."
    else -> whyText(code)
}

@Suppress("TooManyFunctions") // one for each step of an edit, a backup and a restore
@HiltViewModel
class MemoriesViewModel @Inject constructor(
    saved: SavedStateHandle,
    private val repository: RadioRepository,
    private val monitor: BridgeMonitor,
    private val api: RadioApi,
    private val documents: Documents,
) : ViewModel() {
    private val radioId: Long = checkNotNull(saved["radioId"])
    private val own = MutableStateFlow(MemoriesState())

    /** Stays up with this page. */
    private val connection = monitor.watch(radioId).onStart { emit(BridgeSnapshot()) }
    private var opening: Job? = null
    private var transfer: Job? = null

    /** A restore ends after the memory it is writing, never in the middle of one. */
    @Volatile private var stopping = false

    val state: StateFlow<MemoriesState> =
        combine(repository.radio(radioId), repository.favorites(radioId), own, connection) { radio, stars, state, _ ->
            state.copy(radioName = radio?.name.orEmpty(), favorites = stars)
        }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), MemoriesState())

    @Suppress("CyclomaticComplexMethod") // one line for each intent
    fun onIntent(intent: MemoriesIntent) {
        when (intent) {
            MemoriesIntent.Open -> if (own.value.memories == null) load(again = false)
            MemoriesIntent.Reload -> load(again = true)
            is MemoriesIntent.Search -> own.update { it.copy(search = intent.text) }
            is MemoriesIntent.Bank -> own.update { it.copy(bank = intent.bank) }
            is MemoriesIntent.Tune -> tune("memory ${intent.side.letter} ${intent.memory.channel}")
            is MemoriesIntent.ToggleFavorite -> viewModelScope.launch {
                val m = intent.memory
                repository.toggleFavorite(radioId, Favorite(m.channel, m.hz, m.name, m.memory))
            }
            MemoriesIntent.Add -> add()
            is MemoriesIntent.Edit -> open(intent.channel)
            is MemoriesIntent.Form -> edit { copy(form = intent.form, note = null) }
            MemoriesIntent.Review -> review()
            MemoriesIntent.ReviewClear -> edit {
                val plan = MemoryPlan(null, differences(record?.fields, null))
                copy(plan = plan, note = "This erases the memory in the radio.")
            }
            MemoriesIntent.Write -> write()
            MemoriesIntent.Back -> back()
            MemoriesIntent.UndoLast -> undo()
            MemoriesIntent.Backup -> backup()
            is MemoriesIntent.SaveBackup -> saveBackup(intent.uri)
            is MemoriesIntent.ReadBackup -> compare(intent.uri)
            MemoriesIntent.WriteRestore -> restore()
            MemoriesIntent.StopTransfer -> stopTransfer()
        }
    }

    private fun edit(change: MemoryEditor.() -> MemoryEditor) = own.update { it.copy(editor = it.editor?.change()) }

    private fun load(again: Boolean) {
        if (own.value.loading) return
        own.update { it.copy(loading = true, note = null, memories = null) }
        viewModelScope.launch {
            try {
                val list = monitor.connected(radioId) {
                    api.memories(radioId, again) { so -> own.update { it.copy(memories = so) } }
                }
                own.update { it.copy(memories = list.memories, truncated = list.truncated) }
                repository.freshenFavorites(radioId, list.memories)
            } catch (e: BridgeException) {
                own.update { it.copy(memories = null, note = e.message) }
            }
            own.update { it.copy(loading = false) }
        }
    }

    private fun tune(request: String) {
        viewModelScope.launch {
            val why = try {
                monitor.connected(radioId) { api.act(radioId, request) }?.let(::whyText)
            } catch (e: BridgeException) {
                e.message
            }
            own.update { it.copy(note = why) }
        }
    }

    private fun add() {
        val used = own.value.memories?.map { it.channel }?.toSet() ?: return
        val free = (0 until CHANNELS).firstOrNull { it !in used }
        if (free == null) own.update { it.copy(note = "All 1000 memories are used") } else open(free)
    }

    private fun open(channel: Int) {
        opening?.cancel()
        own.update { it.copy(editor = MemoryEditor(channel), note = null) }
        opening = viewModelScope.launch {
            try {
                val record = monitor.connected(radioId) { api.memory(radioId, channel) }
                edit { opened(record) }
            } catch (e: BridgeException) {
                edit { copy(closed = true, note = e.message) }
            }
        }
    }

    private fun MemoryEditor.opened(record: MemoryRecord): MemoryEditor {
        val fields = record.fields
        val bank = own.value.bank?.toString().orEmpty()
        val form = fields?.let { MemoryForm.of(it) }
            ?: freePlaces(bank, channel).firstOrNull()?.takeIf { bank.isNotEmpty() }
                ?.let { MemoryForm(bank = bank, place = it) }
            ?: MemoryForm()
        val foreign = fields != null && cannotWrite(fields, fields) != null
        return copy(
            record = record, form = form, closed = foreign,
            note = if (foreign) "This memory uses a mode this app cannot edit" else null,
        )
    }

    private fun freePlaces(bank: String, channel: Int) = freePlaces(own.value.memories.orEmpty(), bank, channel)

    private fun review() {
        val editor = own.value.editor ?: return
        val before = editor.record?.fields
        val after = editor.form.fields(before)
        val lines = differences(before, after)
        val problem = problemWith(after, editor.channel, own.value.memories.orEmpty())
            ?: "Nothing is changed".takeIf { lines.none { it.changed } }
        edit {
            if (problem != null) {
                copy(note = problem)
            } else {
                val what =
                    if (before == null) "This fills empty channel $channel." else "This replaces the radio's memory."
                copy(plan = MemoryPlan(after, lines), note = what)
            }
        }
    }

    private fun back() {
        val editor = own.value.editor ?: return
        when {
            editor.writing -> Unit
            editor.plan != null && !editor.closed -> edit { copy(plan = null, note = null) }
            else -> {
                opening?.cancel()
                own.update { it.copy(editor = null) }
            }
        }
    }

    @Suppress("CyclomaticComplexMethod", "ReturnCount") // each outcome is told apart
    private fun write() {
        val editor = own.value.editor ?: return
        val plan = editor.plan ?: return
        val was = editor.record ?: return
        if (editor.writing || editor.closed) return
        edit { copy(writing = true, note = "Writing…") }
        val request = plan.after?.let { writeRequest(was.channel, was.etag, it) } ?: clearRequest(was.channel, was.etag)
        viewModelScope.launch {
            val (why, now) = send(was.channel, was.etag, request)
            if (now != null) relist(now)
            if (why != null) {
                edit { copy(writing = false, closed = true, note = editText(why)) }
                return@launch
            }
            val undo = now?.takeIf { was.fields == null || cannotWrite(was.fields, it.fields) == null }
                ?.let { Undo(was.channel, was, it.etag, (was.fields ?: it.fields)?.title.orEmpty()) }
            val said = when {
                now == null -> "Written, but it could not be read back"
                now.fields == null -> "Channel ${now.channel} is empty now"
                else -> "Saved ${now.fields.title}"
            }
            own.update { it.copy(editor = null, undo = undo, note = said) }
        }
    }

    /** Writes, then reads the memory back when it was, or may have been, changed. */
    private suspend fun send(channel: Int, seen: String, request: String): Pair<String?, MemoryRecord?> = try {
        monitor.connected(radioId) {
            val why = api.edit(radioId, channel, seen, request)
            val now = try {
                if (why == null || why in IN_DOUBT) api.memory(radioId, channel) else null
            } catch (@Suppress("SwallowedException") e: BridgeException) {
                null // the outcome says what matters
            }
            why to now
        }
    } catch (@Suppress("SwallowedException") e: BridgeException) {
        "not_connected" to null
    }

    private suspend fun relist(now: MemoryRecord) {
        own.update { state ->
            val others = state.memories?.filter { it.channel != now.channel } ?: return@update state
            val entry = now.fields?.let { MemoryEntry(now.channel, it.memory, it.hz, it.name) }
            state.copy(memories = (others + listOfNotNull(entry)).sortedBy { it.channel })
        }
        val cleared = now.channel.takeIf { now.fields == null }
        repository.freshenFavorites(radioId, own.value.memories.orEmpty(), cleared)
    }

    private fun undo() {
        val undo = own.value.undo ?: return
        own.update { it.copy(undo = null, note = "Undoing…") }
        val request = undo.was.fields?.let { writeRequest(undo.channel, undo.etag, it) }
            ?: clearRequest(undo.channel, undo.etag)
        viewModelScope.launch {
            val (why, now) = send(undo.channel, undo.etag, request)
            if (now != null) relist(now)
            own.update {
                when (why) {
                    null -> it.copy(note = "Put ${undo.label} back")
                    "changed" -> it.copy(note = "That memory has changed since, so it was left alone")
                    in IN_DOUBT -> it.copy(note = editText(why))
                    else -> it.copy(note = editText(why), undo = undo) // nothing was written
                }
            }
        }
    }

    private fun transfer(title: String, note: String, block: suspend () -> Transfer) {
        if (own.value.transfer?.running == true) return
        stopping = false
        own.update { it.copy(transfer = Transfer(title, note)) }
        transfer = viewModelScope.launch {
            val end = try {
                block()
            } catch (e: BridgeException) {
                Transfer(title, "Nothing was written. ${e.message}")
            } catch (e: BadBackup) {
                Transfer(title, e.message.orEmpty())
            } catch (e: IOException) {
                Transfer(title, "The file could not be used: ${e.message}")
            }
            own.update { it.copy(transfer = end.copy(running = false)) }
        }
    }

    private fun progress(note: String) = own.update { it.copy(transfer = it.transfer?.copy(note = note)) }

    private fun backup() {
        val list = own.value.memories?.sortedBy { it.channel } ?: return
        transfer("Back up", "Reading…") {
            val read = monitor.connected(radioId) {
                list.mapIndexedNotNull { i, entry ->
                    progress("Reading ${i + 1} of ${list.size}…")
                    api.memory(radioId, entry.channel).fields?.let { entry.channel to it }
                }
            }
            val note = "${read.size} memories are ready to save. D-STAR call signs are not in the file."
            Transfer("Back up", note, file = writeBackup(read))
        }
    }

    private fun saveBackup(uri: String) {
        val file = own.value.transfer?.file ?: return
        transfer("Back up", "Saving…") {
            documents.write(uri, file)
            Transfer("Back up", "Saved")
        }
    }

    private fun compare(uri: String) = transfer("Restore", "Reading the file…") {
        val list = readBackup(documents.read(uri))
        val lines = mutableListOf<String>()
        val todo = mutableListOf<Restore>()
        var same = 0
        monitor.connected(radioId) {
            list.forEachIndexed { i, (channel, wanted) ->
                progress("Comparing ${i + 1} of ${list.size}…")
                val now = api.memory(radioId, channel)
                val label = "${wanted.memory.ifEmpty { "$channel" }} ${wanted.title}"
                val cannot = cannotWrite(wanted, now.fields)
                when {
                    now.fields == wanted -> same++
                    cannot != null -> lines += "$label: left out, it $cannot"
                    else -> {
                        todo += Restore(wanted, now)
                        lines += "$label: ${changesOf(now, wanted)}"
                    }
                }
            }
        }
        val note = if (todo.isEmpty()) {
            "Nothing to write. $same already match."
        } else {
            "${todo.size} to write, $same already match. Memories that are not in the file stay as they are."
        }
        Transfer("Restore", note, lines, restore = todo)
    }

    private fun changesOf(now: MemoryRecord, wanted: MemoryFields): String =
        if (now.fields == null) {
            "new, in empty channel ${now.channel}, ${mhz(wanted.hz)}"
        } else {
            differences(now.fields, wanted).filter { it.changed }
                .joinToString(" · ") { "${it.label}: ${it.now} → ${it.after}" }
        }

    /** Two rounds: a bank place may only come free once another memory has moved. */
    @Suppress("CyclomaticComplexMethod") // each reason to stop
    private fun restore() {
        val all = own.value.transfer?.restore.orEmpty()
        if (all.isEmpty()) return
        own.update { it.copy(undo = null) }
        transfer("Restore", "Writing…") {
            val done = mutableListOf<Restore>()
            var left = emptyMap<Restore, String>()
            var round = all
            repeat(2) {
                if (stopping) return@repeat
                left = left - round.toSet()
                for (item in round) {
                    if (stopping) break
                    progress("Writing ${done.size + 1} of ${all.size}…")
                    val why = restoreOne(item)
                    if (why == null) done += item else left = left + (item to why)
                    if (why == "remote_off" || why == "no_answer" || why == "not_connected") stopping = true
                }
                round = left.filterValues { it == "refused" || it == "busy" }.keys.toList()
            }
            val lines = left.map { (item, why) -> "${item.wanted.title}: ${editText(why)}" }
            val untouched = all.size - done.size - left.size
            val note = "${done.size} of ${all.size} written" + if (untouched > 0) ", then stopped" else ""
            Transfer("Restore", note, lines)
        }
    }

    /** Only over what the owner saw when saying yes: the tag must still be the same. */
    private suspend fun restoreOne(item: Restore): String? = try {
        monitor.connected(radioId) {
            val now = item.now
            api.edit(radioId, now.channel, now.etag, writeRequest(now.channel, now.etag, item.wanted))
        }.also { if (it == null) relist(item.now.copy(fields = item.wanted)) }
    } catch (@Suppress("SwallowedException") e: BridgeException) {
        "not_connected"
    }

    /** Reading stops at once, writing after the present memory. When nothing runs, closes the page. */
    private fun stopTransfer() {
        val now = own.value.transfer ?: return
        when {
            !now.running -> own.update { it.copy(transfer = null) }
            now.note.startsWith("Writing") -> stopping = true
            else -> {
                transfer?.cancel()
                own.update { it.copy(transfer = null) }
            }
        }
    }
}

fun freePlaces(memories: List<MemoryEntry>, bank: String, channel: Int): List<String> {
    val taken = memories.filter { it.channel != channel && it.memory.startsWith(bank) }
        .map { it.memory.drop(1) }.toSet()
    return (0 until PLACES).map { "%02d".format(Locale.ROOT, it) }.filter { it !in taken }
}

private const val PLACES = 100
