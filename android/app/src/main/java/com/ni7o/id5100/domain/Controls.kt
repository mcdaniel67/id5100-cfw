@file:Suppress("MagicNumber", "TooManyFunctions") // band edges in Hz and digits; one function for each tile

package com.ni7o.id5100.domain

import java.util.Locale

val CTCSS: List<String> = (
    "67.0 69.3 71.9 74.4 77.0 79.7 82.5 85.4 88.5 91.5 94.8 97.4 100.0 103.5 107.2 110.9 114.8 118.8 123.0 127.3 " +
        "131.8 136.5 141.3 146.2 151.4 156.7 159.8 162.2 165.5 167.9 171.3 173.8 177.3 179.9 183.5 186.2 189.9 " +
        "192.8 196.6 199.5 203.5 206.5 210.7 218.1 225.7 229.1 233.6 241.8 250.3 254.1"
    ).split(" ")
val DTCS: List<String> = (
    "023 025 026 031 032 036 043 047 051 053 054 065 071 072 073 074 114 115 116 122 125 131 132 134 143 145 152 " +
        "155 156 162 165 172 174 205 212 223 225 226 243 244 245 246 251 252 255 261 263 265 266 271 274 306 311 " +
        "315 325 331 332 343 346 351 356 364 365 371 411 412 413 423 431 432 445 446 452 454 455 462 464 465 466 " +
        "503 506 516 523 526 532 546 565 606 612 624 627 631 632 654 662 664 703 712 723 731 732 734 743 754"
    ).split(" ")
private val STEPS = "5 6.25 8.33 10 12.5 15 20 25 30 50 auto".split(" ")

data class Choice(val value: String, val label: String)

/** One setting of a side. It shows only what the radio reports, and [request] is what changing it sends. */
sealed interface Tile {
    val verb: String
    val title: String
    val text: String

    data class Pick(
        override val verb: String,
        override val title: String,
        override val text: String,
        val value: String,
        val choices: List<Choice>,
    ) : Tile

    data class Switch(override val verb: String, override val title: String, val on: Boolean) : Tile {
        override val text get() = if (on) "On" else "Off"
    }

    data class Level(override val verb: String, override val title: String, val value: Int) : Tile {
        override val text get() = value.toString()
    }

    fun request(side: SideId, value: String) = "$verb ${side.letter} $value"
}

const val LEVEL_MAX = 32
private const val AIR_BAND_ENDS = 137_000_000L

/** Settings of [id] in the web page's order. A side that APRS uses has only power, volume and squelch. */
@Suppress("ReturnCount")
fun tiles(status: RadioStatus, id: SideId): List<Tile> {
    val s = status.side(id) ?: return emptyList()
    val aprs = s.mode == "aprs"
    val levels = listOfNotNull(
        s.volume?.let { Tile.Level("volume", "Volume", it) },
        s.squelch?.let { Tile.Level("squelch", "Squelch", it) },
    )
    val power = pick("power", "Power", s.power, "low" to "Low", "mid" to "Mid", "high" to "High")
    if (aprs) return listOfNotNull(power) + levels
    return listOfNotNull(
        pick("mode", "VFO / Mem", s.mode, "vfo" to "VFO", "memory" to "Memory"),
        power,
        duplex(s),
        pick("tone", "Tone", s.tone, "off" to "Off", "tone" to "Tone", "tsql" to "TSQL", "dtcs" to "DTCS"),
        toneValue(s),
        if (s.mode == "memory") {
            pick("skip", "Skip", s.skip, "off" to "Off", "skip" to "Skip", "pskip" to "P-skip")
        } else {
            null
        },
        oper(s),
        s.step?.let { step ->
            val fitting = STEPS.filter { stepFits(it, s.hz) }.map { Choice(it, stepName(it)) }
            Tile.Pick("step", "Step", stepName(step), step, fitting)
        },
        status.scanning?.let { Tile.Switch("scan", "Scan", id in it) },
        s.monitor?.let { Tile.Switch("monitor", "Monitor", it) },
    ) + levels
}

private fun pick(verb: String, title: String, value: String?, vararg options: Pair<String, String>): Tile.Pick? {
    if (value == null) return null
    val choices = options.map { Choice(it.first, it.second) }
    return Tile.Pick(verb, title, choices.firstOrNull { it.value == value }?.label ?: "Other", value, choices)
}

@Suppress("ReturnCount")
private fun duplex(s: Side): Tile.Pick? {
    val tile = pick("duplex", "Duplex", s.duplex, "off" to "Off", "minus" to "Minus", "plus" to "Plus") ?: return null
    if (s.duplex == "off" || s.offsetHz == 0L) return tile
    val sign = if (s.duplex == "minus") "−" else "+"
    return tile.copy(text = sign + "%.3f".format(Locale.ROOT, s.offsetHz / 1e6))
}

@Suppress("ComplexCondition") // each says that there is nothing to choose
private fun toneValue(s: Side): Tile.Pick? {
    val dtcs = s.tone == "dtcs"
    val value = if (dtcs) s.dtcs else s.toneHz
    if (s.oper == null || s.tone == null || s.tone == "off" || value == null) return null
    val choices = (if (dtcs) DTCS else CTCSS).map { Choice("${s.tone} $it", it) }
    return Tile.Pick("tonevalue", if (dtcs) "DTCS code" else "Tone freq", value, "${s.tone} $value", choices)
}

@Suppress("SpreadOperator") // four items
private fun oper(s: Side): Tile.Pick? {
    val all = listOf("fm" to "FM", "fm-n" to "FM-N", "am" to "AM", "am-n" to "AM-N")
    val air = s.hz < AIR_BAND_ENDS
    val fitting = all.filter { it.first.startsWith("am") == air }.toTypedArray()
    val tile = pick("oper", "Mode", s.oper, *fitting) ?: return null
    return if (s.oper == "dv") tile.copy(text = "DV") else tile
}

private fun stepName(step: String) = if (step == "auto") "Auto" else "$step kHz"

/** The radio's own rule. */
private fun stepFits(step: String, hz: Long): Boolean = when {
    hz < AIR_BAND_ENDS -> step in listOf("8.33", "25", "auto")
    step == "8.33" || step == "auto" -> false
    else -> hz < 550_000_000 || step !in listOf("5", "6.25", "15")
}

private val MHZ = Regex("(\\d{3})\\.(\\d{1,6})")
private val MEMORY = Regex("[A-Za-z]\\d{1,2}|\\d{1,3}")

/** "146.52" is a frequency in MHz, "A73" a bank channel, "89" a memory number. Null when it is none of them. */
fun entryRequest(side: SideId, typed: String): String? {
    val text = typed.trim().replace(',', '.')
    MHZ.matchEntire(text)?.let { return "tune ${side.letter} ${it.groupValues[1]}${it.groupValues[2].padEnd(6, '0')}" }
    return if (MEMORY.matches(text)) "memory ${side.letter} ${text.uppercase(Locale.ROOT)}" else null
}

private const val MHZ_DIGITS = 3
private const val FREQUENCY_DIGITS = 9
private const val BANK_DIGITS = 2

/** [typed] after one more digit, as on the radio's keypad: the point comes by itself after the MHz. */
fun keyed(typed: String, digit: Char): String {
    if (typed.firstOrNull()?.isLetter() == true) return if (typed.length > BANK_DIGITS) typed else typed + digit
    return withPoint((typed.filter(Char::isDigit) + digit).take(FREQUENCY_DIGITS))
}

fun unkeyed(typed: String): String {
    if (typed.firstOrNull()?.isLetter() == true) return typed.dropLast(1)
    return withPoint(typed.filter(Char::isDigit).dropLast(1))
}

private fun withPoint(digits: String) =
    if (digits.length > MHZ_DIGITS) "${digits.take(MHZ_DIGITS)}.${digits.drop(MHZ_DIGITS)}" else digits

/** Clicks for one repeat of a held button: faster in VFO the longer it lasts, memories one at a time. */
fun heldStep(mode: String, repeats: Int): Int = when {
    mode != "vfo" || repeats < 5 -> 1
    repeats < 12 -> 5
    else -> 20
}

/** The APRS side's dial, in the radio's order; it wraps round. */
private val APRS_DIAL = listOf(144_390_000L, 144_350_000L, 440_800_000L, 161_975_000L, 162_025_000L)
private val SHIP_CHANNELS = setOf(161_975_000L, 162_025_000L)

fun onShipChannel(side: Side) = side.hz in SHIP_CHANNELS

/** The next click towards a ship channel, or back to APRS. 0: already there. Null: not on the APRS dial. */
fun shipDialStep(hz: Long, toShips: Boolean): Int? {
    val at = APRS_DIAL.indexOf(hz)
    if (at < 0) return null
    val goals = if (toShips) SHIP_CHANNELS.map(APRS_DIAL::indexOf) else listOf(0)
    val up = goals.minOf { (it - at + APRS_DIAL.size) % APRS_DIAL.size }
    val down = goals.minOf { (at - it + APRS_DIAL.size) % APRS_DIAL.size }
    return if (up == 0) 0 else if (up < down) 1 else -1
}
