package com.ni7o.id5100.ui

import android.content.Context
import android.content.pm.PackageManager
import androidx.lifecycle.SavedStateHandle
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.R
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.FakeBle
import com.ni7o.id5100.data.FakeBridge
import com.ni7o.id5100.data.PollTiming
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.ax25
import com.ni7o.id5100.data.ble.BleScanner
import com.ni7o.id5100.data.ble.BluetoothBlocked
import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.ble.BLUETOOTH_PERMISSIONS
import com.ni7o.id5100.data.ble.FoundBridge
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.ui.radio.RadioIntent
import com.ni7o.id5100.ui.radio.RadioViewModel
import com.ni7o.id5100.ui.radios.RadiosIntent
import com.ni7o.id5100.ui.radios.RadiosViewModel
import com.ni7o.id5100.ui.station.StationViewModel
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.setMain
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.xmlpull.v1.XmlPullParser

/** What the screens are given, from a typed address to a packet, over real HTTP. */
@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(RobolectricTestRunner::class)
class ViewModelsTest {
    private val context: Context = ApplicationProvider.getApplicationContext()
    private val bridge = FakeBridge()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val db = Room.inMemoryDatabaseBuilder(context, Id5100Db::class.java).build()
    private val repository = RadioRepository(db)
    private val ble = FakeBle()
    private val timing = PollTiming(20, 40, 50, 1)
    private val reader = BluetoothReader(ble, repository, System::currentTimeMillis, timing)
    private val monitor =
        BridgeMonitor(BridgeClient(), repository, System::currentTimeMillis, timing, reader, scope)
    private val found = MutableSharedFlow<List<FoundBridge>>(replay = 1)

    @Before
    fun main() = Dispatchers.setMain(Dispatchers.Default)

    @After
    fun stop() {
        scope.cancel()
        bridge.close()
        db.close()
        Dispatchers.resetMain()
    }

    @Test
    fun `from a typed address to a packet`() = runBlocking {
        bridge.hear(ax25("NI7O-9", ">hello"))
        bridge.hear(ax25("AIS", ")477553000!4734.97N/12220.75Ws051/000Ship moored"))
        withTimeout(10_000) {
            val radios = RadiosViewModel(repository, monitor) { found }
            radios.state.first { !it.loading }
            radios.onIntent(RadiosIntent.Add)
            radios.onIntent(RadiosIntent.SetName("Truck"))
            radios.onIntent(RadiosIntent.SetAddress("not an address"))
            radios.onIntent(RadiosIntent.Save)
            assertEquals("Truck", radios.state.first { it.editor?.error != null }.editor?.name)
            radios.onIntent(RadiosIntent.SetAddress("http://${bridge.address}/"))
            assertNull(radios.state.first { it.editor?.address?.startsWith("http") == true }.editor?.error)
            radios.onIntent(RadiosIntent.Save)
            val online = radios.state.first { s -> s.radios.any { it.bridge.connection == Connection.Online } }
            val card = online.radios.single()
            assertEquals(bridge.address, card.radio.address)

            val radio = RadioViewModel(SavedStateHandle(mapOf("radioId" to card.radio.id)), repository, monitor)
            assertEquals("NI7O-9", radio.state.first { it.heard.isNotEmpty() }.heard.single().name)
            radio.onIntent(RadioIntent.ShowShips(true))
            assertEquals("477553000", radio.state.first { it.ships && it.heard.isNotEmpty() }.heard.single().name)

            val arguments = mapOf("radioId" to card.radio.id, "station" to "NI7O-9", "ship" to false)
            val station = StationViewModel(SavedStateHandle(arguments), repository, monitor)
            assertEquals("hello", station.state.first { it.packets.isNotEmpty() }.packets.single().report?.comment)

            radios.onIntent(RadiosIntent.AskDelete(card.radio))
            radios.onIntent(RadiosIntent.Dismiss)
            assertEquals(1, radios.state.first { it.deleting == null }.radios.size)
            radios.onIntent(RadiosIntent.AskDelete(card.radio))
            radios.onIntent(RadiosIntent.ConfirmDelete)
            assertTrue(radios.state.first { it.radios.isEmpty() }.radios.isEmpty())
        }
    }

    @Test
    fun `from a Bluetooth search to a packet, and over to Wi-Fi`() = runBlocking<Unit> {
        withTimeout(10_000) {
            val radios = RadiosViewModel(repository, monitor) { found }
            radios.onIntent(RadiosIntent.Add)
            radios.onIntent(RadiosIntent.FindBluetooth)
            assertTrue(radios.state.first { it.editor?.search != null }.editor!!.search!!.running)
            val bridges = listOf(FoundBridge("02:00:00:00:00:01", -50), FoundBridge("02:00:00:00:00:02", -80))
            found.emit(bridges)
            radios.state.first { it.editor?.search?.found == bridges }
            radios.onIntent(RadiosIntent.PickBluetooth("02:00:00:00:00:01"))
            assertNull(radios.state.first { it.editor?.bluetooth != null }.editor?.search)
            found.subscriptionCount.first { it == 0 }
            radios.onIntent(RadiosIntent.SetName("Truck"))
            radios.onIntent(RadiosIntent.Save)
            val card = radios.state.first { s -> s.radios.any { it.bridge.connection == Connection.Online } }
                .radios.single()
            assertEquals(listOf("02:00:00:00:00:01"), ble.opened)

            val radio = RadioViewModel(SavedStateHandle(mapOf("radioId" to card.radio.id)), repository, monitor)
            ble.hear(ax25("NI7O-9", ">hello"))
            assertEquals("NI7O-9", radio.state.first { it.heard.isNotEmpty() }.heard.single().name)

            radios.onIntent(RadiosIntent.Edit(card.radio))
            assertEquals("02:00:00:00:00:01", radios.state.first { it.editor != null }.editor?.bluetooth)
            radios.onIntent(RadiosIntent.SetAddress(bridge.address))
            radios.onIntent(RadiosIntent.Save)
            radio.state.first { it.bridge.status != null }
            radio.onIntent(RadioIntent.UseBluetooth(true))
            radio.state.first { it.bridge.overBluetooth && it.bridge.connection == Connection.Online }
        }
    }

    @Test
    fun `a search that cannot start says why`() = runBlocking {
        val scanner = BleScanner { flow { throw BluetoothBlocked("Bluetooth is off on this phone", false) } }
        val radios = RadiosViewModel(repository, monitor, scanner)
        radios.onIntent(RadiosIntent.Add)
        radios.onIntent(RadiosIntent.FindBluetooth)
        val search = withTimeout(5_000) { radios.state.first { it.editor?.search?.error != null } }.editor?.search
        assertEquals("Bluetooth is off on this phone", search?.error)
        assertEquals(false, search?.running)
    }

    /** Robolectric does not report neverForLocation, which is what makes the location permission unnecessary. */
    @Test
    fun `the packaged app may use Bluetooth and does not ask for location`() {
        val info = context.packageManager.getPackageInfo(context.packageName, PackageManager.GET_PERMISSIONS)
        val asked = info.requestedPermissions.orEmpty().toList()
        assertTrue(asked.containsAll(BLUETOOTH_PERMISSIONS.toList()))
        assertTrue(asked.none { "LOCATION" in it })
    }

    /** Android blocks plain HTTP unless the manifest points at a config that allows it. */
    @Test
    fun `the packaged app may use plain HTTP`() {
        val info = context.packageManager.getPackageInfo(context.packageName, PackageManager.GET_PERMISSIONS)
        assertTrue(info.requestedPermissions.orEmpty().contains(android.Manifest.permission.INTERNET))
        val xml = context.resources.getXml(R.xml.network_security_config)
        var allowed = false
        while (xml.next() != XmlPullParser.END_DOCUMENT) {
            if (xml.eventType == XmlPullParser.START_TAG && xml.name == "base-config") {
                allowed = xml.getAttributeBooleanValue(null, "cleartextTrafficPermitted", false)
            }
        }
        assertTrue(allowed)
    }
}
