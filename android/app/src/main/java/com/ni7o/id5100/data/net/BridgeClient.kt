package com.ni7o.id5100.data.net

import com.ni7o.id5100.domain.BridgeStatus
import com.ni7o.id5100.domain.FramesReply
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.domain.RawFrame
import com.ni7o.id5100.domain.SideState
import com.ni7o.id5100.domain.bridgeUrl
import java.io.IOException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.TimeUnit
import javax.inject.Inject
import javax.inject.Singleton
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.contentOrNull
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.longOrNull
import okhttp3.Call
import okhttp3.Callback
import okhttp3.Headers
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody
import okhttp3.RequestBody.Companion.toRequestBody
import okhttp3.Response
import okio.BufferedSink

/** The bridge could not be reached, or what answered is not one. The message is for the operator. */
open class BridgeException(message: String, cause: Throwable? = null) : Exception(message, cause)

/** The Radio API has the request, or lost it: there was no reply in time. */
class NoReply : BridgeException("No answer from the bridge")

/** 320 × 128 dots as the bridge sends them: eight rows to a byte, the lowest bit on top. */
class LcdFrame(val pixels: ByteArray, val headers: Headers)

/**
 * One request at a time to each bridge, whoever asks. Unknown fields are ignored and missing optional ones are
 * null.
 */
@Suppress("TooManyFunctions", "SpreadOperator") // one for each address of the bridge; queries are tiny
@Singleton
class BridgeClient @Inject constructor() {
    private val http = OkHttpClient.Builder()
        .connectTimeout(CONNECT_TIMEOUT_S, TimeUnit.SECONDS)
        .callTimeout(CALL_TIMEOUT_S, TimeUnit.SECONDS)
        .followRedirects(false)
        .build()
    private val turns = ConcurrentHashMap<String, Mutex>()

    suspend fun status(address: String): BridgeStatus {
        val json = get(address, "api/status")
        val stats = (json["link"] as? JsonObject)?.get("radio") as? JsonObject
        val receipts = json["return_path"] as? JsonObject
        return BridgeStatus(
            uptimeMs = json.long("uptime_ms") ?: throw notABridge(),
            version = json.text("version"),
            rssi = json.long("rssi")?.toInt()?.takeIf { it != 0 },
            phoneOnBluetooth = json.flag("ble_subscribed"),
            /* An age means nothing until its counter has moved. */
            mainAgeMs = listOfNotNull(
                stats?.long("age_ms")?.takeIf { (stats.long("seen") ?: 0) > 0 },
                receipts?.long("age_ms")?.takeIf { (receipts.long("receipts") ?: 0) > 0 },
            ).minOrNull(),
            remoteGranted = (json["remote"] as? JsonObject)?.flag("granted"),
        )
    }

    suspend fun frames(address: String, since: Long): FramesReply {
        val json = get(address, "api/frames", since)
        val list = json["frames"] as? JsonArray
        val now = json.long("now")
        val last = json.long("seq")
        if (list == null || now == null || last == null) throw notABridge()
        return FramesReply(
            nowMs = now,
            lastSeq = last,
            frames = list.filterIsInstance<JsonObject>().mapNotNull { frame ->
                val seq = frame.long("s")
                val at = frame.long("t")
                if (seq == null || at == null) null else RawFrame(seq, at, frame.text("h").orEmpty())
            },
        )
    }

    suspend fun radio(address: String, remoteGranted: Boolean?): RadioState {
        /* The bridge says 0 for Off and for no news alike; its status tells them apart. */
        val notLive = if (remoteGranted == true) RadioState.Stale else RadioState.RemoteOff
        return radioState(get(address, "api/radio"), notLive)
    }

    /**
     * One Radio API request; radio_api.h lists them. An action is sent once: a second `dial` would be a second
     * click. A bridge may have closed the connection of the request before, which shows only on use. OkHttp then
     * sends a question again by itself; an action gets a new connection instead.
     */
    suspend fun ask(address: String, request: String): JsonObject {
        val post = Request.Builder().url(url(address, "api/radio")).header("X-Radio", "1")
        if (request.substringBefore(' ') in QUESTIONS) {
            return json(call(address, post.post(request.toRequestBody(TEXT)).build(), ::readText))
        }
        return json(once(address, post, request))
    }

    private suspend fun once(address: String, request: Request.Builder, body: String): String =
        call(address, request.post(OnceBody(body)).build(), ::readText)

    suspend fun settingNames(address: String): String =
        call(address, Request.Builder().url(url(address, "settings.json")).build(), ::readText)

    /** The radio's own screen, drawn by a renderer elsewhere. Null: nothing newer than [since]. */
    suspend fun head(address: String, since: Long): LcdFrame? =
        call(address, Request.Builder().url(url(address, "api/head/fb", "since" to "$since")).build(), ::readFrame)

    suspend fun tap(address: String, x: Int, y: Int): Int? = act(address, "api/touch", "x" to "$x", "y" to "$y")

    suspend fun key(address: String, key: String): Int? = act(address, "api/key", "k" to key)

    /** The screen of the bridge's companion apps. [state] is what the last frame's X-App-State said. */
    suspend fun app(address: String, state: List<String>, key: Int, x: Int, y: Int): LcdFrame? {
        val place = listOf("a", "c", "d", "n").zip(state)
        val query = place + listOf("k" to "$key", "x" to "$x", "y" to "$y")
        return call(
            address,
            Request.Builder().url(url(address, "api/apps", *query.toTypedArray())).build(),
            ::readFrame,
        )
    }

    /** What became of the last tap or key: its number and result code. */
    suspend fun remoteResult(address: String): Pair<Int, Int>? = (get(address, "api/status")["remote"] as? JsonObject)
        ?.let { remote -> remote.long("last_id")?.let { it.toInt() to (remote.long("last_result")?.toInt() ?: 0) } }

    private suspend fun act(address: String, path: String, vararg query: Pair<String, String>): Int? {
        val post = Request.Builder().url(url(address, path, *query))
        return json(once(address, post, "")).long("id")?.toInt()
    }

    private fun url(address: String, path: String, vararg query: Pair<String, String>) =
        bridgeUrl(address).newBuilder().addPathSegments(path)
            .apply { query.forEach { addQueryParameter(it.first, it.second) } }.build()

    private suspend fun get(address: String, path: String, since: Long? = null): JsonObject {
        val query = if (since == null) emptyArray() else arrayOf("since" to "$since")
        return json(call(address, Request.Builder().url(url(address, path, *query)).build(), ::readText))
    }

    private fun json(body: String): JsonObject = parseReply(body) ?: throw notABridge()

    private suspend fun <T> call(address: String, request: Request, read: (Response) -> T): T =
        turns.computeIfAbsent(address) { Mutex() }.withLock {
            if (request.body?.isOneShot() == true) http.connectionPool.evictAll() // within the turn: none may come back
            http.newCall(request).await(read)
        }

    private companion object {
        const val CONNECT_TIMEOUT_S = 4L
        const val CALL_TIMEOUT_S = 12L
    }
}

/** The reply to `status`, the same over HTTP and Bluetooth. [notLive] is what remote 0 means to the caller. */
internal fun radioState(json: JsonObject, notLive: RadioState): RadioState {
    val a = side(json["a"])
    val b = side(json["b"])
    return when {
        json.flag("remote") == null -> RadioState.Unavailable
        json.flag("remote") == true && (a != null || b != null) ->
            RadioState.Live(a, b, json.text("main")?.firstOrNull(), json.flag("tx") == true)
        else -> notLive
    }
}

private fun side(json: JsonElement?): SideState? = (json as? JsonObject)?.let { side ->
    side.long("hz")?.let { SideState(it, side.text("mode").orEmpty(), side.text("name").orEmpty()) }
}

private const val MAX_BODY_BYTES = 1_000_000L // a full ring is about 120 KB

private fun notABridge(cause: Throwable? = null) =
    BridgeException("Something answered at this address, but not like an ID-5100 bridge", cause)

private val TEXT = "text/plain".toMediaType()

/** These change nothing, so they may be sent again. */
private val QUESTIONS = setOf("status", "keys", "memories", "settings", "channel")

/** Tells OkHttp not to send it again by itself after a broken connection. */
private class OnceBody(private val text: String) : RequestBody() {
    override fun contentType() = TEXT
    override fun contentLength() = text.length.toLong()
    override fun isOneShot() = true
    override fun writeTo(sink: BufferedSink) {
        sink.writeUtf8(text)
    }
}

private suspend fun <T> Call.await(read: (Response) -> T): T = suspendCancellableCoroutine { waiting ->
    waiting.invokeOnCancellation { cancel() }
    enqueue(object : Callback {
        override fun onFailure(call: Call, e: IOException) =
            waiting.resumeWithException(BridgeException("No answer from the bridge", e))

        override fun onResponse(call: Call, response: Response) {
            val result = runCatching { response.use(read) }
            result.fold(waiting::resume) { e ->
                waiting.resumeWithException(
                    e as? BridgeException ?: BridgeException("The connection broke off", e),
                )
            }
        }
    })
}

private fun readText(response: Response): String {
    if (!response.isSuccessful) throw BridgeException("The bridge answered with HTTP ${response.code}")
    val source = requireNotNull(response.body).source()
    if (source.request(MAX_BODY_BYTES + 1)) throw notABridge()
    return source.readUtf8()
}

private const val LCD_BYTES = 5_120
private const val NOTHING_NEW = 204

private fun readFrame(response: Response): LcdFrame? {
    if (response.code == NOTHING_NEW) return null
    if (!response.isSuccessful) throw BridgeException("The bridge answered with HTTP ${response.code}")
    val pixels = requireNotNull(response.body).bytes()
    if (pixels.size != LCD_BYTES) throw notABridge()
    return LcdFrame(pixels, response.headers)
}

private fun JsonObject.primitive(key: String) = get(key) as? JsonPrimitive
internal fun JsonObject.long(key: String) = primitive(key)?.longOrNull
internal fun JsonObject.text(key: String) = primitive(key)?.takeIf { it.isString }?.contentOrNull
internal fun JsonObject.flag(key: String) = primitive(key)?.intOrNull?.let { it != 0 }
