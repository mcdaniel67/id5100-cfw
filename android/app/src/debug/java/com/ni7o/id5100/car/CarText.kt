package com.ni7o.id5100.car

import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.HeardStation
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.ui.ago
import com.ni7o.id5100.ui.sidesText

private const val MINUTE_MS = 60_000L

/**
 * One row. The car counts a template as a new step, of which it allows five, unless the row titles stay the
 * same. So [title] never carries anything that changes by itself; [lines], two at most, may.
 */
data class CarRow(val title: String, val lines: List<String>)

fun carConnection(bridge: BridgeSnapshot): String = when (val connection = bridge.connection) {
    Connection.Connecting -> "Connecting…"
    Connection.Online -> if (bridge.overBluetooth) "Connected over Bluetooth" else "Connected over Wi-Fi"
    is Connection.Offline ->
        if (connection.needsPermission) "Allow Bluetooth in the phone app" else "Not connected"
}

/** Whole minutes, so the screen changes no more than once a minute by itself. */
fun carAgo(nowMs: Long, atMs: Long): String = if (nowMs - atMs < MINUTE_MS) "Just now" else ago(nowMs, atMs)

fun statusRows(bridge: BridgeSnapshot, heard: List<HeardStation>, nowMs: Long): List<CarRow> {
    val radio = bridge.radio
    val sides = when {
        bridge.connection != Connection.Online -> listOf("Not known while disconnected")
        radio is RadioState.Live -> sidesText(radio.copy(transmitting = false)).lines()
        else -> listOf(sidesText(radio))
    }
    val transmitting = bridge.connection == Connection.Online && (radio as? RadioState.Live)?.transmitting == true
    return listOf(
        CarRow("Connection", listOfNotNull(carConnection(bridge), "Transmitting".takeIf { transmitting })),
        CarRow("Radio", sides),
        CarRow("Last heard", heard.firstOrNull()?.let { listOf(it.name, heardLine(it, nowMs)) } ?: listOf("Nobody yet")),
    )
}

fun heardLine(station: HeardStation, nowMs: Long): String =
    "${carAgo(nowMs, station.latest.heardAtMs)} · ${station.count}×"
