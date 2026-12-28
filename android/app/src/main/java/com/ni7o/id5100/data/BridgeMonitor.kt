package com.ni7o.id5100.data

import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.di.AppScope
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.FrameCursor
import com.ni7o.id5100.domain.Radio
import com.ni7o.id5100.domain.RadioLink
import com.ni7o.id5100.domain.RadioState
import java.util.concurrent.ConcurrentHashMap
import javax.inject.Inject
import javax.inject.Singleton
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.SharedFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.shareIn
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

fun interface WallClock {
    fun nowMs(): Long
}

data class PollTiming(
    val everyMs: Long = 3_000,
    val slowestRetryMs: Long = 15_000,
    val stopAfterMs: Long = 5_000,
    /** A bridge throws away what is written in the first moments of a Bluetooth subscription. */
    val settleMs: Long = 250,
    /** How long a Bluetooth reply may take; 0.2 s is usual. */
    val replyMs: Long = 3_000,
    /** Between looks at the outcome of an action. */
    val outcomeMs: Long = 80,
)

/**
 * Reads each bridge, over Wi-Fi or Bluetooth, while someone watches it, so nothing runs in the background. All
 * watchers of a radio share one loop, and the loop sends one request at a time: the bridge has little memory
 * to spare.
 */
@Singleton
class BridgeMonitor @Inject constructor(
    private val client: BridgeClient,
    private val repository: RadioRepository,
    private val clock: WallClock,
    private val timing: PollTiming,
    private val bluetooth: BluetoothReader,
    @AppScope private val scope: CoroutineScope,
) {
    private val watched = ConcurrentHashMap<Long, SharedFlow<BridgeSnapshot>>()

    @OptIn(ExperimentalCoroutinesApi::class)
    fun watch(radioId: Long): Flow<BridgeSnapshot> = watched.computeIfAbsent(radioId) {
        repository.radio(radioId).map { it?.link }.distinctUntilChanged()
            .flatMapLatest { link ->
                when (link) {
                    null -> flow { }
                    is RadioLink.Wifi -> poll(radioId, link.address)
                    is RadioLink.Bluetooth -> bluetooth.snapshots(radioId, link.address)
                }
            }
            /* What was true before it stopped must not pass for the present. */
            .shareIn(scope, SharingStarted.WhileSubscribed(timing.stopAfterMs, replayExpirationMillis = 0), replay = 1)
    }

    /** Keeps the radio connected while [block] runs, whatever is on the screen, and waits for it first. */
    suspend fun <T> connected(radioId: Long, block: suspend () -> T): T = coroutineScope {
        val online = CompletableDeferred<Unit>()
        val watching = launch {
            watch(radioId).collect { if (it.connection == Connection.Online) online.complete(Unit) }
        }
        try {
            withTimeoutOrNull(CONNECT_MS) { online.await() } ?: throw BridgeException("Not connected to the radio")
            block()
        } finally {
            watching.cancel()
        }
    }

    /** Every remembered radio, by id. */
    @OptIn(ExperimentalCoroutinesApi::class)
    fun watchAll(): Flow<Map<Long, BridgeSnapshot>> =
        repository.radios.map { all -> all.map(Radio::id).toSet() }.distinctUntilChanged().flatMapLatest { ids ->
            if (ids.isEmpty()) return@flatMapLatest flowOf(emptyMap())
            combine(ids.map { id -> watch(id).map { id to it }.onStart { emit(id to BridgeSnapshot()) } }) {
                it.toMap()
            }
        }

    private fun poll(radioId: Long, address: String): Flow<BridgeSnapshot> = flow {
        var snapshot = BridgeSnapshot()
        var round = 0
        var retryMs = timing.everyMs
        emit(snapshot)
        while (true) {
            try {
                if (round % STATUS_EVERY == 0) snapshot = readStatus(radioId, address, snapshot)
                snapshot = snapshot.copy(missed = snapshot.missed + readFrames(radioId, address))
                    .copy(connection = Connection.Online)
                round++
                retryMs = timing.everyMs
                emit(snapshot)
                delay(timing.everyMs)
            } catch (e: BridgeException) {
                snapshot = snapshot.copy(connection = Connection.Offline(e.message.orEmpty()))
                round = 0 // ask for the status again first
                emit(snapshot)
                delay(retryMs)
                retryMs = (retryMs * 2).coerceAtMost(timing.slowestRetryMs)
            }
        }
    }

    private suspend fun readStatus(radioId: Long, address: String, before: BridgeSnapshot): BridgeSnapshot {
        val status = client.status(address)
        val at = clock.nowMs()
        repository.setVersion(radioId, address, status.version)
        val radio = try {
            client.radio(address, status.remoteGranted)
        } catch (@Suppress("SwallowedException") e: BridgeException) {
            RadioState.Unavailable // optional: packets and status work without it
        }
        return before.copy(status = status, statusAtMs = at, radio = radio)
    }

    /** Returns how many sequence numbers were skipped since the last time. */
    private suspend fun readFrames(radioId: Long, address: String): Long {
        val cursor = repository.cursor(radioId)
        var reply = client.frames(address, cursor?.seq ?: 0)
        var wall = clock.nowMs()
        val continues = cursor != null && !cursor.mayHaveRestarted(reply, wall)
        if (!continues && cursor != null && cursor.seq > 0) {
            reply = client.frames(address, 0)
            wall = clock.nowMs()
        }
        val next = FrameCursor(reply.lastSeq, reply.nowMs, startedAtMs = wall - reply.nowMs)
        repository.store(radioId, address, reply.frames, next, wall)
        return if (continues) (reply.lastSeq - cursor!!.seq - reply.frames.size).coerceAtLeast(0) else 0
    }

    private companion object {
        const val STATUS_EVERY = 4
        const val CONNECT_MS = 10_000L
    }
}
