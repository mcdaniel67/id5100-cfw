package com.ni7o.id5100.car

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Looper
import androidx.car.app.model.ItemList
import androidx.car.app.model.ListTemplate
import androidx.car.app.model.Pane
import androidx.car.app.model.PaneTemplate
import androidx.car.app.model.Row
import androidx.car.app.model.Template
import androidx.car.app.testing.ScreenController
import androidx.car.app.testing.TestCarContext
import androidx.car.app.testing.TestScreenManager
import androidx.lifecycle.Lifecycle
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.FakeBle
import com.ni7o.id5100.data.PollTiming
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.SaveResult
import com.ni7o.id5100.data.ax25
import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.Radio
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.domain.SideState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.Shadows.shadowOf

/** The car screens against the library's own test host, which checks each template as a car would. */
@RunWith(RobolectricTestRunner::class)
class CarScreensTest {
    private val context: Context = ApplicationProvider.getApplicationContext()
    private val car = TestCarContext.createCarContext(context)
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val db = Room.inMemoryDatabaseBuilder(context, Id5100Db::class.java).build()
    private val repository = RadioRepository(db)
    private val ble = FakeBle()
    private val wall = 1_700_000_000_000L
    private val timing = PollTiming(20, 40, 50, 1)
    private val reader = BluetoothReader(ble, repository, { wall }, timing)
    private val monitor = BridgeMonitor(BridgeClient(), repository, { wall }, timing, reader, scope)
    private val data = CarData(repository, monitor) { wall }

    @After
    fun stop() {
        scope.cancel()
        db.close()
    }

    private fun add(name: String, mac: String): Radio = runBlocking {
        repository.radio((repository.save(null, name, "", mac) as SaveResult.Saved).id).first()!!
    }

    private fun until(what: String, condition: () -> Boolean) {
        val end = System.nanoTime() + 5_000_000_000
        while (!condition()) {
            if (System.nanoTime() > end) throw AssertionError("never: $what")
            shadowOf(Looper.getMainLooper()).idle()
            Thread.sleep(5)
        }
    }

    private fun start(screen: LiveScreen<*>) =
        ScreenController(screen).moveToState(Lifecycle.State.RESUMED)

    private fun ItemList?.rows() = this?.items.orEmpty().map { it as Row }
    private fun Pane.lines() = rows.map { row -> "${row.title}: " + row.texts.joinToString(" / ") }
    private fun list(template: Template) = (template as ListTemplate).singleList
    private fun pane(screen: RadioCarScreen) = (screen.onGetTemplate() as PaneTemplate).pane

    @Test
    fun `the status pane follows the radio without a new step`() {
        val truck = add("Truck", "02:00:00:00:00:01")
        val screen = RadioCarScreen(car, data, truck)
        assertTrue(pane(screen).isLoading)
        start(screen)
        until("connected") { pane(screen).lines().firstOrNull() == "Connection: Connected over Bluetooth" }
        val titles = pane(screen).rows.map { "${it.title}" }
        assertEquals("Last heard: Nobody yet", pane(screen).lines().last())
        ble.status = """{"remote":1,"main":"a","tx":0,"a":{"hz":146520000},"b":{"hz":144390000,"name":"N AMERICA"}}"""
        ble.hear(ax25("NI7O-9", ">hello"))
        until("both") {
            pane(screen).lines().drop(1) ==
                listOf("Radio: A  146.520  MAIN / B  144.390  N AMERICA", "Last heard: NI7O-9 / Just now · 1×")
        }
        assertEquals("changed titles would cost a step", titles, pane(screen).rows.map { "${it.title}" })
        assertEquals(1, pane(screen).actions.size)
    }

    @Test
    fun `the last heard list keeps its stations while it is open`() {
        val truck = add("Truck", "02:00:00:00:00:01")
        runBlocking {
            repeat(8) {
                val frame = ax25("N${it}CALL", ">x").chunked(2).map { b -> b.toInt(16).toByte() }.toByteArray()
                repository.storeBluetooth(truck.id, "02:00:00:00:00:01", frame, wall - 600_000 + it)
            }
        }
        val screen = LastHeardCarScreen(car, data, truck)
        start(screen)
        until("listed") { list(screen.onGetTemplate()).rows().isNotEmpty() }
        val titles = list(screen.onGetTemplate()).rows().map { "${it.title}" }
        assertEquals("N7CALL", titles.first())
        until("connected") { ble.connections.get() == 1 }
        ble.hear(ax25("NEW", ">x"))
        ble.hear(ax25("N7CALL", ">x"))
        until("the time moves") { "${list(screen.onGetTemplate()).rows().first().texts.first()}" == "Just now · 2×" }
        assertEquals(titles, list(screen.onGetTemplate()).rows().map { "${it.title}" })
    }

    @Test
    fun `an only radio opens at once, several are listed`() {
        fun pushed() = car.getCarService(TestScreenManager::class.java).screensPushed.filterIsInstance<RadioCarScreen>()
        val empty = RadiosCarScreen(car, data)
        start(empty)
        until("nothing yet") { list(empty.onGetTemplate())?.noItemsMessage != null }
        assertEquals(0, pushed().size)

        add("Truck", "02:00:00:00:00:01")
        start(RadiosCarScreen(car, data))
        until("opened") { pushed().size == 1 }

        add("Bench", "02:00:00:00:00:02")
        val both = RadiosCarScreen(car, data)
        start(both)
        until("listed") { list(both.onGetTemplate()).rows().map { "${it.title}" } == listOf("Bench", "Truck") }
        assertEquals("nothing opens by itself", 1, pushed().size)
    }

    @Test
    fun `old values are not shown as current`() {
        val live = RadioState.Live(SideState(146_520_000, "vfo", ""), null, 'a', transmitting = true)
        val online = statusRows(BridgeSnapshot(Connection.Online, radio = live), emptyList(), wall)
        assertEquals(listOf("Connected over Wi-Fi", "Transmitting"), online[0].lines)
        assertEquals(listOf("A  146.520  MAIN"), online[1].lines)
        val offline = statusRows(BridgeSnapshot(Connection.Offline("x"), radio = live), emptyList(), wall)
        assertEquals(listOf("Not connected"), offline[0].lines)
        assertEquals(listOf("Not known while disconnected"), offline[1].lines)
        val blocked = BridgeSnapshot(Connection.Offline("x", needsPermission = true))
        assertEquals("Allow Bluetooth in the phone app", carConnection(blocked))
    }

    @Test
    fun `the manifest offers the service to cars`() {
        val intent = Intent("androidx.car.app.CarAppService").addCategory("androidx.car.app.category.IOT")
            .setPackage(context.packageName)
        val service = context.packageManager.queryIntentServices(intent, 0).single().serviceInfo
        assertEquals(RadioCarService::class.java.name, service.name)
        assertTrue(service.exported)
        val info = context.packageManager.getApplicationInfo(context.packageName, PackageManager.GET_META_DATA)
        assertTrue(info.metaData.getInt("com.google.android.gms.car.application") != 0)
        assertEquals(1, info.metaData.getInt("androidx.car.app.minCarApiLevel"))
    }
}
