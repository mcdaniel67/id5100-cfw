package com.ni7o.id5100.domain

import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.double
import kotlinx.serialization.json.int
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** Every synthetic frame must read the same here as on the bridge's own page (tools/make_golden.mjs). */
class AprsGoldenTest {
    private val kinds = mapOf(
        "pos" to AprsKind.Position, "obj" to AprsKind.Object, "mice" to AprsKind.MicE, "msg" to AprsKind.Message,
        "status" to AprsKind.Status, "wx" to AprsKind.Weather, "telem" to AprsKind.Telemetry, "other" to AprsKind.Other,
    )

    @Test
    fun `reads every frame as the web page does`() {
        val text = checkNotNull(javaClass.getResource("/golden_frames.json")).readText()
        val all = Json.parseToJsonElement(text).jsonArray.map { it.jsonObject }
        assertTrue(all.size > 400)
        for (expected in all) {
            val hex = expected.text("hex")
            val frame = checkNotNull(decodeAx25(checkNotNull(hexToBytes(hex)))) { hex }
            val report = decodeAprs(frame)
            assertEquals(expected.text("tnc2"), frame.tnc2)
            assertEquals(hex, expected.text("name"), report.name)
            assertEquals(hex, kinds[expected.text("kind")], report.kind)
            assertEquals(hex, expected.text("via"), report.sender)
            assertEquals(hex, expected.text("comment"), report.comment)
            assertPosition(hex, expected["pos"] as? JsonObject, report.position)
        }
    }

    private fun assertPosition(hex: String, expected: JsonObject?, actual: AprsPosition?) {
        assertEquals(hex, expected == null, actual == null)
        if (expected == null || actual == null) return
        assertEquals(hex, expected.getValue("lat").jsonPrimitive.double, actual.latitude, 1e-9)
        assertEquals(hex, expected.getValue("lon").jsonPrimitive.double, actual.longitude, 1e-9)
        assertEquals(hex, expected.text("sym"), actual.symbol.toString())
        assertEquals(hex, expected.text("table"), actual.symbolTable.toString())
        assertEquals(hex, expected["spd"]?.jsonPrimitive?.int, actual.speedKmh)
        assertEquals(hex, expected["crs"]?.jsonPrimitive?.int, actual.courseDegrees)
    }

    private fun JsonObject.text(key: String) = getValue(key).jsonPrimitive.content
}
