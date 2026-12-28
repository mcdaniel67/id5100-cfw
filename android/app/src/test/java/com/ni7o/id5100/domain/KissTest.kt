package com.ni7o.id5100.domain

import com.ni7o.id5100.data.kiss
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertThrows
import org.junit.Test

private fun bytes(vararg values: Int) = ByteArray(values.size) { values[it].toByte() }
private fun List<KissFrame>.shown() = map { it.command to it.body.joinToString(" ") { b -> "%02x".format(b) } }

class KissTest {
    private val decoder = KissDecoder()

    @Test
    fun `frames survive escapes and any split`() {
        val body = bytes(0xC0, 1, 0xDB, 0xDC, 0xDD)
        val wire = kiss(0, body) + kiss(6, "{}".encodeToByteArray())
        for (size in 1..wire.size) {
            val pieces = wire.toList().chunked(size).map { it.toByteArray() }
            val expected = listOf(0 to "c0 01 db dc dd", 6 to "7b 7d")
            assertEquals("pieces of $size", expected, KissDecoder().run { pieces.flatMap(::feed) }.shown())
        }
    }

    @Test
    fun `joining in the middle, bad escapes and empty frames lose only themselves`() {
        assertEquals(emptyList<Any>(), decoder.feed(bytes(1, 2, 3, 0xC0, 0xC0, 0, 0xC0)).shown())
        assertEquals(emptyList<Any>(), decoder.feed(bytes(0, 0xDB, 7, 9, 0xC0, 0, 5, 0xDB, 0xC0)).shown())
        assertEquals(listOf(0 to "05"), decoder.feed(bytes(0, 5, 0xC0)).shown())
    }

    @Test
    fun `an endless frame is dropped and the next one read`() {
        assertEquals(emptyList<Any>(), decoder.feed(kiss(0, ByteArray(10_000))).shown())
        assertEquals(listOf(0 to "05"), decoder.feed(kiss(0, bytes(5))).shown())
    }

    /** phone_kiss.h: command 06 and the text, between two FENDs. Command 00 would be a transmission. */
    @Test
    fun `only Radio API requests can be written`() {
        val expected = bytes(0xC0, 0x06, 'k'.code, 'e'.code, 'y'.code, 's'.code, 0xC0)
        assertArrayEquals(expected, KissDecoder.radioRequest("keys"))
        assertEquals(listOf(6), KissDecoder().feed(KissDecoder.radioRequest("dial a -1")).map { it.command })
        for (bad in listOf("", "x".repeat(89), "a\nb", "a\u00c0b", "a\u0000")) {
            assertThrows(IllegalArgumentException::class.java) { KissDecoder.radioRequest(bad) }
        }
    }
}
