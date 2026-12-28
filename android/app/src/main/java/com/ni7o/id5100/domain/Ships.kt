@file:Suppress("MagicNumber", "MatchingDeclarationName") // digits of a ship's number

package com.ni7o.id5100.domain

/** What MAIN writes about a ship: "051/012NAME Boat at anchor". */
data class Ship(val course: Int?, val knots: Int?, val title: String, val what: String, val doing: String) {
    val line: String
        get() = listOfNotNull(
            what,
            doing.ifEmpty { null },
            if (knots == 0 && doing.isEmpty()) "stopped" else knots?.takeIf { it > 0 }?.let { "$it kn" },
            course?.takeIf { (knots ?: 0) > 0 }?.let { "$it°" },
        ).joinToString(" · ")
    val moving: Boolean get() = (knots ?: 0) > 0 && course != null
}

private val SHIP = Regex(
    "(?:(\\d{3})/(\\d{3}))?(?:(.*) )?(Ship|Boat|AIS base|SAR aircraft|Nav aid)( .*)?",
    RegexOption.DOT_MATCHES_ALL,
)

fun shipFrom(comment: String): Ship {
    val m = SHIP.matchEntire(comment)?.groupValues ?: return Ship(null, null, "", comment, "")
    return Ship(m[1].toIntOrNull()?.takeIf { it > 0 }, m[2].toIntOrNull(), m[3].trim(), m[4], m[5].trim())
}

/** Search and rescue transponder, man overboard, emergency beacon. */
private val DISTRESS_NUMBER = Regex("^97[024]")
private val LOOKUP = Regex("^[2-7]\\d{8}$")

fun inDistress(number: String, ship: Ship) = DISTRESS_NUMBER.containsMatchIn(number) || "DISTRESS" in ship.doing

fun shipLookupUrl(number: String): String? =
    if (LOOKUP.matches(number)) "https://www.marinetraffic.com/en/ais/details/ships/mmsi:$number" else null

private val COUNTRIES = mapOf(
    "US" to "303 338 366 367 368 369", "CA" to "316", "MX" to "345",
    "PA" to "351 352 353 354 355 356 357 370 371 372 373 374", "LR" to "636 637", "MH" to "538", "HK" to "477",
    "CN" to "412 413 414", "TW" to "416", "JP" to "431 432", "KR" to "440 441", "SG" to "563 564 565 566",
    "PH" to "548", "AU" to "503", "BS" to "308 309 311", "BM" to "310", "KY" to "319", "VG" to "378",
    "MT" to "215 229 248 249 256", "CY" to "209 210 212", "GB" to "232 233 234 235", "NO" to "257 258 259",
    "DK" to "219 220", "DE" to "211 218", "NL" to "244 245 246", "GR" to "237 239 240 241", "IT" to "247",
    "FR" to "226 227 228", "PT" to "255 263", "SE" to "265 266", "FI" to "230", "RU" to "273",
).flatMap { (country, numbers) -> numbers.split(" ").map { it to country } }.toMap()

private const val MID_DIGITS = 3
private const val REGIONAL_A = 0x1F1E6

/** The country is in the number; where depends on what the number belongs to. */
fun shipFlag(number: String): String {
    val at = when {
        number.startsWith("111") -> 3
        number.startsWith("00") || number.startsWith("98") || number.startsWith("99") -> 2
        else -> 0
    }
    val country = COUNTRIES[number.drop(at).take(MID_DIGITS)] ?: return ""
    return country.map { String(Character.toChars(REGIONAL_A + (it - 'A'))) }.joinToString("")
}
