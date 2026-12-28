package com.ni7o.id5100.domain

import com.ni7o.id5100.data.ax25
import com.ni7o.id5100.ui.display.lcdColors
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

private const val NOW = 1_700_000_000_000L

class HeardTest {
    private var id = 100L
    private fun packet(source: String, info: String, ageMs: Long) = Packet(id--, id, NOW - ageMs, ax25(source, info))

    @Test
    fun `ships as MAIN writes them`() {
        val moving = shipFrom("051/012BIG BOAT Ship under way")
        assertEquals(Ship(51, 12, "BIG BOAT", "Ship", "under way"), moving)
        assertEquals("Ship · under way · 12 kn · 51°", moving.line)
        assertTrue(moving.moving)
        assertEquals("Ship · moored", shipFrom("051/000Ship moored").line)
        assertEquals("Boat · stopped", shipFrom("051/000Boat").line)
        assertEquals("AIS base", shipFrom("AIS base").line)
        assertEquals("something else", shipFrom("something else").line)
    }

    @Test
    fun `flags, distress and the lookup page`() {
        assertEquals("🇺🇸", shipFlag("366123456"))
        assertEquals("🇺🇸", shipFlag("003669999"))
        assertEquals("🇺🇸", shipFlag("111366123"))
        assertEquals("", shipFlag("999999999"))
        assertTrue(inDistress("970123456", shipFrom("")))
        assertTrue(inDistress("366123456", shipFrom("Ship DISTRESS")))
        assertFalse(inDistress("366970123", shipFrom("Ship moored")))
        assertEquals("https://www.marinetraffic.com/en/ais/details/ships/mmsi:366123456", shipLookupUrl("366123456"))
        assertNull(shipLookupUrl("970123456"))
    }

    @Test
    fun `a station is put together from its packets`() {
        val packets = listOf(
            packet("NI7O-9", ">no position", 1_000),
            packet("NI7O-9", "!4903.60N/07201.75W>third", 60_000),
            packet("KK7ABC", "!4703.50N/12201.75W-", 65_000),
            packet("NI7O-9", "!4903.50N/07201.75W>second", 120_000),
            packet("NI7O-9", "!4903.50N/07201.75W>first", 180_000),
        )
        val (car, house) = summarize(packets, ships = false)
        assertEquals("NI7O-9" to 4, car.name to car.count)
        assertEquals("no position", car.comment)
        assertEquals(NOW - 1_000, car.lastMs)
        assertEquals("the same place counts once, oldest first", 2, car.track.size)
        assertEquals(49.0583, car.track.first().latitude, 0.001)
        assertEquals("🚗" to "🏠", symbolOf(car.position) to symbolOf(house.position))
    }

    @Test
    fun `a ship keeps its name, and shows for an hour unless asked`() {
        val packets = listOf(
            packet("AIS", ")477553000!4734.97N/12220.75Ws051/000Ship moored", 2 * 3_600_000),
            packet("AIS", ")477553000!4734.97N/12220.75Ws051/000BIG BOAT Ship moored", 3 * 3_600_000),
        )
        val ship = summarize(packets, ships = true).single()
        assertEquals("BIG BOAT", ship.title)
        assertFalse(HeardFilter().matches(ship, NOW))
        assertTrue(HeardFilter(hours = 12).matches(ship, NOW))
        assertTrue(HeardFilter(12, "big").matches(ship, NOW))
        assertTrue(HeardFilter(12, "4775").matches(ship, NOW))
        assertFalse(HeardFilter(12, "other").matches(ship, NOW))
    }

    @Test
    fun `menu settings in the radio's words`() {
        fun text(format: String, value: Int, next: Int = 0) =
            RadioSetting(0, "", emptyList(), format, 9).text(listOf(value, next))
        assertEquals(listOf("5", "6"), listOf(text("n", 5), text("n1", 5)))
        assertEquals(listOf("OFF", "0Ah"), listOf(text("off", 0), text("hex", 10)))
        assertEquals(listOf("+9:00", "−7:30"), listOf(text("utc", 540), text("utc", 65_536 - 450)))
        assertEquals("7:05", text("hm", 7, 5))
        assertEquals("? (3)", RadioSetting(0, "", listOf("OFF", "ON"), "", 1).text(listOf(3)))
        assertEquals("?", RadioSetting(4, "", listOf("OFF"), "", null).text(emptyList()))
    }

    @Test
    fun `a frame's bits are eight rows to a byte, top one lowest`() {
        val pixels = ByteArray(5_120)
        pixels[320 + 3] = 0b10 // second row of bytes: x 3, y 9
        val colors = lcdColors(pixels)
        assertEquals(listOf(9 * 320 + 3), colors.indices.filter { colors[it] != colors[0] })
    }
}
