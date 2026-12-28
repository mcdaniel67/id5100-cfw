package com.ni7o.id5100.data.ble

import android.app.Application
import android.bluetooth.BluetoothAdapter
import android.bluetooth.BluetoothGatt
import android.bluetooth.BluetoothGattCharacteristic
import android.bluetooth.BluetoothGattDescriptor
import android.bluetooth.BluetoothGattService
import android.bluetooth.BluetoothManager
import android.bluetooth.BluetoothProfile
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.KissDecoder
import java.util.UUID
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.async
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.catch
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.launchIn
import kotlinx.coroutines.flow.onEach
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf
import org.robolectric.shadows.ShadowBluetoothDevice
import org.robolectric.shadows.ShadowBluetoothGatt

private const val MAC = "02:00:00:00:00:01"

/** The steps of a connection against Robolectric's pretend Bluetooth. A real stack is less polite. */
@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(RobolectricTestRunner::class)
class GattTransportTest {
    private val app: Application = ApplicationProvider.getApplicationContext()
    private val adapter: BluetoothAdapter = app.getSystemService(BluetoothManager::class.java).adapter
    private val scope = CoroutineScope(Dispatchers.Unconfined)
    private val events = mutableListOf<BleEvent>()
    private var failure: Throwable? = null

    @Before
    fun allow() {
        shadowOf(app).grantPermissions(*BLUETOOTH_PERMISSIONS)
        shadowOf(adapter).setEnabled(true)
    }

    @After
    fun stop() = scope.cancel()

    private fun open(): BluetoothGatt {
        GattTransport(app).open(MAC).onEach { events += it }.catch { failure = it }.launchIn(scope)
        val device = shadowOf(adapter.getRemoteDevice(MAC))
        return (device as ShadowBluetoothDevice).bluetoothGatts.last()
    }

    private fun bridgeService(id: UUID = SERVICE) = BluetoothGattService(id, 0).apply {
        addCharacteristic(BluetoothGattCharacteristic(SINK, BluetoothGattCharacteristic.PROPERTY_WRITE, 0))
        val source = BluetoothGattCharacteristic(SOURCE, BluetoothGattCharacteristic.PROPERTY_NOTIFY, 0)
        source.addDescriptor(BluetoothGattDescriptor(NOTIFY_SWITCH, BluetoothGattDescriptor.PERMISSION_WRITE))
        addCharacteristic(source)
    }

    private fun BluetoothGatt.shadow(): ShadowBluetoothGatt = shadowOf(this)

    private fun connect(service: BluetoothGattService = bridgeService()): BluetoothGatt = open().also { gatt ->
        val shadow = gatt.shadow()
        shadow.addDiscoverableService(service)
        service.getCharacteristic(SOURCE)?.let(shadow::allowCharacteristicNotification)
        shadow.gattCallback.onConnectionStateChange(gatt, BluetoothGatt.GATT_SUCCESS, BluetoothProfile.STATE_CONNECTED)
    }

    @Test
    fun `connects, subscribes, asks and listens`() {
        val gatt = connect()
        val ready = events.single() as BleEvent.Ready
        val asking = scope.async { ready.ask("status") }
        assertArrayEquals(KissDecoder.radioRequest("status"), gatt.shadow().latestWrittenBytes)
        val sink = gatt.getService(SERVICE).getCharacteristic(SINK)
        gatt.shadow().gattCallback.onCharacteristicWrite(gatt, sink, BluetoothGatt.GATT_SUCCESS)
        assertTrue("returns when the bridge has it", asking.isCompleted)
        assertEquals(null, asking.getCompletionExceptionOrNull())
        val source = gatt.getService(SERVICE).getCharacteristic(SOURCE)
        gatt.shadow().gattCallback.onCharacteristicChanged(gatt, source, byteArrayOf(1, 2))
        assertArrayEquals(byteArrayOf(1, 2), (events.last() as BleEvent.Bytes).value)

        val lost = BluetoothProfile.STATE_DISCONNECTED
        gatt.shadow().gattCallback.onConnectionStateChange(gatt, 8, lost)
        assertEquals("The Bluetooth connection dropped", failure?.message)
        assertTrue("released", gatt.shadow().isClosed)
    }

    @Test
    fun `some other device is refused`() {
        connect(bridgeService(UUID(1, 2)))
        assertEquals("This Bluetooth device is not an ID-5100 bridge", failure?.message)
        assertEquals(emptyList<BleEvent>(), events)
    }

    @Test
    fun `what the phone lacks is said`() = runBlocking {
        shadowOf(adapter).setEnabled(false)
        assertEquals("Bluetooth is off on this phone", blocked { GattTransport(app).open(MAC).first() }.message)
        shadowOf(app).denyPermissions(*BLUETOOTH_PERMISSIONS)
        assertTrue(blocked { GattTransport(app).open(MAC).first() }.needsPermission)
        assertTrue(blocked { AndroidBleScanner(app).scan().first() }.needsPermission)
    }

    private suspend fun blocked(action: suspend () -> Unit): BluetoothBlocked = try {
        action()
        throw AssertionError("not refused")
    } catch (e: BridgeException) {
        e as BluetoothBlocked
    }
}
