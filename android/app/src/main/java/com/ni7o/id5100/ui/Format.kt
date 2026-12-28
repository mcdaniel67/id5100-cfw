package com.ni7o.id5100.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.produceState
import com.ni7o.id5100.domain.AprsKind
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.MainLink
import com.ni7o.id5100.domain.RadioLink
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.domain.SideState
import com.ni7o.id5100.domain.mhz
import kotlinx.coroutines.delay

private const val SECOND_MS = 1_000L
private const val MINUTE_S = 60L
private const val HOUR_S = 3_600L
private const val DAY_S = 86_400L

/** Wall time, once a second while shown. */
@Composable
fun rememberNow(): Long {
    val now by produceState(System.currentTimeMillis()) {
        while (true) {
            delay(SECOND_MS)
            value = System.currentTimeMillis()
        }
    }
    return now
}

fun duration(ms: Long): String {
    val s = (ms / SECOND_MS).coerceAtLeast(0)
    return when {
        s < MINUTE_S -> "$s s"
        s < HOUR_S -> "${s / MINUTE_S} min"
        s < DAY_S -> "${s / HOUR_S} h ${s % HOUR_S / MINUTE_S} min"
        else -> "${s / DAY_S} d ${s % DAY_S / HOUR_S} h"
    }
}

fun ago(nowMs: Long, atMs: Long) = "${duration(nowMs - atMs)} ago"

fun linkText(link: RadioLink?): String = when (link) {
    null -> "No address"
    is RadioLink.Wifi -> link.address
    is RadioLink.Bluetooth -> "Bluetooth ${link.address}"
}

fun connectionText(snapshot: BridgeSnapshot, lastContactMs: Long?, nowMs: Long): String =
    when (val connection = snapshot.connection) {
        Connection.Connecting -> "Connecting…"
        Connection.Online -> "Connected"
        is Connection.Offline ->
            connection.reason + (lastContactMs?.let { ". Last contact ${ago(nowMs, it)}" } ?: "")
    }

/** Speaks of the past when the bridge itself cannot be reached. */
fun mainText(snapshot: BridgeSnapshot, nowMs: Long): String {
    val heard = snapshot.mainHeardAtMs?.let { ago(nowMs, it) }
    return when {
        snapshot.overBluetooth && snapshot.connection == Connection.Online ->
            if (snapshot.radio is RadioState.Live) "Live" else "Not reported over Bluetooth"
        snapshot.mainLink == MainLink.Unknown -> "Not known yet"
        snapshot.mainLink == MainLink.NeverHeard -> "Not heard since the bridge started"
        snapshot.connection is Connection.Offline -> "Unknown now, last heard $heard"
        snapshot.mainLink == MainLink.Live -> "Live"
        else -> "Quiet, last heard $heard. Normal while remote control is off."
    }
}

fun sidesText(radio: RadioState): String = when (radio) {
    RadioState.RemoteOff -> "Remote control is off at the radio"
    RadioState.NoReport -> "No report. Remote control is off, or the radio is quiet"
    RadioState.Stale -> "No fresh report from the radio"
    RadioState.Unavailable -> "Not available"
    is RadioState.Live -> listOfNotNull(
        radio.a?.let { sideText('A', it, radio) },
        radio.b?.let { sideText('B', it, radio) },
        "Transmitting".takeIf { radio.transmitting },
    ).joinToString("\n")
}

private fun sideText(letter: Char, side: SideState, radio: RadioState.Live) =
    listOf("$letter  ${mhz(side.hz)}", side.name, if (radio.mainSide?.uppercaseChar() == letter) "MAIN" else "")
        .filter(String::isNotEmpty).joinToString("  ")

fun kindText(kind: AprsKind) = when (kind) {
    AprsKind.Position, AprsKind.MicE -> "Position"
    AprsKind.Object -> "Object"
    AprsKind.Message -> "Message"
    AprsKind.Status -> "Status"
    AprsKind.Weather -> "Weather"
    AprsKind.Telemetry -> "Telemetry"
    AprsKind.Other -> "Other"
}
