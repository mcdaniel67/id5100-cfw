package com.ni7o.id5100.data

import com.ni7o.id5100.data.ble.BleEvent
import com.ni7o.id5100.data.ble.BleTransport
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.KissDecoder
import com.ni7o.id5100.domain.hexToBytes
import java.util.concurrent.CopyOnWriteArrayList
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.emitAll
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.receiveAsFlow

/** A KISS frame as bridge.c sends it. */
fun kiss(command: Int, body: ByteArray): ByteArray {
    val escaped = body.flatMap {
        when (it) {
            0xC0.toByte() -> listOf(0xDB.toByte(), 0xDC.toByte())
            0xDB.toByte() -> listOf(0xDB.toByte(), 0xDD.toByte())
            else -> listOf(it)
        }
    }
    return (listOf(0xC0.toByte(), command.toByte()) + escaped + 0xC0.toByte()).toByteArray()
}

/** The modchip's Bluetooth side: one client, packets as they are heard, and `status`. */
class FakeBle : BleTransport {
    @Volatile private var line: Channel<BleEvent>? = null
    val opened = CopyOnWriteArrayList<String>()
    val connections = AtomicInteger()
    val asked = AtomicInteger()

    /** Answers every request when it is there; else only [status] is. */
    @Volatile var radio: FakeRadio? = null
    private val answering = AtomicBoolean()

    /** Thrown instead of connecting. */
    @Volatile var refusal: BridgeException? = null
    @Volatile var status: String? = """{"v":1,"ok":1,"remote":0,"last":{"id":0,"result":"none"}}"""

    override fun open(address: String): Flow<BleEvent> = flow {
        opened += address
        refusal?.let { throw it }
        check(connections.incrementAndGet() == 1) { "a bridge takes one connection" }
        val events = Channel<BleEvent>(Channel.UNLIMITED)
        line = events
        try {
            events.send(BleEvent.Ready { request ->
                asked.incrementAndGet()
                check(answering.compareAndSet(false, true)) { "one request at a time" }
                KissDecoder.radioRequest(request) // refuses what must not be written
                val reply = radio?.answer(request) ?: status.takeIf { radio == null && request == "status" }
                answering.set(false)
                reply?.let { send(kiss(6, it.encodeToByteArray())) }
            })
            emitAll(events.receiveAsFlow())
        } finally {
            line = null
            connections.decrementAndGet()
        }
    }

    fun hear(hex: String) = send(kiss(0, checkNotNull(hexToBytes(hex))))

    /** In notifications of 20 bytes, as at the smallest MTU. Whole frames, as the bridge's one loop sends them. */
    @Synchronized
    fun send(wire: ByteArray) = wire.toList().chunked(20).forEach {
        checkNotNull(line).trySend(BleEvent.Bytes(it.toByteArray()))
    }

    fun drop() { line?.close(BridgeException("The Bluetooth connection dropped")) }
}
