package com.ni7o.id5100.data

import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.data.ble.BluetoothBlocked
import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.domain.SideState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.launchIn
import kotlinx.coroutines.flow.onEach
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

private const val MAC = "02:00:00:00:00:01"

/** Bluetooth through the real monitor and database; only Android's Bluetooth itself is pretended. */
@RunWith(RobolectricTestRunner::class)
class BluetoothReaderTest {
    private val ble = FakeBle()
    private val bridge = FakeBridge()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val db =
        Room.inMemoryDatabaseBuilder(ApplicationProvider.getApplicationContext(), Id5100Db::class.java).build()
    private val repository = RadioRepository(db)
    @Volatile private var wall = 1_700_000_000_000L
    private val timing = PollTiming(everyMs = 20, slowestRetryMs = 40, stopAfterMs = 50, settleMs = 1, replyMs = 100)
    private val monitor = BridgeMonitor(
        BridgeClient(), repository, { wall }, timing, BluetoothReader(ble, repository, { wall }, timing), scope,
    )
    @Volatile private var latest = BridgeSnapshot()
    private var id = 0L

    @Before
    fun remember() = runBlocking { id = (repository.save(null, "Truck", "", MAC) as SaveResult.Saved).id }

    @After
    fun stop() {
        scope.cancel()
        bridge.close()
        db.close()
    }

    private fun watch() = monitor.watch(id).onEach { latest = it }.launchIn(scope)

    private suspend fun until(what: String, condition: suspend () -> Boolean) = try {
        withTimeout(5_000) { while (!condition()) delay(5) }
    } catch (e: TimeoutCancellationException) {
        throw AssertionError("never: $what; last $latest", e)
    }

    private suspend fun heard() = repository.heard(id, false).first()
    private fun online() = latest.connection == Connection.Online

    @Test
    fun `packets are kept as they arrive`() = runBlocking {
        watch()
        until("online") { online() }
        assertTrue(latest.overBluetooth)
        ble.hear(ax25("NI7O-9", ">first"))
        until("first") { heard().size == 1 }
        wall += 60_000
        ble.hear("82a0a4")
        ble.hear(ax25("NI7O-9", ">second"))
        ble.hear(ax25("AIS", ")477553000!4734.97N/12220.75Ws051/000Ship moored"))
        until("ship") { repository.heard(id, true).first().size == 1 }
        val station = heard().single()
        assertEquals("NI7O-9" to 2, station.name to station.count)
        assertEquals(wall, station.latest.heardAtMs)
        assertEquals("second", station.latest.report?.comment)
        assertEquals(1, repository.unreadable(id).first())
        assertEquals(wall, repository.radio(id).first()?.lastContactMs)
        assertEquals(listOf(MAC), ble.opened)
    }

    @Test
    fun `the status shows the sides, and is asked for again`() = runBlocking {
        watch()
        until("no report") { latest.radio == RadioState.NoReport }
        ble.status = """{"v":1,"ok":1,"remote":1,"age_ms":90,"main":"b","tx":1,"unknown":[],""" +
            """"a":{"hz":144390000,"mode":"aprs","name":"N AMERICA"},"b":{"hz":442625000,"mode":"vfo","name":""}}"""
        val a = SideState(144_390_000, "aprs", "N AMERICA")
        until("live") { latest.radio == RadioState.Live(a, SideState(442_625_000, "vfo", ""), 'b', true) }
        ble.status = """{"v":1,"ok":0,"error":"starting"}"""
        until("an error") { latest.radio == RadioState.Unavailable }
    }

    @Test
    fun `without an answer to status the packets still come`() = runBlocking {
        ble.status = """{"v":1,"remote":0}"""
        watch()
        until("answered") { latest.radio == RadioState.NoReport }
        ble.status = null
        until("given up") { latest.radio == RadioState.Unavailable }
        ble.hear(ax25("NI7O", ">still here"))
        until("the packet") { heard().size == 1 }
        assertTrue(online())
        assertEquals(1, ble.opened.size)
    }

    @Test
    fun `a drop keeps the list, reconnects, and starts with a clean decoder`() = runBlocking {
        watch()
        until("online") { online() }
        ble.hear(ax25("NI7O", ">before"))
        until("one") { heard().size == 1 }
        /* No reply may follow the cut frame: its first byte would end it. */
        ble.status = null
        val asked = ble.asked.get()
        until("the last reply is out") { ble.asked.get() > asked + 1 }
        ble.send(byteArrayOf(0xC0.toByte(), 0, 1, 2, 3))
        ble.refusal = BridgeException("No answer over Bluetooth")
        ble.drop()
        until("offline") { (latest.connection as? Connection.Offline)?.reason == "No answer over Bluetooth" }
        assertEquals(1, heard().size)
        until("several tries") { ble.opened.size > 3 }
        ble.refusal = null
        until("online again") { online() }
        ble.hear(ax25("KK7ABC", ">after"))
        until("two") { heard().size == 2 }
        assertEquals("the cut frame is gone", 0, repository.unreadable(id).first())
    }

    @Test
    fun `a missing permission is said, and granting it is enough`() = runBlocking {
        ble.refusal = BluetoothBlocked("Allow it", needsPermission = true)
        watch()
        until("blocked") { latest.connection == Connection.Offline("Allow it", needsPermission = true) }
        ble.refusal = null
        until("online") { online() }
    }

    @Test
    fun `it disconnects when nobody watches, so other apps can have the bridge`() = runBlocking {
        val jobs = List(3) { watch() }
        until("online") { online() }
        assertEquals("one connection for all", 1, ble.opened.size)
        jobs.forEach { it.cancel() }
        until("released") { ble.connections.get() == 0 }
        val asked = ble.asked.get()
        delay(150)
        assertEquals(1, ble.opened.size)
        assertEquals(asked, ble.asked.get())
    }

    @Test
    fun `changing between the links uses one at a time and counts no packet twice`() = runBlocking {
        repository.save(id, "Truck", bridge.address, MAC)
        watch()
        until("Wi-Fi first") { online() && !latest.overBluetooth }
        assertEquals(emptyList<String>(), ble.opened)

        repository.preferBluetooth(id, true)
        until("Bluetooth") { online() && latest.overBluetooth }
        val requests = bridge.requests.size
        /* The bridge puts every packet in its ring as well. The second beacon has the same bytes. */
        val beacon = ax25("NI7O-9", ">same")
        ble.hear(beacon)
        until("one") { heard().singleOrNull()?.count == 1 }
        wall += 30_000
        ble.hear(beacon)
        until("two") { heard().singleOrNull()?.count == 2 }
        assertEquals("Wi-Fi is left alone", requests, bridge.requests.size)

        bridge.uptimeMs += 30_000
        bridge.hear(beacon, ageMs = 30_200)
        bridge.hear(beacon, ageMs = 200)
        bridge.hear(ax25("KK7ABC", ">only on Wi-Fi"), ageMs = 100)
        repository.preferBluetooth(id, false)
        until("the new one") { heard().size == 2 }
        until("released") { ble.connections.get() == 0 }
        val counts = heard().associate { it.name to it.count }
        assertEquals(mapOf("NI7O-9" to 2, "KK7ABC" to 1), counts)
        assertEquals(
            "both now have the bridge's numbers",
            listOf(2L, 1L),
            repository.packets(id, "NI7O-9", false).first().map { it.seq },
        )
    }

    @Test
    fun `saving with a Bluetooth address`() = runBlocking {
        assertEquals(MAC, repository.radio(id).first()?.bluetooth)
        assertEquals(SaveResult.AddressInUse("Truck"), repository.save(null, "x", "", MAC))
        assertEquals(SaveResult.BadAddress, repository.save(null, "x", ""))
        assertEquals("a typing mistake is not ignored", SaveResult.BadAddress, repository.save(id, "x", "a b", MAC))
        val bench = (repository.save(null, "", "", "02:00:00:00:00:02") as SaveResult.Saved).id
        assertEquals("02:00:00:00:00:02", repository.radio(bench).first()?.name)
        repository.save(id, "Truck", "192.0.2.5")
        assertEquals(null, repository.radio(id).first()?.bluetooth)
        assertFalse(repository.radio(id).first()!!.preferBluetooth)
    }
}
