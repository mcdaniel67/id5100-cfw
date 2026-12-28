package com.ni7o.id5100.domain

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

private const val HEAD = "channel,memory,name,hz,mode,duplex,offset_hz,tone,tone_value,skip"

class MemoriesTest {
    private val fields = MemoryFields(146_960_000, "HILL", "fm", "minus", 600_000, "tone", "103.5", "A73", "off")

    @Test
    fun `requests as radio_api_h reads them`() {
        assertEquals(
            "write 89 12ab 146960000 fm minus 600000 tone 103.5 A73 off HILL",
            writeRequest(89, "12ab", fields),
        )
        val plain = MemoryFields(446_000_000)
        assertEquals("write 0 0000 446000000 fm off 0 off - - off ", writeRequest(0, "0000", plain))
        assertEquals("clear 7 beef", clearRequest(7, "beef"))
        val longest = fields.copy(name = "X".repeat(16), offsetHz = 99_999_999, mode = "am-n", skip = "pskip")
        assertTrue(writeRequest(999, "ffff", longest).length <= 88)
    }

    @Test
    fun `frequencies`() {
        val shown = listOf(146_520_000L, 433_012_500, 145_233_330).map(::mhz)
        assertEquals(listOf("146.520", "433.0125", "145.23333"), shown)
        assertEquals(146_520_000L, typedHz("146.52"))
        assertEquals(600_000L, typedHz(" 0,6 "))
        assertEquals(5_000_000L, typedHz("5"))
        assertNull(typedHz("146.52 MHz"))
        assertNull(typedHz(""))
    }

    @Test
    fun `the review names what changes`() {
        val after = fields.copy(name = "", duplex = "off", tone = "off", toneValue = "", memory = "")
        val changed = differences(fields, after).filter { it.changed }.map { "${it.label}: ${it.now} > ${it.after}" }
        val expected =
            listOf("Name: HILL > —", "Duplex: DUP− 0.600 > Off", "Tone: Tone 103.5 > Off", "Bank: A73 > None")
        assertEquals(expected, changed)
        assertTrue(differences(fields, null).all { it.changed })
    }

    @Test
    fun `what cannot be stored is said`() {
        val others = listOf(MemoryEntry(5, "A73", 1, ""))
        assertNull(problemWith(fields, 5, others))
        assertNotNull(problemWith(fields, 6, others))
        assertNotNull(problemWith(fields.copy(hz = 99_000_000), 5, others))
        assertNotNull(problemWith(fields.copy(offsetHz = -1), 5, others))
        assertNotNull(problemWith(fields.copy(name = "ÉCOLE"), 5, others))
        assertNotNull(problemWith(fields.copy(name = "X".repeat(17)), 5, others))
        assertNull(cannotWrite(fields.copy(mode = "dv"), fields.copy(mode = "dv")))
        assertNotNull(cannotWrite(fields.copy(mode = "dv"), fields))
        assertNotNull(cannotWrite(fields.copy(tone = "other"), null))
        assertNotNull(cannotWrite(fields.copy(duplex = "other"), fields))
    }

    @Test
    fun `search`() {
        val all = listOf(
            MemoryEntry(3, "", 146_520_000, "CALL"), MemoryEntry(1, "B02", 442_000_000, "Hill"),
            MemoryEntry(2, "A73", 145_230_000, "Lake"),
        )
        assertEquals("banks first", listOf(2, 1, 3), findMemories(all, "", null).map { it.channel })
        assertEquals(listOf(1), findMemories(all, "hil", null).map { it.channel })
        assertEquals(listOf(2), findMemories(all, "a7", null).map { it.channel })
        assertEquals(listOf(3), findMemories(all, "146.5", null).map { it.channel })
        assertEquals(listOf(1), findMemories(all, "", 'B').map { it.channel })
    }

    @Test
    fun `a backup reads back the same`() {
        val all = listOf(
            89 to fields.copy(name = "A,\"B\""), 90 to MemoryFields(446_000_000, " lead"),
            91 to fields.copy(tone = "dtcs", toneValue = "023", memory = "B01"),
        )
        val file = writeBackup(all)
        assertTrue(file.startsWith("$HEAD\r\n89,A73,\"A,\"\"B\"\"\",146960000,fm,minus,600000,tone,103.5,off\r\n"))
        assertEquals(all, readBackup(file))
    }

    @Test
    fun `a spreadsheet's changes are understood, and mistakes are named by line`() {
        val touched = "\ufeffskip,$HEAD\nx,5,A7,N,146520000,fm,off,0,dtcs,23,off\n\n".replaceFirst("skip,", "extra,")
        val read = readBackup(touched).single()
        assertEquals(Triple(5, "A07", "023"), Triple(read.first, read.second.memory, read.second.toneValue))
        fun problem(vararg lines: String) =
            assertThrows(BadBackup::class.java) { readBackup((listOf(HEAD) + lines).joinToString("\n")) }.message
        val good = "5,A07,N,146520000,fm,off,0,off,,off"
        assertEquals("Line 3: channel 5 is there twice", problem(good, good))
        assertEquals("Line 3: A07 is there twice", problem(good, good.replaceFirst("5", "6")))
        assertEquals("Line 2: bad frequency or offset", problem(good.replace("146520000", "146.52")))
        assertEquals("Line 2: bad tone frequency", problem(good.replace("off,,off", "tone,99,off")))
        assertEquals("Line 2: bad mode, duplex or skip", problem(good.replace("fm,off", "fm,up")))
        assertEquals("Line 2: channel must be 0 to 999", problem("1000$good"))
        assertEquals("The file has no memories in it", problem())
        val other = assertThrows(BadBackup::class.java) { readBackup("a,b\n1,2") }
        assertEquals("This is not a memory backup", other.message)
    }
}
