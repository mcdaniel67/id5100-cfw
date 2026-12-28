package com.ni7o.id5100.domain

enum class SideId(val letter: Char) {
    A('a'), B('b');

    companion object {
        fun of(letter: String?): SideId? = entries.firstOrNull { it.letter.toString() == letter }
    }
}

/** One side as `status` reports it. Null: this firmware does not say, or it does not apply now. */
data class Side(
    val hz: Long,
    /** vfo, memory, aprs or other. */
    val mode: String,
    val name: String = "",
    val memory: String = "",
    val channel: Int? = null,
    val busy: Boolean = false,
    /** 0 to 1023, not calibrated. */
    val signal: Int = 0,
    val power: String? = null,
    val duplex: String? = null,
    val offsetHz: Long = 0,
    val tone: String? = null,
    val toneHz: String? = null,
    val dtcs: String? = null,
    val skip: String? = null,
    val step: String? = null,
    val monitor: Boolean? = null,
    val oper: String? = null,
    val volume: Int? = null,
    val squelch: Int? = null,
) {
    /** What a star keeps: a memory by its number, a VFO by its frequency. */
    val favorite: Favorite?
        get() = when {
            mode == "vfo" -> Favorite(null, hz)
            mode == "memory" && channel != null -> Favorite(channel, hz, name, memory)
            else -> null
        }
}

/** The whole reply to `status`. The sides are there only while remote control is on. */
data class RadioStatus(
    val remote: Boolean,
    val lastId: Int = 0,
    val lastResult: String = "none",
    val main: SideId = SideId.A,
    val transmitting: Boolean = false,
    /** The side APRS runs on. */
    val aprs: SideId? = null,
    /** Null when the firmware does not report scanning. */
    val scanning: Set<SideId>? = null,
    val a: Side? = null,
    val b: Side? = null,
    val editChannel: Int? = null,
    val editState: String? = null,
) {
    fun side(id: SideId): Side? = if (id == SideId.A) a else b
    val aprsSide: Side? get() = aprs?.let(::side)
}

data class RadioKey(val label: String, val slot: Int, val press: Boolean, val why: String?)

/** The Home screen's soft-key bar as the radio shows it. */
data class KeyBar(val page: String, val keys: List<RadioKey>)

data class Favorite(val channel: Int?, val hz: Long, val name: String = "", val memory: String = "") {
    fun sameAs(other: Favorite) = other.channel == channel && (channel != null || other.hz == hz)
    fun request(side: SideId) = if (channel == null) "tune ${side.letter} $hz" else "memory ${side.letter} $channel"
}

/** In the web page's words. An unknown code is shown as it is. */
@Suppress("CyclomaticComplexMethod") // a table
fun whyText(code: String): String = when (code) {
    "remote_off" -> "Remote control is off. On the radio: MENU › Modchip › Remote control (press again for Always)"
    "busy" -> "The radio is busy, try again"
    "refused" -> "The radio refused that"
    "not_home" -> "Go to the radio's Home screen first"
    "one_step_only" -> "Memories move one at a time"
    "aprs_side" -> "APRS is using that side"
    "not_shown" -> "That key is no longer on the radio's bar"
    "tx_key" -> "That key can transmit, so this app will not press it"
    "writes_memory" -> "That key overwrites a memory, so this app will not press it"
    "blocked" -> "This app will not press that key"
    "old_firmware" -> "The radio needs a newer firmware for this"
    "changed" -> "It has changed since it was read"
    "not_connected" -> "Not connected to the radio"
    "bad_request" -> "The radio's firmware does not know that request"
    "no_answer" -> "No answer from the radio"
    "no_aprs" -> "Turn APRS on at the radio first"
    "not_moved" -> "The radio did not change channel, try again"
    else -> code
}
