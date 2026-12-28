package com.ni7o.id5100.domain

/**
 * One remembered radio, meaning the bridge wired to it. [id] is this phone's own: bridges do not report an
 * identity yet, and an address can move to another one.
 */
data class Radio(
    val id: Long,
    val name: String,
    /** Normalized by [bridgeAddress]. Null when the radio is only known over Bluetooth. */
    val address: String?,
    val lastContactMs: Long?,
    val lastVersion: String?,
    /** The bridge's Bluetooth address, if it was found that way. */
    val bluetooth: String? = null,
    /** Which one to use when both are known. */
    val preferBluetooth: Boolean = false,
) {
    val link: RadioLink?
        get() = when {
            bluetooth != null && (preferBluetooth || address == null) -> RadioLink.Bluetooth(bluetooth)
            else -> address?.let(RadioLink::Wifi)
        }
}

/** How a radio is read. One at a time, so no packet arrives twice. */
sealed interface RadioLink {
    data class Wifi(val address: String) : RadioLink
    data class Bluetooth(val address: String) : RadioLink
}

/** One frame as heard, decoded when it can be. */
data class Packet(
    val id: Long,
    val seq: Long,
    val heardAtMs: Long,
    val hex: String,
) {
    val frame: Ax25Frame? = hexToBytes(hex)?.let(::decodeAx25)
    val report: AprsReport? = frame?.let(::decodeAprs)
}

data class HeardStation(val name: String, val count: Int, val latest: Packet)
