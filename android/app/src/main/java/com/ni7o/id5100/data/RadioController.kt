package com.ni7o.id5100.data

import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.KeyBar
import com.ni7o.id5100.domain.RadioStatus
import com.ni7o.id5100.domain.whyText
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.channelFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.selects.onTimeout
import kotlinx.coroutines.selects.select

data class ControlState(
    /** Null: not known now. */
    val status: RadioStatus? = null,
    /** Why there is no status. */
    val problem: String? = null,
    val keys: KeyBar? = null,
    /** The code of why there are no [keys]. */
    val keysProblem: String? = null,
    /** Requests waiting or under way. */
    val pending: List<String> = emptyList(),
    val message: String? = null,
) {
    val remote get() = status?.remote == true
}

/**
 * The live side of one radio's controls, as on the web page: it looks at the status a few times a second and
 * sends actions one by one, each only after the outcome of the one before. When one fails, the rest are dropped.
 */
class RadioController(private val api: RadioApi, private val radioId: Long, private val timing: ControlTiming) {
    private val jobs = Channel<String>(MAX_WAITING)
    private val state = MutableStateFlow(ControlState())
    private var keysStale = true
    private var keysUnknown = false
    private var settle = 0
    private var looks = 0
    private var messageLooks = 0
    private var shape = ""

    /** Runs while collected. What was still waiting when it stops is forgotten, never sent later. */
    val states: Flow<ControlState> = channelFlow {
        launch { state.collect { send(it) } }
        try {
            dropWaiting()
            keysStale = true
            while (true) {
                val request = next()
                if (request == null) look() else perform(request)
            }
        } finally {
            dropWaiting()
        }
    }

    fun push(request: String) {
        state.update { it.copy(pending = it.pending + request) }
        if (jobs.trySend(request).isFailure) state.update { it.copy(pending = it.pending.dropLast(1)) }
    }

    @OptIn(ExperimentalCoroutinesApi::class)
    private suspend fun next(): String? = select {
        jobs.onReceive { it }
        onTimeout(if (state.value.remote) timing.lookMs else timing.idleMs) { null }
    }

    private fun dropWaiting() {
        while (jobs.tryReceive().isSuccess) Unit
        state.update { it.copy(pending = emptyList()) }
    }

    private suspend fun look() {
        try {
            show(api.status(radioId))
        } catch (e: BridgeException) {
            state.update { it.copy(status = null, problem = e.message) }
        }
        /* The radio's screen may trail a press, and nothing says when it is back Home: look again later. */
        if (settle > 0 && --settle == 0) keysStale = true
        if (state.value.keysProblem == "not_home" && ++looks % LOOKS_AWAY == 0) keysStale = true
        if (messageLooks > 0 && --messageLooks == 0) state.update { it.copy(message = null) }
        loadKeys()
    }

    private fun show(status: RadioStatus) {
        val now = "${status.main} ${status.side(status.main)?.mode} ${status.scanning}"
        if (now != shape) keysStale = true
        shape = now
        state.update { it.copy(status = status, problem = null) }
    }

    private suspend fun perform(request: String) {
        val key = request == "back" || request.startsWith("press ")
        val why = try {
            api.act(radioId, request, ::show)?.let { code ->
                if (code in KEYS_CHANGED) keysStale = true
                val dialled = request.startsWith("tune ") || request.startsWith("memory ")
                if (code == "refused" && dialled) "The radio has no such frequency or memory" else whyText(code)
            }
        } catch (e: BridgeException) {
            e.message.orEmpty()
        }
        if (key) { // MAIN's bar is not trusted for half a second after a key: a sooner press gets "busy"
            delay(timing.keyMs)
            keysStale = true
            settle = SETTLE_LOOKS
        }
        state.update { it.copy(pending = it.pending.drop(1), message = why) }
        messageLooks = if (why == null) 0 else MESSAGE_LOOKS
        if (why != null) dropWaiting()
        loadKeys()
    }

    private suspend fun loadKeys() {
        if (keysUnknown || !keysStale || !state.value.remote) return
        keysStale = false
        try {
            val keys = api.keys(radioId)
            state.update { it.copy(keys = keys, keysProblem = null) }
        } catch (e: Refused) {
            when (e.code) {
                "bad_request" -> keysUnknown = true // older firmware
                "busy" -> keysStale = true
                else -> state.update { it.copy(keys = null, keysProblem = e.code) }
            }
        } catch (@Suppress("SwallowedException") e: BridgeException) {
            keysStale = true
        }
    }

    private companion object {
        const val MAX_WAITING = 10
        const val SETTLE_LOOKS = 3
        const val LOOKS_AWAY = 5
        const val MESSAGE_LOOKS = 12
        val KEYS_CHANGED = setOf("not_shown", "not_home")
    }
}

data class ControlTiming(val lookMs: Long = 400, val idleMs: Long = 1_500, val keyMs: Long = 500)
