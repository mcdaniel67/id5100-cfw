package com.ni7o.id5100.domain

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class ControlsTest {
    private val vfo = Side(
        146_520_000, "vfo", power = "low", duplex = "minus", offsetHz = 600_000, tone = "tsql", toneHz = "100.0",
        step = "25", monitor = false, oper = "fm", volume = 9, squelch = 2, skip = "off",
    )

    private fun titles(side: Side) = tiles(RadioStatus(true, a = side, scanning = setOf(SideId.A)), SideId.A)
        .associate { it.title to it.text }

    @Test
    fun `tiles show what the radio reports, and only what applies`() {
        val expected = mapOf(
            "VFO / Mem" to "VFO", "Power" to "Low", "Duplex" to "−0.600", "Tone" to "TSQL", "Tone freq" to "100.0",
            "Mode" to "FM", "Step" to "25 kHz", "Scan" to "On", "Monitor" to "Off", "Volume" to "9", "Squelch" to "2",
        )
        assertEquals(expected, titles(vfo))
        assertEquals("Off", titles(vfo.copy(mode = "memory", channel = 3))["Skip"])
        assertEquals(setOf("Power", "Volume", "Squelch"), titles(vfo.copy(mode = "aprs")).keys)
        assertEquals("older firmware", setOf("VFO / Mem", "Scan"), titles(Side(146_520_000, "vfo")).keys)
    }

    @Test
    fun `the band decides modes and steps`() {
        fun values(hz: Long, title: String) = (
            tiles(RadioStatus(true, a = vfo.copy(hz = hz)), SideId.A).first { it.title == title } as Tile.Pick
            ).choices.map { it.value }
        assertEquals(listOf("am", "am-n"), values(121_500_000, "Mode"))
        assertEquals(listOf("8.33", "25", "auto"), values(121_500_000, "Step"))
        assertEquals(listOf("fm", "fm-n"), values(146_520_000, "Mode"))
        assertEquals(listOf("5", "6.25", "10", "12.5", "15", "20", "25", "30", "50"), values(146_520_000, "Step"))
        assertEquals(listOf("10", "12.5", "20", "25", "30", "50"), values(902_000_000, "Step"))
    }

    @Test
    fun `requests carry the side and the value`() {
        val tone = tiles(RadioStatus(true, b = vfo), SideId.B).first { it.verb == "tonevalue" } as Tile.Pick
        assertEquals("tonevalue b tsql 67.0", tone.request(SideId.B, tone.choices.first().value))
        assertEquals(50 to 104, CTCSS.size to DTCS.size)
    }

    @Test
    fun `typed entries`() {
        assertEquals("tune a 146520000", entryRequest(SideId.A, " 146.52 "))
        assertEquals("tune b 433012500", entryRequest(SideId.B, "433,0125"))
        assertEquals("memory b A73", entryRequest(SideId.B, "a73"))
        assertEquals("memory a 89", entryRequest(SideId.A, "89"))
        for (bad in listOf("", "146", "1465", "146.", "14.250", "146.1234567", "AB1", "A100", "a 1")) {
            val request = entryRequest(SideId.A, bad)
            if (bad == "146") assertEquals("memory a 146", request) else assertNull(bad, request)
        }
    }

    @Test
    fun `the keypad puts the point in and takes it out`() {
        fun type(from: String, digits: String) = digits.fold(from, ::keyed)
        assertEquals("146", type("", "146"))
        assertEquals("146.52", type("", "14652"))
        assertEquals("146.520000", type("", "146520000999"))
        assertEquals("146", unkeyed("146.5"))
        assertEquals("", unkeyed(""))
        assertEquals("A73", type("A", "735"))
        assertEquals("", unkeyed("A"))
    }

    @Test
    fun `the way to the ship channels wraps round`() {
        assertEquals(-1, shipDialStep(144_390_000, true))
        assertEquals(1, shipDialStep(440_800_000, true))
        assertEquals(0, shipDialStep(162_025_000, true))
        assertEquals(1, shipDialStep(162_025_000, false))
        assertEquals(-1, shipDialStep(144_350_000, false))
        assertEquals(0, shipDialStep(144_390_000, false))
        assertNull(shipDialStep(146_520_000, true))
    }

    @Test
    fun `holding a button`() {
        assertEquals(listOf(1, 1, 5, 20), listOf(0, 4, 5, 12).map { heldStep("vfo", it) })
        assertEquals(1, heldStep("memory", 50))
    }
}
