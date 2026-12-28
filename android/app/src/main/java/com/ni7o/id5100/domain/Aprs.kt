// Field positions and scale factors of the APRS 1.0 formats, and one branch for each format
@file:Suppress("MagicNumber", "ReturnCount", "CyclomaticComplexMethod")

package com.ni7o.id5100.domain

import kotlin.math.abs
import kotlin.math.roundToInt

enum class AprsKind { Position, Object, MicE, Message, Status, Weather, Telemetry, Other }

data class AprsPosition(
    val latitude: Double,
    val longitude: Double,
    val symbolTable: Char,
    val symbol: Char,
    val speedKmh: Int? = null,
    val courseDegrees: Int? = null,
)

data class AprsReport(
    /** What Last Heard lists: the station, or the object or item it reported. */
    val name: String,
    val kind: AprsKind,
    val position: AprsPosition?,
    val comment: String,
    /** Who sent it; differs from [name] for objects and items. */
    val sender: String,
)

/** Ship reports: MAIN passes them on as APRS items from AIS with the path NOGATE. */
val Ax25Frame.isShip: Boolean get() = source == "AIS" && path.startsWith("NOGATE")

private data class Found(val position: AprsPosition, val rest: String)

private val THIRD_PARTY = Regex("^\\}([^>]+)>([^,:]+)(?:,[^:]*)?:(.*)$", RegexOption.DOT_MATCHES_ALL)
private val ITEM = Regex("^\\)([^!_]{3,9})[!_]")
private val PLAIN_POSITION =
    Regex("^(\\d{2})([\\d ]{2})\\.([\\d ]{2})([NS])(.)(\\d{3})([\\d ]{2})\\.([\\d ]{2})([EW])(.)")
private val COMPRESSED_TABLE = Regex("[/\\\\A-Za-j]")
private val UNPRINTABLE = Regex("[\\x00-\\x1f\\x7f-\\xff]")

private val WEATHER_START = Regex("""^_\d{8}c\d{3}s\d{3}""")
private val WIND = Regex("""^\d{3}/\d{3}""")
private val TEMPERATURE = Regex("""^(?:b\d{5}|h\d{2}|[grpPLls]\d{3})*t(\d{3}|-\d{2})""")

private fun weatherSummary(kind: AprsKind, info: String, found: Found?): String {
    val fields = when {
        kind == AprsKind.Weather && WEATHER_START.containsMatchIn(info) -> info.drop(17)
        kind == AprsKind.Position && found?.position?.symbol == '_' &&
            WIND.containsMatchIn(found.rest) -> found.rest.drop(7)
        else -> return ""
    }
    val temperature = TEMPERATURE.find(fields)?.groupValues?.get(1)?.toInt()
    return if (temperature == null) "Temperature unavailable · " else "$temperature °F · "
}

/** Follows the bridge's own web page, so that both list the same stations. */
fun decodeAprs(frame: Ax25Frame): AprsReport {
    val info = frame.info
    if (info.startsWith("}")) {
        THIRD_PARTY.find(info)?.destructured?.let { (source, destination, inner) ->
            return decodeAprs(Ax25Frame(source, destination, "", inner))
        }
    }
    var name = frame.source
    var found: Found? = null
    val kind = when (info.firstOrNull()) {
        '!', '=' -> AprsKind.Position.also { found = position(info.drop(1)) }
        '/', '@' -> AprsKind.Position.also { found = position(info.drop(8)) }
        ';' -> AprsKind.Object.also {
            name = info.drop(1).take(9).trim()
            found = position(info.drop(18))
        }
        ')' -> ITEM.find(info)?.let {
            name = it.groupValues[1]
            found = position(info.drop(it.value.length))
            AprsKind.Object
        } ?: AprsKind.Other
        '`', '\'', '\u001c', '\u001d' -> AprsKind.MicE.also { found = micE(frame.destination, info) }
        ':' -> AprsKind.Message
        '>' -> AprsKind.Status
        '_' -> AprsKind.Weather
        'T' -> AprsKind.Telemetry
        else -> AprsKind.Other
    }
    val comment = (found?.rest ?: info.drop(1)).replace(UNPRINTABLE, "").trim()
    return AprsReport(name, kind, found?.position, weatherSummary(kind, info, found) + comment, frame.source)
}

private fun position(s: String): Found? = if (s.firstOrNull() in '0'..'9') plain(s) else compressed(s)

/** `DDMM.mmN/DDDMM.mmW$`; spaces stand for digits left out on purpose. */
private fun plain(s: String): Found? {
    val m = PLAIN_POSITION.find(s)?.groupValues ?: return null
    fun degrees(whole: String, minutes: String, hundredths: String) =
        whole.toInt() + "$minutes.$hundredths".replace(' ', '0').toDouble() / 60
    val latitude = degrees(m[1], m[2], m[3]) * if (m[4] == "S") -1 else 1
    val longitude = degrees(m[6], m[7], m[8]) * if (m[9] == "W") -1 else 1
    return Found(AprsPosition(latitude, longitude, m[5][0], m[10][0]), s.drop(19))
}

/** `/YYYYXXXX$csT`, base 91. */
private fun compressed(s: String): Found? {
    if (s.length < 13 || !COMPRESSED_TABLE.matches(s.take(1))) return null
    fun base91(part: String) = part.fold(0) { value, c -> value * 91 + (c.code - 33) }
    val latitude = 90 - base91(s.substring(1, 5)) / 380926.0
    val longitude = -180 + base91(s.substring(5, 9)) / 190463.0
    if (abs(latitude) > 90 || abs(longitude) > 180) return null
    return Found(AprsPosition(latitude, longitude, s[0], s[9]), s.drop(13))
}

/** Mic-E: latitude and flags in the destination call, the rest in the first information bytes. */
private fun micE(destination: String, info: String): Found? {
    val d = destination.substringBefore('-')
    if (d.length < 6 || info.length < 9) return null
    val digits = d.take(6).map {
        when (it) {
            in '0'..'9' -> it - '0'
            in 'A'..'J' -> it - 'A'
            in 'P'..'Y' -> it - 'P'
            'K', 'L', 'Z' -> 0
            else -> return null
        }
    }
    fun flag(at: Int) = d[at] in 'P'..'Z'
    fun value(at: Int) = info[at].code - 28

    val minutes = digits[2] * 10 + digits[3] + (digits[4] * 10 + digits[5]) / 100.0
    val latitude = (digits[0] * 10 + digits[1] + minutes / 60) * if (flag(3)) 1 else -1
    var degrees = value(1) + if (flag(4)) 100 else 0
    if (degrees in 180..189) degrees -= 80 else if (degrees in 190..199) degrees -= 190
    val lonMinutes = value(2).let { if (it >= 60) it - 60 else it } + value(3) / 100.0
    val longitude = (degrees + lonMinutes / 60) * if (flag(5)) -1 else 1

    var knots = value(4) * 10 + Math.floorDiv(value(5), 10)
    var course = value(5) % 10 * 100 + value(6)
    if (knots >= 800) knots -= 800
    if (course >= 400) course -= 400
    val position = AprsPosition(latitude, longitude, info[8], info[7], (knots * 1.852).roundToInt(), course)
    return Found(position, info.drop(9))
}
