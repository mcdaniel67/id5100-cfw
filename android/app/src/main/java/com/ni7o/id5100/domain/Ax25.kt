@file:Suppress("MatchingDeclarationName") // the frame and what decodes it

package com.ni7o.id5100.domain

/** One AX.25 UI frame. [info] holds one character per byte (ISO 8859-1), so nothing is lost. */
data class Ax25Frame(
    val source: String,
    val destination: String,
    /** Digipeaters, comma separated; `*` marks the last one that repeated it. */
    val path: String,
    val info: String,
) {
    /** The usual monitor line: `SRC>DST,PATH:info`. */
    val tnc2: String get() = "$source>$destination${if (path.isEmpty()) "" else ",$path"}:$info"
}

private const val ADDRESS_BYTES = 7
private const val CALL_BYTES = 6
private const val MAX_ADDRESSES = 10
private const val CONTROL_AND_PID = 2
private const val HEX_RADIX = 16

/** Null when [hex] is not whole bytes. */
fun hexToBytes(hex: String): ByteArray? {
    val digits = hex.map { Character.digit(it, HEX_RADIX) }
    if (hex.length % 2 != 0 || digits.any { it < 0 }) return null
    return ByteArray(hex.length / 2) { (digits[2 * it] * HEX_RADIX + digits[2 * it + 1]).toByte() }
}

/** Null when the bytes are not a complete frame. The bridge has already checked the FCS and removed it. */
fun decodeAx25(bytes: ByteArray): Ax25Frame? {
    val last = (0 until MAX_ADDRESSES).firstOrNull { n ->
        val end = n * ADDRESS_BYTES + CALL_BYTES
        end < bytes.size && bytes[end].toInt() and 1 != 0
    }
    val infoAt = ((last ?: 0) + 1) * ADDRESS_BYTES + CONTROL_AND_PID
    if (last == null || last < 1 || bytes.size < infoAt) return null

    val calls = (0..last).map { address(bytes, it * ADDRESS_BYTES) }
    val digipeaters = (2..last).toList()
    val repeated = digipeaters.lastOrNull { bytes[it * ADDRESS_BYTES + CALL_BYTES] < 0 }
    return Ax25Frame(
        source = calls[1],
        destination = calls[0],
        path = digipeaters.joinToString(",") { calls[it] + if (it == repeated) "*" else "" },
        info = String(bytes, infoAt, bytes.size - infoAt, Charsets.ISO_8859_1),
    )
}

@Suppress("MagicNumber") // shifted ASCII and the SSID bits, as AX.25 lays them out
private fun address(bytes: ByteArray, at: Int): String {
    val call = (at until at + CALL_BYTES)
        .map { (bytes[it].toInt() and 0xff ushr 1).toChar() }
        .filter { it != ' ' }
        .joinToString("")
    val ssid = bytes[at + CALL_BYTES].toInt() ushr 1 and 15
    return if (ssid == 0) call else "$call-$ssid"
}
