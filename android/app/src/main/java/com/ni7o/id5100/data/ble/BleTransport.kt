package com.ni7o.id5100.data.ble

import com.ni7o.id5100.data.net.BridgeException
import kotlinx.coroutines.flow.Flow

sealed interface BleEvent {
    /** Connected and subscribed. [ask] writes one Radio API request and returns when the bridge has it. */
    class Ready(val ask: suspend (String) -> Unit) : BleEvent

    /** The next bytes of the KISS stream; frames may be split or joined. */
    class Bytes(val value: ByteArray) : BleEvent
}

/** Connects while collected. Ends only with a [BridgeException]; reconnecting is up to the collector. */
fun interface BleTransport {
    fun open(address: String): Flow<BleEvent>
}

data class FoundBridge(val address: String, val rssi: Int)

/** Searches while collected and emits everything found so far, strongest first. */
fun interface BleScanner {
    fun scan(): Flow<List<FoundBridge>>
}

/** Something on the phone is in the way, which its owner may fix at any moment. */
class BluetoothBlocked(message: String, val needsPermission: Boolean) : BridgeException(message)
