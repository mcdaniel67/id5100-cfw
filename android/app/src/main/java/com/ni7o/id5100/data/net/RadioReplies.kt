@file:Suppress("TooManyFunctions") // one for each kind of reply

package com.ni7o.id5100.data.net

import com.ni7o.id5100.domain.KeyBar
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.MemoryFields
import com.ni7o.id5100.domain.MemoryRecord
import com.ni7o.id5100.domain.RadioKey
import com.ni7o.id5100.domain.RadioSetting
import com.ni7o.id5100.domain.RadioStatus
import com.ni7o.id5100.domain.SettingGroup
import com.ni7o.id5100.domain.Side
import com.ni7o.id5100.domain.SideId
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull

/* Replies of the Radio API (radio_api.h). Unknown keys are ignored, missing optional ones are null. */

internal fun parseReply(text: String): JsonObject? = try {
    Json.parseToJsonElement(text) as? JsonObject
} catch (@Suppress("SwallowedException") e: IllegalArgumentException) { // includes SerializationException
    null
}

/** Why the request was not taken, or null when it was. */
internal fun JsonObject.refusal(): String? = if (flag("ok") == true) null else text("error") ?: "no_answer"

/** Replies carry no number, so over Bluetooth a late one is told apart by what it holds. */
internal fun JsonObject.answers(request: String): Boolean = when (val verb = request.substringBefore(' ')) {
    "status" -> flag("ok") == false || containsKey("remote")
    "keys", "memories", "settings" -> flag("ok") == false || containsKey(verb)
    "channel" -> flag("ok") == false || long("channel")?.toString() == request.substringAfter(' ')
    "write", "clear" -> flag("ok") == false || (containsKey("id") && containsKey("edit"))
    else -> flag("ok") == false || (containsKey("id") && !containsKey("remote"))
}

internal fun JsonObject.toStatus(): RadioStatus {
    val last = get("last") as? JsonObject
    val aprs = get("aprs") as? JsonObject
    val edit = get("edit") as? JsonObject
    return RadioStatus(
        remote = flag("remote") == true && (get("a") is JsonObject || get("b") is JsonObject),
        lastId = last?.long("id")?.toInt() ?: 0,
        lastResult = last?.text("result") ?: "none",
        main = SideId.of(text("main")) ?: SideId.A,
        transmitting = flag("tx") == true,
        aprs = if (aprs?.flag("on") == true) SideId.of(aprs.text("side")) else null,
        scanning = (get("scan") as? JsonPrimitive)?.let { scan ->
            if (scan.isString) setOfNotNull(SideId.of(scan.content))
            else if (scan.intOrNull == 1) SideId.entries.toSet() else emptySet()
        },
        a = (get("a") as? JsonObject)?.toSide(),
        b = (get("b") as? JsonObject)?.toSide(),
        editChannel = edit?.long("channel")?.toInt(),
        editState = edit?.text("state"),
    )
}

private fun JsonObject.toSide(): Side? = long("hz")?.let { hz ->
    Side(
        hz = hz,
        mode = text("mode").orEmpty(),
        name = text("name").orEmpty(),
        memory = text("memory").orEmpty(),
        channel = long("channel")?.toInt(),
        busy = flag("busy") == true,
        signal = long("signal_raw")?.toInt() ?: 0,
        power = text("power"),
        duplex = text("duplex"),
        offsetHz = long("offset_hz") ?: 0,
        tone = text("tone"),
        toneHz = number("tone_hz"),
        dtcs = text("dtcs"),
        skip = text("skip"),
        step = text("step"),
        monitor = flag("monitor"),
        oper = text("oper"),
        volume = long("volume")?.toInt(),
        squelch = long("squelch")?.toInt(),
    )
}

internal fun JsonObject.toKeys(): KeyBar = KeyBar(
    text("page").orEmpty(),
    objects("keys").map {
        RadioKey(it.text("label").orEmpty(), it.long("slot")?.toInt() ?: 0, it.flag("press") == true, it.text("why"))
    },
)

internal fun JsonObject.toMemories(): List<MemoryEntry> = objects("memories").mapNotNull {
    val channel = it.long("channel")?.toInt()
    val hz = it.long("hz")
    if (channel == null || hz == null) null
    else MemoryEntry(channel, it.text("memory").orEmpty(), hz, it.text("name").orEmpty())
}

/** Null while the radio is still sending it. */
@Suppress("ReturnCount")
internal fun JsonObject.toRecord(): MemoryRecord? {
    val channel = long("channel")?.toInt()
    val etag = text("etag")
    if (flag("pending") == true || channel == null || etag == null) return null
    if (flag("empty") == true) return MemoryRecord(channel, etag, null)
    val tone = text("tone") ?: "other"
    val fields = MemoryFields(
        hz = long("hz") ?: return null,
        name = text("name").orEmpty().trimEnd(),
        mode = text("mode") ?: "other",
        duplex = text("duplex") ?: "other",
        offsetHz = long("offset_hz") ?: 0,
        tone = tone,
        toneValue = (if (tone == "dtcs") text("dtcs") else number("tone_hz")).orEmpty(),
        memory = text("memory").orEmpty(),
        skip = text("skip") ?: "off",
    )
    return MemoryRecord(channel, etag, fields)
}

/** Where to go on reading; null at the end. */
internal fun JsonObject.next(): Int? = if (get("next") is JsonNull) null else long("next")?.toInt()

internal fun JsonObject.toSettings(): List<Int> =
    (get("settings") as? JsonArray).orEmpty().map { (it as? JsonPrimitive)?.intOrNull ?: 0 }

/** settings.json: `[group, [[id, name, options or a number format, highest value], …]]`. */
internal fun parseSettingNames(text: String): List<SettingGroup> =
    (Json.parseToJsonElement(text) as JsonArray).map { group ->
        val (name, settings) = group as JsonArray
        SettingGroup(
            (name as JsonPrimitive).content,
            (settings as JsonArray).map { row ->
                val cells = row as JsonArray
                RadioSetting(
                    id = (cells[0] as JsonPrimitive).content.toInt(),
                    name = (cells[1] as JsonPrimitive).content,
                    options = (cells[2] as? JsonArray).orEmpty().map { (it as JsonPrimitive).content },
                    format = (cells[2] as? JsonPrimitive)?.content.orEmpty(),
                    highest = (cells.getOrNull(HIGHEST) as? JsonPrimitive)?.intOrNull,
                )
            },
        )
    }

private const val HIGHEST = 3

private fun JsonObject.objects(key: String) = (get(key) as? JsonArray).orEmpty().filterIsInstance<JsonObject>()

/** As written, so 100.0 stays 100.0. */
private fun JsonObject.number(key: String) = (get(key) as? JsonPrimitive)?.takeIf { it !is JsonNull }?.contentOrNull
