/* One check for each column of the file. */
@file:Suppress("MagicNumber", "MatchingDeclarationName", "ThrowsCount", "CyclomaticComplexMethod")

package com.ni7o.id5100.domain

/** What is wrong with a backup file, for its owner. */
class BadBackup(message: String) : Exception(message)

private val COLUMNS =
    listOf("channel", "memory", "name", "hz", "mode", "duplex", "offset_hz", "tone", "tone_value", "skip")

/** The web page's spreadsheet, so a file from either can be restored by the other. */
fun writeBackup(memories: List<Pair<Int, MemoryFields>>): String {
    val lines = memories.map { (channel, m) ->
        listOf(
            "$channel", m.memory, m.name, "${m.hz}", m.mode, m.duplex, "${m.offsetHz}", m.tone, m.toneValue, m.skip,
        ).joinToString(",", transform = ::cell)
    }
    return (listOf(COLUMNS.joinToString(",")) + lines).joinToString("\r\n", postfix = "\r\n")
}

private fun cell(value: String): String {
    val quoted = value.any { it in ",\"\n" } || value.trim() != value
    return if (quoted) "\"${value.replace("\"", "\"\"")}\"" else value
}

fun readBackup(text: String): List<Pair<Int, MemoryFields>> {
    val rows = csvRows(text)
    val at = COLUMNS.map { rows.firstOrNull().orEmpty().indexOf(it) }
    if (-1 in at) throw BadBackup("This is not a memory backup")
    if (rows.size < 2) throw BadBackup("The file has no memories in it")
    val channels = mutableSetOf<Int>()
    val places = mutableSetOf<String>()
    return rows.drop(1).mapIndexed { i, row ->
        fun bad(what: String): Nothing = throw BadBackup("Line ${i + 2}: $what")
        fun value(column: String) = row.getOrElse(at[COLUMNS.indexOf(column)]) { "" }
        val channel = value("channel").takeIf { Regex("\\d{1,3}").matches(it) }?.toInt()
            ?: bad("channel must be 0 to 999")
        if (!channels.add(channel)) bad("channel $channel is there twice")
        if (!Regex("\\d{9}").matches(value("hz")) || !Regex("\\d{1,8}").matches(value("offset_hz"))) {
            bad("bad frequency or offset")
        }
        val place = value("memory").let { if (Regex("[A-Z]\\d").matches(it)) "${it[0]}0${it[1]}" else it }
        if (!Regex("([A-Z]\\d\\d)?").matches(place)) bad("bad bank place")
        if (place.isNotEmpty() && !places.add(place)) bad("$place is there twice")
        if (value("name").length > 16 || !Regex("[ -~]*").matches(value("name"))) bad("bad name")
        val tone = value("tone")
        val number = when (tone) {
            "dtcs" -> value("tone_value").padStart(3, '0').takeIf { it in DTCS } ?: bad("bad DTCS code")
            "tone", "tsql" -> CTCSS.firstOrNull { it.toDouble() == value("tone_value").toDoubleOrNull() }
                ?: bad("bad tone frequency")
            "off", "other" -> ""
            else -> bad("bad tone")
        }
        val known = value("skip") in listOf("off", "skip", "pskip") &&
            value("duplex") in listOf("off", "minus", "plus", "other") && value("mode").isNotEmpty()
        if (!known) bad("bad mode, duplex or skip")
        channel to MemoryFields(
            value("hz").toLong(), value("name").trimEnd(), value("mode"), value("duplex"),
            value("offset_hz").toLong(), tone, number, place, value("skip"),
        )
    }
}

private fun csvRows(text: String): List<List<String>> {
    val rows = mutableListOf(mutableListOf(StringBuilder()))
    var quoted = false
    val source = text.removePrefix("\ufeff").replace("\r\n", "\n").replace('\r', '\n')
    var i = 0
    while (i < source.length) {
        val c = source[i]
        when {
            quoted && c == '"' && source.getOrNull(i + 1) == '"' -> { rows.last().last().append(c); i++ }
            c == '"' -> quoted = !quoted
            quoted -> rows.last().last().append(c)
            c == ',' -> rows.last() += StringBuilder()
            c == '\n' -> rows += mutableListOf(StringBuilder())
            else -> rows.last().last().append(c)
        }
        i++
    }
    return rows.map { row -> row.map { it.toString() } }.filter { row -> row.any { it.isNotEmpty() } }
}
