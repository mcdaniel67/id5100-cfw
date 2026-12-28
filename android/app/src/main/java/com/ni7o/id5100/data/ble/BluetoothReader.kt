package com.ni7o.id5100.data.ble

import com.ni7o.id5100.data.PollTiming
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.WallClock
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.data.net.NoReply
import com.ni7o.id5100.data.net.answers
import com.ni7o.id5100.data.net.parseReply
import com.ni7o.id5100.data.net.radioState
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.KissDecoder
import com.ni7o.id5100.domain.KissFrame
import com.ni7o.id5100.domain.RadioState
import java.util.concurrent.ConcurrentHashMap
import javax.inject.Inject
import javax.inject.Singleton
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.channels.ProducerScope
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.channelFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.serialization.json.JsonObject

/**
 * Reads one bridge over Bluetooth while collected, and reconnects. Packets come by themselves, as they are
 * heard: the bridge keeps none back for later and sends no number or time with them.
 */
@Singleton
class BluetoothReader @Inject constructor(
    private val transport: BleTransport,
    private val repository: RadioRepository,
    private val clock: WallClock,
    private val timing: PollTiming,
) {
    private val sessions = ConcurrentHashMap<Long, Session>()

    /** Works only while someone collects [snapshots] of the same radio: this does not connect by itself. */
    suspend fun ask(radioId: Long, request: String): JsonObject =
        (sessions[radioId] ?: throw BridgeException("Not connected over Bluetooth")).ask(request)

    fun snapshots(radioId: Long, address: String): Flow<BridgeSnapshot> = channelFlow {
        var retryMs = timing.everyMs
        send(BridgeSnapshot(overBluetooth = true))
        while (true) {
            val session = Session(radioId, address, this)
            try {
                session.run()
            } catch (e: BridgeException) {
                val blocked = e as? BluetoothBlocked
                if (session.wasOnline || blocked != null) retryMs = timing.everyMs
                send(
                    BridgeSnapshot(
                        Connection.Offline(e.message.orEmpty(), blocked?.needsPermission == true),
                        overBluetooth = true,
                    ),
                )
                delay(retryMs)
                retryMs = (retryMs * 2).coerceAtMost(timing.slowestRetryMs)
            }
        }
    }

    /** One connection. */
    private inner class Session(
        private val radioId: Long,
        private val address: String,
        private val out: ProducerScope<BridgeSnapshot>,
    ) {
        private val decoder = KissDecoder()
        private val replies = Channel<JsonObject>(Channel.UNLIMITED)
        private val turn = Mutex()
        private val settled = CompletableDeferred<Unit>()

        @Volatile private var write: (suspend (String) -> Unit)? = null
        val wasOnline get() = write != null

        suspend fun run() = try {
            coroutineScope {
                transport.open(address).collect { event ->
                    when (event) {
                        is BleEvent.Ready -> {
                            write = event.ask
                            sessions[radioId] = this@Session
                            repository.contact(radioId, clock.nowMs())
                            out.send(BridgeSnapshot(Connection.Online, overBluetooth = true))
                            launch { pollStatus() }
                        }
                        is BleEvent.Bytes -> decoder.feed(event.value).forEach { take(it) }
                    }
                }
            }
        } finally {
            sessions.remove(radioId, this)
            replies.close(BridgeException("The Bluetooth connection dropped"))
            settled.complete(Unit) // whoever waits for it now finds the replies closed
        }

        private suspend fun take(frame: KissFrame) {
            when (frame.command) {
                KissDecoder.DATA -> repository.storeBluetooth(radioId, address, frame.body, clock.nowMs())
                KissDecoder.RADIO -> parseReply(frame.body.decodeToString())?.let { replies.trySend(it) }
            }
        }

        /** A bridge that never answers still delivers packets, so silence does not end the connection. */
        private suspend fun pollStatus() {
            delay(timing.settleMs)
            settled.complete(Unit)
            var unanswered = 0
            while (true) {
                val radio = try {
                    radioState(ask("status"), notLive = RadioState.NoReport).also { unanswered = 0 }
                } catch (@Suppress("SwallowedException") e: NoReply) {
                    if (++unanswered >= MAX_UNANSWERED) RadioState.Unavailable else null
                }
                if (unanswered == 0) repository.contact(radioId, clock.nowMs())
                if (radio != null) out.send(BridgeSnapshot(Connection.Online, radio = radio, overBluetooth = true))
                delay(timing.everyMs)
            }
        }

        /**
         * One request at a time. Once written it is waited for even if the asker has gone, or the next asker
         * would get this one's reply.
         */
        suspend fun ask(request: String): JsonObject = turn.withLock {
            settled.await()
            withContext(NonCancellable) {
                while (replies.tryReceive().isSuccess) Unit // too late for whoever asked
                (write ?: throw BridgeException("Not connected over Bluetooth"))(request)
                withTimeoutOrNull(timing.replyMs) {
                    var reply = replies.receive()
                    while (!reply.answers(request)) reply = replies.receive()
                    reply
                } ?: throw NoReply()
            }
        }
    }

    private companion object {
        const val MAX_UNANSWERED = 3
    }
}
