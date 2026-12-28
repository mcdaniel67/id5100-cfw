package com.ni7o.id5100.domain

data class Point(val latitude: Double, val longitude: Double)

/** A station or ship put together from all its packets that are kept. */
data class Heard(
    val name: String,
    val count: Int,
    val lastMs: Long,
    val sender: String,
    val comment: String,
    val position: AprsPosition?,
    /** Where it has been, oldest first. */
    val track: List<Point>,
    val ship: Ship?,
) {
    val title: String get() = ship?.title?.ifEmpty { null } ?: name
}

data class HeardFilter(val hours: Int? = null, val text: String = "")

private const val TRACK_POINTS = 60
private const val HOUR_MS = 3_600_000L

/** [packets] newest first; so is the result. The latest word on each thing wins, as on the web page. */
fun summarize(packets: List<Packet>, ships: Boolean): List<Heard> =
    packets.filter { it.report != null }.groupBy { it.report!!.name }.map { (name, all) ->
        val latest = all.first()
        val positions = all.mapNotNull { it.report?.position }
        val track = positions.map { Point(it.latitude, it.longitude) }
            .fold(mutableListOf<Point>()) { kept, p -> kept.apply { if (lastOrNull() != p) add(p) } }
        val comment = all.firstNotNullOfOrNull { it.report?.comment?.ifEmpty { null } }.orEmpty()
        /* Not every report carries the name. */
        val ship = if (ships) {
            val now = shipFrom(latest.report!!.comment)
            now.takeIf { it.title.isNotEmpty() } ?: now.copy(
                title = all.firstNotNullOfOrNull { p -> shipFrom(p.report!!.comment).title.ifEmpty { null } }.orEmpty(),
            )
        } else {
            null
        }
        Heard(
            name, all.size, latest.heardAtMs, latest.report!!.sender, comment, positions.firstOrNull(),
            track.take(TRACK_POINTS).reversed(), ship,
        )
    }

/** Ships move on, so they show the last hour unless the filter says more. */
fun HeardFilter.sinceMs(nowMs: Long, ships: Boolean): Long =
    (hours ?: if (ships) 1 else null)?.let { nowMs - it * HOUR_MS } ?: 0

fun HeardFilter.matches(heard: Heard, nowMs: Long): Boolean = heard.lastMs >= sinceMs(nowMs, heard.ship != null) &&
    listOf(heard.name, heard.title, heard.ship?.line ?: heard.sender).any { it.contains(text.trim(), true) }

private val SYMBOLS = mapOf(
    '>' to "🚗", 'k' to "🛻", 'u' to "🚚", 'v' to "🚐", 'j' to "🚙", '<' to "🏍️", 'b' to "🚲",
    '[' to "🚶", '-' to "🏠",
    '#' to "📡", '&' to "📶", 'r' to "📡", '_' to "🌦️", 'Y' to "⛵", 's' to "🚤", '\'' to "✈️",
    '^' to "✈️", 'O' to "🎈",
    'f' to "🚒", 'a' to "🚑", 'P' to "🚓", 'y' to "📡", 'n' to "📍", '/' to "🔴", 'R' to "🚌", '=' to "🚆", 'X' to "🚁",
)

fun symbolOf(position: AprsPosition?): String = position?.let { SYMBOLS[it.symbol] } ?: "📍"
