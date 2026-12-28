package com.ni7o.id5100.domain

/** GET /api/status, the fields this app uses. Null: this bridge does not report it. */
data class BridgeStatus(
    val uptimeMs: Long,
    val version: String?,
    val rssi: Int?,
    val phoneOnBluetooth: Boolean?,
    /** How long ago MAIN was last heard, by either of its two records; null when not since the bridge started. */
    val mainAgeMs: Long?,
    val remoteGranted: Boolean?,
)

data class RawFrame(val seq: Long, val uptimeMs: Long, val hex: String)

/** GET /api/frames. Times are bridge uptime, an unsigned 32-bit count of milliseconds. */
data class FramesReply(val nowMs: Long, val lastSeq: Long, val frames: List<RawFrame>)

data class SideState(val hz: Long, val mode: String, val name: String)

/** GET /api/radio. The bridge leaves the sides out unless MAIN reported them moments ago. */
sealed interface RadioState {
    data class Live(val a: SideState?, val b: SideState?, val mainSide: Char?, val transmitting: Boolean) : RadioState

    /** Remote control is Off at the radio, so MAIN does not report the sides. */
    data object RemoteOff : RadioState

    /** Remote control is on, but nothing fresh has come from MAIN. */
    data object Stale : RadioState

    /** Over Bluetooth, where remote control Off and a quiet MAIN look the same. */
    data object NoReport : RadioState

    /** Not asked yet, or this bridge did not answer the request. */
    data object Unavailable : RadioState
}

sealed interface Connection {
    data object Connecting : Connection
    data object Online : Connection
    data class Offline(val reason: String, val needsPermission: Boolean = false) : Connection
}

enum class MainLink { Unknown, NeverHeard, Quiet, Live }

/** What is known about one bridge now. When it drops, the last status stays, to be shown as old. */
data class BridgeSnapshot(
    val connection: Connection = Connection.Connecting,
    val status: BridgeStatus? = null,
    val statusAtMs: Long = 0,
    val radio: RadioState = RadioState.Unavailable,
    /** Sequence numbers never seen while connected: lost frames, or ship reports replaced by newer ones. */
    val missed: Long = 0,
    /** Then [status] and [missed] stay empty: the bridge reports neither there. */
    val overBluetooth: Boolean = false,
) {
    val mainHeardAtMs: Long? get() = status?.mainAgeMs?.let { statusAtMs - it }
    val mainLink: MainLink
        get() = when {
            status == null -> MainLink.Unknown
            status.mainAgeMs == null -> MainLink.NeverHeard
            status.mainAgeMs < MAIN_LIVE_MS -> MainLink.Live
            else -> MainLink.Quiet
        }

    companion object {
        /** The web page's limit; MAIN sends its counters every 2 s while the link is awake. */
        const val MAIN_LIVE_MS = 8_000L
    }
}

/** Where the last successful request for frames left off. */
data class FrameCursor(val seq: Long, val uptimeMs: Long, val startedAtMs: Long) {
    /**
     * True when [reply] may come from a later start of the bridge, which counts from 1 again. A phone clock
     * that was set looks the same. That is harmless: reading everything again stores no packet twice.
     */
    fun mayHaveRestarted(reply: FramesReply, wallMs: Long): Boolean =
        reply.lastSeq < seq || reply.nowMs < uptimeMs ||
            kotlin.math.abs(wallMs - reply.nowMs - startedAtMs) > START_TOLERANCE_MS

    companion object {
        const val START_TOLERANCE_MS = 5_000L
        private const val UPTIME_MASK = 0xffff_ffffL

        /** Uptime is 32 bits wide and wraps after 49.7 days. */
        fun ageMs(nowMs: Long, atMs: Long): Long = (nowMs - atMs) and UPTIME_MASK
    }
}
