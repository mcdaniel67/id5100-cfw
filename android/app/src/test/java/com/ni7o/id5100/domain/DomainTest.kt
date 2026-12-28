package com.ni7o.id5100.domain

import com.ni7o.id5100.data.ax25
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DomainTest {
    @Test
    fun `broken frames are refused at every length`() {
        val whole = checkNotNull(hexToBytes(ax25("NI7O-9", ">hello")))
        val header = 3 * 7 + 2
        for (n in 0 until header) assertNull("$n bytes", decodeAx25(whole.copyOf(n)))
        assertNotNull(decodeAx25(whole.copyOf(header)))
        assertNull("no end of address", decodeAx25(ByteArray(200)))
        assertNull("one address only", decodeAx25(ByteArray(40) { 1 }))
        assertNull(hexToBytes("abc"))
        assertNull(hexToBytes("zz"))
    }

    @Test
    fun `addresses are normalized or refused`() {
        val good = mapOf(
            " 192.168.1.55 " to "192.168.1.55", "http://192.168.1.55/" to "192.168.1.55",
            "ID5100.local" to "id5100.local", "10.0.2.2:8100" to "10.0.2.2:8100", "host:80" to "host",
            "[fe80::1]:81" to "[fe80::1]:81",
        )
        for ((typed, expected) in good) assertEquals(expected, bridgeAddress(typed))
        val bad = listOf(
            "", "  ", "https://host", "host/path", "a b", "me:pw@host", "host?x=1", "host:99999", "ftp://host",
        )
        for (typed in bad) assertNull(typed, bridgeAddress(typed))
        assertEquals("http://10.0.2.2:8100/", bridgeUrl("10.0.2.2:8100").toString())
    }

    @Test
    fun `a restart shows in the sequence, the uptime or the start time`() {
        val cursor = FrameCursor(seq = 100, uptimeMs = 60_000, startedAtMs = 1_000_000)
        fun reply(now: Long, seq: Long) = FramesReply(now, seq, emptyList())
        assertFalse(cursor.mayHaveRestarted(reply(63_000, 100), 1_063_400))
        assertTrue("lower sequence", cursor.mayHaveRestarted(reply(63_000, 99), 1_063_000))
        assertTrue("lower uptime", cursor.mayHaveRestarted(reply(59_000, 100), 1_059_000))
        assertTrue("later start", cursor.mayHaveRestarted(reply(63_000, 100), 1_163_000))
    }

    @Test
    fun `an age survives the uptime counter wrapping`() {
        assertEquals(1_500, FrameCursor.ageMs(nowMs = 2_000, atMs = 500))
        assertEquals(1_500, FrameCursor.ageMs(nowMs = 500, atMs = 0x1_0000_0000L - 1_000))
    }
}
