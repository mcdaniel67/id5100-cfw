@file:SuppressLint("MissingPermission") // usableAdapter() checks; revoking a permission ends the process

package com.ni7o.id5100.data.ble

import android.Manifest
import android.annotation.SuppressLint
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothDevice
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCallback
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import android.bluetooth.BluetoothStatusCodes
import android.bluetooth.le.ScanCallback
import android.bluetooth.le.ScanFilter
import android.bluetooth.le.ScanResult
import android.bluetooth.le.ScanSettings
import android.content.Context
import android.content.pm.PackageManager
import android.os.ParcelUuid
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.KissDecoder
import dagger.hilt.android.qualifiers.ApplicationContext
import java.util.UUID
import javax.inject.Inject
import javax.inject.Singleton
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.channels.SendChannel
import kotlinx.coroutines.channels.awaitClose
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.buffer
import kotlinx.coroutines.flow.callbackFlow
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

/* bridge.c: the phone writes to SINK and is notified on SOURCE. */
internal val SERVICE: UUID = UUID.fromString("00000001-ba2a-46c9-ae49-01b0961f68bb")
internal val SINK: UUID = UUID.fromString("00000002-ba2a-46c9-ae49-01b0961f68bb")
internal val SOURCE: UUID = UUID.fromString("00000003-ba2a-46c9-ae49-01b0961f68bb")
internal val NOTIFY_SWITCH: UUID = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb")

/** What the phone asks for; a reply then fits in two or three notifications instead of sixty. */
private const val MTU = 517
private const val READY_TIMEOUT_MS = 20_000L
private const val WRITE_TIMEOUT_MS = 5_000L
private const val WRITE_TRIES = 20
private const val WRITE_AGAIN_MS = 50L

val BLUETOOTH_PERMISSIONS = arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)

@Suppress("ThrowsCount") // one for each thing that can be in the way
private fun usableAdapter(context: Context): BluetoothAdapter {
    val adapter = context.getSystemService(BluetoothManager::class.java)?.adapter
        ?: throw BluetoothBlocked("This phone has no Bluetooth", needsPermission = false)
    if (BLUETOOTH_PERMISSIONS.any { context.checkSelfPermission(it) != PackageManager.PERMISSION_GRANTED }) {
        throw BluetoothBlocked(
            "This app needs the Nearby devices permission. If Android does not ask, allow it in the app's settings",
            needsPermission = true,
        )
    }
    if (!adapter.isEnabled) throw BluetoothBlocked("Bluetooth is off on this phone", needsPermission = false)
    return adapter
}

@Singleton
class GattTransport @Inject constructor(@ApplicationContext private val context: Context) : BleTransport {
    override fun open(address: String): Flow<BleEvent> = callbackFlow {
        val session = GattSession(channel)
        val gatt = usableAdapter(context)
            /* The ESP32's own address is public, and it uses no other. */
            .getRemoteLeDevice(address, BluetoothDevice.ADDRESS_TYPE_PUBLIC)
            .connectGatt(context, false, session, BluetoothDevice.TRANSPORT_LE)
            ?: throw BridgeException("Android could not start a Bluetooth connection")
        launch {
            withTimeoutOrNull(READY_TIMEOUT_MS) { session.ready.await() }
                ?: close(BridgeException("No answer over Bluetooth"))
        }
        awaitClose {
            gatt.disconnect()
            gatt.close()
        }
    }.buffer(Channel.UNLIMITED) // a dropped notification would spoil the frame around it
}

/** Connect, raise the MTU, find the characteristics, subscribe: each step starts when the one before is done. */
private class GattSession(private val events: SendChannel<BleEvent>) : BluetoothGattCallback() {
    val ready = CompletableDeferred<Unit>()
    private val written = Channel<Int>(Channel.CONFLATED)

    override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
        when {
            newState == BluetoothProfile.STATE_DISCONNECTED ->
                fail(if (ready.isCompleted) "The Bluetooth connection dropped" else "No answer over Bluetooth")
            status != BluetoothGatt.GATT_SUCCESS -> fail("Bluetooth failed (status $status)")
            newState == BluetoothProfile.STATE_CONNECTED -> if (!gatt.requestMtu(MTU)) discover(gatt)
        }
    }

    /** Also when it was refused: the frames then come in smaller pieces. */
    override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
        if (!ready.isCompleted) discover(gatt)
    }

    private fun discover(gatt: BluetoothGatt) {
        if (!gatt.discoverServices()) fail("Bluetooth could not read the bridge's services")
    }

    override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
        val service = gatt.getService(SERVICE)
        val source = service?.getCharacteristic(SOURCE)
        val switch = source?.getDescriptor(NOTIFY_SWITCH)
        if (switch == null || service.getCharacteristic(SINK) == null) {
            return fail("This Bluetooth device is not an ID-5100 bridge")
        }
        val started = gatt.setCharacteristicNotification(source, true) &&
            gatt.writeDescriptor(switch, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == SUCCESS
        if (!started) fail("Bluetooth could not subscribe to the bridge")
    }

    override fun onDescriptorWrite(gatt: BluetoothGatt, descriptor: BluetoothGattDescriptor, status: Int) {
        if (descriptor.uuid != NOTIFY_SWITCH) return
        if (status != BluetoothGatt.GATT_SUCCESS) return fail("The bridge refused the subscription")
        events.trySend(BleEvent.Ready { request -> write(gatt, KissDecoder.radioRequest(request)) })
        ready.complete(Unit)
    }

    /** Android takes one write at a time and says busy until it has reported the one before. */
    private suspend fun write(gatt: BluetoothGatt, bytes: ByteArray) {
        val sink = gatt.getService(SERVICE)?.getCharacteristic(SINK)
        written.tryReceive()
        val start = {
            sink?.let { gatt.writeCharacteristic(it, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) }
        }
        var result = start()
        var tries = 1
        while (result == BluetoothStatusCodes.ERROR_GATT_WRITE_REQUEST_BUSY && tries++ < WRITE_TRIES) {
            delay(WRITE_AGAIN_MS)
            result = start()
        }
        val status = if (result == SUCCESS) withTimeoutOrNull(WRITE_TIMEOUT_MS) { written.receive() } else null
        if (status != BluetoothGatt.GATT_SUCCESS) throw BridgeException("Bluetooth could not send the request")
    }

    override fun onCharacteristicWrite(gatt: BluetoothGatt, characteristic: BluetoothGattCharacteristic, status: Int) {
        written.trySend(status)
    }

    override fun onCharacteristicChanged(
        gatt: BluetoothGatt,
        characteristic: BluetoothGattCharacteristic,
        value: ByteArray,
    ) {
        if (characteristic.uuid == SOURCE) events.trySend(BleEvent.Bytes(value))
    }

    private fun fail(message: String) {
        events.close(BridgeException(message))
    }

    private companion object {
        const val SUCCESS = BluetoothStatusCodes.SUCCESS
    }
}

@Singleton
class AndroidBleScanner @Inject constructor(@ApplicationContext private val context: Context) : BleScanner {
    override fun scan(): Flow<List<FoundBridge>> = callbackFlow {
        val scanner = usableAdapter(context).bluetoothLeScanner
            ?: throw BluetoothBlocked("Bluetooth is off on this phone", needsPermission = false)
        val found = mutableMapOf<String, Int>()
        val callback = object : ScanCallback() {
            override fun onScanResult(callbackType: Int, result: ScanResult) {
                found[result.device.address] = result.rssi
                trySend(found.map { FoundBridge(it.key, it.value) }.sortedByDescending { it.rssi })
            }

            override fun onScanFailed(errorCode: Int) {
                close(BridgeException("Android could not search (error $errorCode). Try again in a minute"))
            }
        }
        val filter = ScanFilter.Builder().setServiceUuid(ParcelUuid(SERVICE)).build()
        val settings = ScanSettings.Builder().setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY).build()
        scanner.startScan(listOf(filter), settings, callback)
        awaitClose { scanner.stopScan(callback) }
    }
}
