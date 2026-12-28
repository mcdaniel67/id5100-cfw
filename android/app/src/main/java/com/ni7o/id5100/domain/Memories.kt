@file:Suppress("MagicNumber") // the radio's limits and the fields of its request

package com.ni7o.id5100.domain

import java.util.Locale

/** One line of the memory list. */
data class MemoryEntry(val channel: Int, val memory: String, val hz: Long, val name: String) {
    val bank: Char? get() = memory.firstOrNull()?.takeIf { memory.length > 1 && memory[1].isDigit() }
}

/** The settings of one memory, as the radio keeps them and as an edit may change them. */
data class MemoryFields(
    val hz: Long,
    val name: String = "",
    val mode: String = "fm",
    val duplex: String = "off",
    val offsetHz: Long = 0,
    val tone: String = "off",
    /** A CTCSS frequency or a DTCS code, by [tone]; else empty. */
    val toneValue: String = "",
    /** A73, or empty for no bank. */
    val memory: String = "",
    val skip: String = "off",
)

/** One memory read whole. The radio refuses a write whose [etag] no longer matches what it holds. */
data class MemoryRecord(val channel: Int, val etag: String, val fields: MemoryFields?) {
    val label: String get() = fields?.let { "${it.memory.ifEmpty { channel.toString() }} ${it.title}" } ?: "$channel"
}

val MemoryFields.title: String get() = name.ifEmpty { mhz(hz) }

val MEMORY_MODES = listOf("fm" to "FM", "fm-n" to "FM-N", "am" to "AM", "am-n" to "AM-N", "dv" to "DV")
val MEMORY_TONES = listOf("off" to "Off", "tone" to "Tone", "tsql" to "TSQL", "dtcs" to "DTCS")
val MEMORY_SKIPS = listOf("off" to "Off", "skip" to "Skip", "pskip" to "P-skip")
val MEMORY_DUPLEXES = listOf("off" to "Off", "minus" to "DUP−", "plus" to "DUP+")

fun toneValues(tone: String): List<String> = when (tone) {
    "tone", "tsql" -> CTCSS
    "dtcs" -> DTCS
    else -> emptyList()
}

/** 146520000 is 146.520, 433012500 is 433.0125. */
fun mhz(hz: Long): String {
    val fraction = "%06d".format(Locale.ROOT, hz % 1_000_000)
    return "${hz / 1_000_000}.${fraction.take(3)}${fraction.drop(3).trimEnd('0')}"
}

private val TYPED_MHZ = Regex("(\\d{1,3})(?:[.,](\\d{0,6}))?")

fun typedHz(text: String): Long? = TYPED_MHZ.matchEntire(text.trim())?.destructured?.let { (whole, part) ->
    whole.toLong() * 1_000_000 + part.padEnd(6, '0').toLong()
}

/** The request that stores [fields]. MAIN checks every field again and writes only if [etag] still holds. */
fun writeRequest(channel: Int, etag: String, fields: MemoryFields): String = with(fields) {
    "write $channel $etag $hz $mode $duplex $offsetHz $tone ${toneValue.ifEmpty { "-" }} " +
        "${memory.ifEmpty { "-" }} $skip $name"
}

fun clearRequest(channel: Int, etag: String) = "clear $channel $etag"

data class Difference(val label: String, val now: String, val after: String) {
    val changed get() = now != after
}

private fun List<Pair<String, String>>.named(value: String) = firstOrNull { it.first == value }?.second ?: "Other"

private val LINES: List<Pair<String, (MemoryFields) -> String>> = listOf(
    "Frequency" to { mhz(it.hz) },
    "Name" to { it.name.ifEmpty { "—" } },
    "Mode" to { MEMORY_MODES.named(it.mode) },
    "Duplex" to { MEMORY_DUPLEXES.named(it.duplex) + if (it.duplex == "off") "" else " ${mhz(it.offsetHz)}" },
    "Tone" to { "${MEMORY_TONES.named(it.tone)} ${it.toneValue}".trim() },
    "Bank" to { it.memory.ifEmpty { "None" } },
    "Scan skip" to { MEMORY_SKIPS.named(it.skip) },
)

fun differences(now: MemoryFields?, after: MemoryFields?): List<Difference> =
    LINES.map { (label, text) -> Difference(label, now?.let(text) ?: "—", after?.let(text) ?: "—") }

/** Why this app cannot store [wanted] over what is there, or null. */
fun cannotWrite(wanted: MemoryFields, now: MemoryFields?): String? = when {
    MEMORY_MODES.none { it.first == wanted.mode } || wanted.duplex == "other" -> "uses a mode this app cannot write"
    wanted.mode == "dv" && now?.mode != "dv" -> "is a D-STAR memory, which this app cannot create"
    wanted.tone == "other" && now?.tone != "other" -> "uses a tone mix this app cannot create"
    else -> null
}

private val PLAIN = Regex("[ -~]*")

/** What is wrong with an edit before it goes to the radio, or null. */
fun problemWith(fields: MemoryFields, channel: Int, others: List<MemoryEntry>): String? = when {
    fields.hz !in 100_000_000 until 1_000_000_000 -> "Enter the frequency in MHz, like 146.520"
    fields.offsetHz !in 0 until 100_000_000 -> "Enter the offset in MHz, like 0.6"
    !PLAIN.matches(fields.name) -> "The radio's names take plain letters, digits and signs only"
    fields.name.length > 16 -> "The radio's names have 16 characters at most"
    fields.memory.isNotEmpty() && others.any { it.channel != channel && it.memory == fields.memory } ->
        "That place in the bank is taken"
    else -> null
}

fun findMemories(all: List<MemoryEntry>, typed: String, bank: Char?): List<MemoryEntry> {
    val text = typed.trim().uppercase(Locale.ROOT)
    return all.filter { m ->
        (bank == null || m.bank == bank) && (
            text.isEmpty() || text in m.name.uppercase(Locale.ROOT) || m.memory.startsWith(text) ||
                mhz(m.hz).startsWith(text) || m.channel.toString() == text
            )
    }.sortedWith(compareBy({ it.bank == null }, { it.memory }, { it.channel }))
}
