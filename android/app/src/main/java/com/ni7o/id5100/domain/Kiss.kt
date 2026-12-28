package com.ni7o.id5100.domain

/** One KISS frame, escapes undone. */
class KissFrame(val command: Int, val body: ByteArray)

/** Finds KISS frames in bytes that arrive in pieces of any size. One per connection: nothing carries over. */
class KissDecoder {
    private val buffer = ByteArray(MAX_FRAME)
    private var size = 0
    private var inFrame = false
    private var escaped = false
    private var broken = false

    fun feed(bytes: ByteArray): List<KissFrame> = bytes.toList().mapNotNull(::take)

    private fun take(byte: Byte): KissFrame? {
        if (byte == FEND) return finish()
        when {
            !inFrame || broken -> Unit
            escaped -> {
                escaped = false
                when (byte) {
                    TFEND -> append(FEND)
                    TFESC -> append(FESC)
                    else -> broken = true
                }
            }
            byte == FESC -> escaped = true
            else -> append(byte)
        }
        return null
    }

    private fun append(byte: Byte) {
        if (size == MAX_FRAME) broken = true else buffer[size++] = byte
    }

    private fun finish(): KissFrame? {
        val whole = inFrame && !broken && !escaped && size > 1
        val frame = if (whole) KissFrame(buffer[0].toInt() and BYTE, buffer.copyOfRange(1, size)) else null
        inFrame = true
        size = 0
        escaped = false
        broken = false
        return frame
    }

    companion object {
        /** An AX.25 frame the radio received. Written to the bridge, it would go on the air. */
        const val DATA = 0

        /** The bridge's Radio API: a text request, a JSON reply. */
        const val RADIO = 6

        private const val FEND = 0xC0.toByte()
        private const val FESC = 0xDB.toByte()
        private const val TFEND = 0xDC.toByte()
        private const val TFESC = 0xDD.toByte()
        private const val BYTE = 0xff
        private const val MAX_FRAME = 4_096 // a Radio API reply is at most 1,200 bytes

        private const val MAX_REQUEST = 88 // RADIO_REQ_MAX

        /**
         * Everything this app writes over Bluetooth goes through here. The command is always [RADIO], never
         * [DATA], so no frame for the air can be made. Printable ASCII needs no escapes.
         */
        fun radioRequest(text: String): ByteArray {
            require(text.length in 1..MAX_REQUEST && text.all { it in ' '..'~' }) { "not a Radio API request" }
            return byteArrayOf(FEND, RADIO.toByte()) + text.encodeToByteArray() + FEND
        }
    }
}
