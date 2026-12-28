package com.ni7o.id5100.data

import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger
import okhttp3.HttpUrl
import okhttp3.mockwebserver.Dispatcher
import okhttp3.mockwebserver.MockResponse
import okhttp3.mockwebserver.MockWebServer
import okhttp3.mockwebserver.RecordedRequest
import okhttp3.mockwebserver.SocketPolicy
import okio.Buffer

/** An AX.25 frame to APRS by way of WIDE1-1 (ships: NOGATE), as hex. */
fun ax25(source: String, info: String): String {
    val calls = listOf("APRS", source, if (source == "AIS") "NOGATE" else "WIDE1-1")
    val header = calls.flatMapIndexed { i, call ->
        val ssid = call.substringAfter('-', "0").toInt()
        call.substringBefore('-').padEnd(6).map { it.code shl 1 } +
            (0x60 or (ssid shl 1) or if (i == calls.lastIndex) 1 else 0)
    }
    return (header + listOf(3, 0xf0) + info.map { it.code }).joinToString("") { "%02x".format(it) }
}

/** The modchip's HTTP side as of d962eff, over a real socket on this computer. */
class FakeBridge : AutoCloseable {
    private data class Heard(val seq: Long, val at: Long, val hex: String)

    private val server = MockWebServer()
    private val frames = CopyOnWriteArrayList<Heard>()
    private val open = AtomicInteger()
    val mostAtOnce = AtomicInteger()
    val requests = CopyOnWriteArrayList<String>()

    @Volatile var uptimeMs = 100_000L
    @Volatile var seq = 0L
    @Volatile var up = true
    @Volatile var statusExtra = """"version":"d962eff","rssi":-50,"ble_subscribed":0,""" +
        """"link":{"radio":{"seen":3,"age_ms":400}},"return_path":{"receipts":2,"age_ms":900},"remote":{"granted":0}"""
    @Volatile var radio: String? = """{"v":1,"ok":1,"remote":0}"""

    /** Closes each connection after the answer, without a word. */
    @Volatile var hangsUp = false
    @Volatile var fakeRadio: FakeRadio? = null
    @Volatile var head: ByteArray? = null
    @Volatile var settingNames: String? = null

    /** Replaces the whole answer to /api/frames. */
    @Volatile var framesOverride: String? = null

    val address: String get() = "127.0.0.1:${server.port}"

    init {
        server.dispatcher = object : Dispatcher() {
            override fun dispatch(request: RecordedRequest): MockResponse {
                mostAtOnce.accumulateAndGet(open.incrementAndGet(), ::maxOf)
                try {
                    return answer(request).also { if (hangsUp) it.socketPolicy = SocketPolicy.DISCONNECT_AT_END }
                } finally {
                    open.decrementAndGet()
                }
            }
        }
        server.start()
    }

    fun hear(hex: String, ageMs: Long = 0) {
        frames += Heard(++seq, uptimeMs - ageMs, hex)
    }

    /** A sequence number that will never be served: a lost frame. */
    fun lose() { seq++ }

    fun restart(uptimeMs: Long = 2_000) {
        frames.clear()
        seq = 0
        this.uptimeMs = uptimeMs
    }

    @Suppress("CyclomaticComplexMethod", "ReturnCount") // one line for each address
    private fun answer(request: RecordedRequest): MockResponse {
        val url = checkNotNull(request.requestUrl)
        requests += request.path.orEmpty()
        if (!up) return MockResponse().setSocketPolicy(SocketPolicy.DISCONNECT_AT_START)
        if (request.method == "POST") return posted(request, url)
        val body = when (url.encodedPath) {
            "/api/status" -> """{"uptime_ms":$uptimeMs,"not_yet_known":[1],$statusExtra}"""
            "/api/frames" -> framesOverride ?: framesSince(url.queryParameter("since")!!.toLong())
            "/api/radio" -> fakeRadio?.answer("status") ?: radio
            "/settings.json" -> settingNames
            "/api/head/fb" -> return when {
                head == null -> MockResponse().setResponseCode(204)
                else -> MockResponse().setHeader("X-Fb", "7").setBody(Buffer().write(head!!))
            }
            "/api/apps" -> return MockResponse().setHeader("X-App-State", "2,1,0,5")
                .setBody(Buffer().write(ByteArray(5_120) { 1 }))
            else -> null
        }
        return if (body == null) MockResponse().setResponseCode(404)
        else MockResponse().setBody(body).setBodyDelay(10, TimeUnit.MILLISECONDS)
    }

    private fun posted(request: RecordedRequest, url: HttpUrl): MockResponse {
        val body = when (url.encodedPath) {
            "/api/radio" -> {
                check(request.getHeader("X-Radio") == "1") { "the bridge refuses this" }
                fakeRadio?.answer(request.body.readUtf8())
            }
            "/api/touch", "/api/key" -> """{"id":9}""".also {
                statusExtra = """"version":"d962eff","remote":{"last_id":9,"last_result":0}"""
            }
            else -> error("this app must not write there")
        }
        return if (body == null) MockResponse().setSocketPolicy(SocketPolicy.DISCONNECT_AFTER_REQUEST)
        else MockResponse().setBody(body)
    }

    private fun framesSince(since: Long) = frames.filter { it.seq > since }
        .joinToString(",", """{"now":$uptimeMs,"seq":$seq,"frames":[""", "]}") {
            """{"s":${it.seq},"t":${it.at},"h":"${it.hex}"}"""
        }

    override fun close() = server.shutdown()
}
