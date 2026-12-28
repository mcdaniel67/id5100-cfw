@file:Suppress("CyclomaticComplexMethod", "ReturnCount", "DestructuringDeclarationWithTooManyEntries")

package com.ni7o.id5100.data

import com.ni7o.id5100.domain.CTCSS
import com.ni7o.id5100.domain.DTCS
import java.util.concurrent.CopyOnWriteArrayList

/**
 * A pretend radio behind the bridge's Radio API, after radio_api.h: one action at a time whose outcome only
 * `status` tells, lists and memories that take several looks to arrive, and edits only of the memory read last.
 */
class FakeRadio {
    class Side(var hz: Long, var mode: String = "vfo", var channel: Int = 0) {
        val set = mutableMapOf(
            "power" to "high", "duplex" to "off", "tone" to "off", "skip" to "off", "step" to "25",
            "monitor" to "off", "oper" to "fm", "volume" to "10", "squelch" to "3", "tonevalue" to "100.0",
        )
    }

    data class Memory(
        val hz: Long,
        val name: String,
        val place: String = "",
        val mode: String = "fm",
        val duplex: String = "off",
        val offset: Long = 0,
        val tone: String = "off",
        val value: String = "",
        val skip: String = "off",
    )

    val requests = CopyOnWriteArrayList<String>()
    @Volatile var remote = true
    @Volatile var main = "a"
    @Volatile var home = true
    @Volatile var aprs: String? = null
    val sides = mapOf("a" to Side(146_520_000), "b" to Side(442_625_000))
    val memories = sortedMapOf<Int, Memory>()
    val settings = MutableList(286) { it % 3 }

    /** By verb, the result code of the next one: `refused` in the status, or an immediate `!busy`. */
    val fail = mutableMapOf<String, String>()

    /** By request, do it but give no answer. */
    @Volatile var swallow: String? = null

    private var id = 0
    private var last = 0 to "none"
    private var waiting: (() -> String)? = null
    private var record: Int? = null
    private var recordLooks = 0
    private var listLooks = 0
    private var edit: Pair<Int, String>? = null

    private fun no(why: String) = """{"v":1,"ok":0,"error":"$why"}"""
    fun etag(channel: Int) = "%04x".format(memories[channel].hashCode() and 0xffff)
    private fun quoted(text: String) = "\"" + text.replace("\\", "\\\\").replace("\"", "\\\"") + "\""

    @Synchronized
    fun answer(request: String): String? {
        requests += request
        val reply = reply(request)
        return if (swallow != null && request.startsWith(swallow!!)) null else reply
    }

    private fun reply(request: String): String {
        val words = request.split(' ')
        if (request == "status") return status()
        if (!remote) return no("remote_off")
        fail[words[0]]?.takeIf { it.startsWith("!") }?.let {
            fail.remove(words[0])
            return no(it.drop(1))
        }
        return when (words[0]) {
            "keys" -> if (!home) no("not_home") else
                """{"v":1,"ok":1,"page":"F-1","keys":[{"label":"SCAN","slot":2,"press":1},""" +
                    """{"label":"MW","slot":3,"press":0,"why":"writes_memory"}]}"""
            "memories" -> list(words[1])
            "settings" -> settingsPage(words[1])
            "channel" -> channel(words[1].toInt())
            "write", "clear" -> write(request, words)
            else -> act(words)
        }
    }

    private fun act(words: List<String>): String {
        if (waiting != null) return no("busy")
        if (words == listOf("main", main)) return """{"v":1,"ok":1,"id":0}"""
        val side = sides[words.getOrNull(1)]
        val always = words[0] in listOf("dial", "main", "power", "volume", "squelch")
        if (side?.mode == "aprs" && !always) return no("aprs_side")
        waiting = {
            fail.remove(words[0]) ?: "applied".also { apply(words, side) }
        }
        return """{"v":1,"ok":1,"id":${++id}}"""
    }

    private fun apply(words: List<String>, side: Side?) {
        when (words[0]) {
            "main" -> main = words[1]
            "back" -> home = true
            "press" -> Unit
            "set" -> settings[words[1].toInt()] = words[2].toInt()
            "tune" -> { side!!.hz = words[2].toLong(); side.mode = "vfo" }
            "mode" -> side!!.mode = words[2]
            "memory" -> {
                val channel = words[2].toIntOrNull() ?: memories.entries.first { it.value.place == words[2] }.key
                side!!.mode = "memory"
                side.channel = channel
                side.hz = memories.getValue(channel).hz
            }
            "dial" -> if (side!!.mode == "aprs") {
                val dial = listOf(144_390_000L, 144_350_000L, 440_800_000L, 161_975_000L, 162_025_000L)
                side.hz = dial[(dial.indexOf(side.hz) + words[2].toInt() + dial.size) % dial.size]
            } else {
                side.hz += 25_000 * words[2].toLong()
            }
            else -> side!!.set[words[0]] = words.drop(2).joinToString(" ")
        }
    }

    private fun status(): String {
        waiting?.let { last = id to it() }
        waiting = null
        val sidesNow = if (!remote) "" else ""","age_ms":90,"main":"$main","tx":0,"scan":0,"aprs":{"on":""" +
            """${if (aprs == null) 0 else 1},"side":"${aprs ?: "a"}","beacon":0},""" +
            sides.entries.joinToString(",") { (name, s) -> """"$name":${side(s)}""" }
        val editNow = edit?.let { ""","edit":{"channel":${it.first},"state":"${it.second}"}""" }.orEmpty()
        edit = edit?.let { it.first to if (it.second == "working") fail.remove("edit") ?: "applied" else it.second }
        return """{"v":1,"ok":1,"remote":${if (remote) 1 else 0},"last":{"id":${last.first},""" +
            """"result":"${last.second}"}$sidesNow$editNow}"""
    }

    private fun side(s: Side): String {
        val m = memories[s.channel].takeIf { s.mode == "memory" }
        val v = s.set
        return """{"hz":${s.hz},"mode":"${s.mode}","name":${quoted(m?.name.orEmpty())},""" +
            """"memory":"${m?.place.orEmpty()}",""" +
            """"channel":${if (m == null) "null" else s.channel},"busy":0,"signal_raw":511,"power":"${v["power"]}",""" +
            """"duplex":"${v["duplex"]}","offset_hz":600000,"tone":"${v["tone"]}","tone_hz":100.0,""" +
            """"skip":"${v["skip"]}",""" +
            """"step":"${v["step"]}","monitor":${if (v["monitor"] == "on") 1 else 0},"oper":"${v["oper"]}",""" +
            """"volume":${v["volume"]},"squelch":${v["squelch"]}}"""
    }

    private fun list(from: String): String {
        if (from == "reload") listLooks = 0
        if (++listLooks < 3) return """{"v":1,"ok":1,"memories":[],"next":0}"""
        val start = from.toIntOrNull() ?: 0
        val page = memories.entries.filter { it.key >= start }.take(2)
        val next = memories.keys.firstOrNull { it > (page.lastOrNull()?.key ?: 999) }
        return """{"v":1,"ok":1,"memories":[""" + page.joinToString(",") { (n, m) ->
            """{"channel":$n,"memory":"${m.place}","hz":${m.hz},"name":${quoted(m.name)}}"""
        } + """],"next":$next}"""
    }

    private fun settingsPage(from: String): String {
        val start = from.toIntOrNull() ?: 0
        val page = settings.drop(start).take(100)
        val next = (start + page.size).takeIf { it < settings.size }
        return """{"v":1,"ok":1,"from":$start,"settings":[${page.joinToString(",")}],"next":$next}"""
    }

    private fun channel(n: Int): String {
        if (record != n) {
            record = n
            recordLooks = 0
        }
        if (recordLooks++ == 0) return """{"v":1,"ok":1,"channel":$n,"pending":1}"""
        val m = memories[n] ?: return """{"v":1,"ok":1,"channel":$n,"etag":"${etag(n)}","empty":1,"memory":""}"""
        val tone = when (m.tone) {
            "tone", "tsql" -> ""","tone_hz":${m.value}"""
            "dtcs" -> ""","dtcs":"${m.value}""""
            else -> ""
        }
        return """{"v":1,"ok":1,"channel":$n,"etag":"${etag(n)}","empty":0,"memory":"${m.place}","hz":${m.hz},""" +
            """"name":${quoted(m.name.padEnd(16))},"mode":"${m.mode}","duplex":"${m.duplex}",""" +
            """"offset_hz":${m.offset},""" +
            """"skip":"${m.skip}","tone":"${m.tone}"$tone}"""
    }

    private fun write(request: String, words: List<String>): String {
        val n = words[1].toInt()
        if (record != n || recordLooks < 2 || words[2] != etag(n)) return no("changed")
        val wanted = if (words[0] == "clear") null else {
            val (hz, mode, duplex, offset, tone) = words.drop(3)
            val (value, place, skip) = words.drop(8)
            val good = hz.length == 9 && (value == "-" || value in CTCSS || value in DTCS)
            if (!good) return no("bad_request")
            val name = request.split(' ', limit = 12)[11]
            Memory(
                hz.toLong(), name, place.replace("-", ""), mode, duplex, offset.toLong(), tone,
                value.replace("-", ""), skip,
            )
        }
        val taken = !wanted?.place.isNullOrEmpty() && memories.any { it.key != n && it.value.place == wanted?.place }
        if (taken || fail["edit"] == "refused") {
            fail["edit"] = "refused"
        } else if (wanted == null) {
            memories.remove(n)
        } else {
            memories[n] = wanted
        }
        edit = n to "working"
        record = null
        return """{"v":1,"ok":1,"id":0,"edit":$n}"""
    }
}
