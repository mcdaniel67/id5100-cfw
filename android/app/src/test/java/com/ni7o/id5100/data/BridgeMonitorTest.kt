package com.ni7o.id5100.data

import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.MainLink
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.domain.SideState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.coroutineScope
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.launchIn
import kotlinx.coroutines.flow.onEach
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/** The handoff's acceptance cases, through the real HTTP client and database. Polls run fast. */
@RunWith(RobolectricTestRunner::class)
class BridgeMonitorTest {
    private val bridge = FakeBridge()
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val db =
        Room.inMemoryDatabaseBuilder(ApplicationProvider.getApplicationContext(), Id5100Db::class.java).build()
    private val repository = RadioRepository(db)

    /** The phone's clock; it moves only when a test moves it. */
    @Volatile private var wall = 1_700_000_000_000L
    private val timing = PollTiming(everyMs = 20, slowestRetryMs = 40, stopAfterMs = 50)
    private val monitor = BridgeMonitor(
        BridgeClient(), repository, { wall }, timing, BluetoothReader(FakeBle(), repository, { wall }, timing), scope,
    )
    @Volatile private var latest = BridgeSnapshot()
    private var id = 0L

    @Before
    fun remember() = runBlocking { id = add("Truck", bridge.address) }

    @After
    fun stop() {
        scope.cancel()
        bridge.close()
        db.close()
    }

    private suspend fun add(name: String, address: String) =
        (repository.save(null, name, address) as SaveResult.Saved).id

    private fun watch(radioId: Long = id) = monitor.watch(radioId)
        .onEach { if (radioId == id) latest = it }.launchIn(scope)

    private suspend fun until(what: String, condition: suspend () -> Boolean) = try {
        withTimeout(5_000) { while (!condition()) delay(5) }
    } catch (e: kotlinx.coroutines.TimeoutCancellationException) {
        throw AssertionError("never: $what; last $latest", e)
    }

    @Test
    fun `a connection the bridge has closed loses no action and repeats none`() = runBlocking {
        val radio = FakeRadio()
        bridge.fakeRadio = radio
        bridge.hangsUp = true
        val client = BridgeClient()
        coroutineScope {
            val others = launch { while (true) client.frames(bridge.address, 0) }
            repeat(20) {
                assertEquals(null, client.ask(bridge.address, "dial a 1")["error"])
                client.ask(bridge.address, "status")
            }
            others.cancel()
        }
        assertEquals(20, radio.requests.count { it == "dial a 1" })
        bridge.hangsUp = false
        radio.swallow = "dial"
        val lost = runCatching { client.ask(bridge.address, "dial a 1") }.exceptionOrNull()
        assertEquals("No answer from the bridge", lost?.message)
        assertEquals("not sent again", 21, radio.requests.count { it == "dial a 1" })
    }

    /** Two whole polls that began after this call. */
    private suspend fun polls(times: Int = 2) {
        fun count() = bridge.requests.count { it.startsWith("/api/frames") }
        val from = count()
        until("$times polls") { count() > from + times }
    }

    private suspend fun heard(radioId: Long = id, ships: Boolean = false) = repository.heard(radioId, ships).first()
    private fun online() = latest.connection == Connection.Online


    @Test
    fun `live peer with an empty ring`() = runBlocking {
        watch()
        until("online") { online() }
        assertEquals(MainLink.Live, latest.mainLink)
        assertEquals("d962eff", latest.status?.version)
        assertEquals("the fresher of the two ages", wall - 400, latest.mainHeardAtMs)
        assertEquals(emptyList<Any>(), heard())
        val radio = repository.radio(id).first()
        assertEquals("d962eff", radio?.lastVersion)
        assertEquals(wall, radio?.lastContactMs)
    }

    @Test
    fun `bridge reachable with the radio disconnected`() = runBlocking {
        bridge.statusExtra = """"link":{"radio":{"seen":0,"age_ms":0}},"return_path":{"receipts":0,"age_ms":0}"""
        watch()
        until("online") { online() }
        assertEquals("a zero age is not news", MainLink.NeverHeard, latest.mainLink)
        assertEquals("optional fields may be missing", null, latest.status?.version)
        bridge.statusExtra = """"link":{"radio":{"seen":5,"age_ms":60000}}"""
        until("quiet") { latest.mainLink == MainLink.Quiet }
    }

    @Test
    fun `two packets from one station, and polling again adds nothing`() = runBlocking {
        bridge.hear(ax25("NI7O-9", ">first"), ageMs = 5_000)
        bridge.hear(ax25("KK7ABC", ">other"), ageMs = 3_000)
        bridge.hear(ax25("NI7O-9", ">second"), ageMs = 1_000)
        bridge.hear(ax25("AIS", ")477553000!4734.97N/12220.75Ws051/000Ship moored"))
        watch()
        until("stations") { heard().size == 2 }
        polls(4)
        val stations = heard()
        assertEquals(listOf("NI7O-9" to 2, "KK7ABC" to 1), stations.map { it.name to it.count })
        assertEquals("second", stations[0].latest.report?.comment)
        assertEquals("placed by the frame's age", wall - 1_000, stations[0].latest.heardAtMs)
        assertEquals(listOf("477553000"), heard(ships = true).map { it.name })
        val packets = repository.packets(id, "NI7O-9", false).first()
        assertEquals(listOf("second", "first"), packets.map { it.report?.comment })
        assertTrue(bridge.requests.contains("/api/frames?since=4"))
    }

    @Test
    fun `missed frames are counted, but not those from before we asked`() = runBlocking {
        repeat(5) { bridge.lose() }
        bridge.hear(ax25("NI7O", ">a"))
        watch()
        until("first") { heard().size == 1 && online() }
        assertEquals(0, latest.missed)
        bridge.lose()
        bridge.lose()
        bridge.hear(ax25("NI7O", ">b"))
        until("counted") { latest.missed == 2L }
        polls()
        assertEquals("counted once", 2, latest.missed)
    }

    @Test
    fun `a malformed frame is counted and the next ones still arrive`() = runBlocking {
        bridge.hear("zz")
        bridge.hear("82a0a4")
        bridge.hear("")
        bridge.hear(ax25("NI7O", ">fine"))
        watch()
        until("station") { heard().size == 1 }
        polls()
        assertEquals(3, repository.unreadable(id).first())
        assertTrue(online())
    }

    @Test
    fun `answers that are not a bridge's keep what was heard`() = runBlocking {
        bridge.hear(ax25("NI7O", ">kept"))
        watch()
        until("station") { heard().size == 1 }
        val cutShort = """{"now":1,"seq":9,"frames":[{"""
        for (bad in listOf("<html>", "[]", "{}", """{"now":1,"seq":"x","frames":[]}""", cutShort)) {
            bridge.framesOverride = bad
            until("offline for $bad") { latest.connection is Connection.Offline }
            bridge.framesOverride = null
            until("back") { online() }
        }
        assertEquals(1, heard().single().count)
    }

    @Test
    fun `a drop keeps the list, and a restart with lower numbers is read from the start`() = runBlocking {
        repeat(6) { bridge.hear(ax25("NI7O-9", ">old $it")) }
        watch()
        until("six") { heard().singleOrNull()?.count == 6 && online() }

        bridge.up = false
        until("offline") { latest.connection is Connection.Offline }
        assertEquals("d962eff", latest.status?.version)
        assertEquals(6, heard().single().count)

        wall += 30_000
        bridge.restart(uptimeMs = 5_000)
        bridge.hear(ax25("KK7ABC", ">new"), ageMs = 1_000)
        bridge.up = true
        until("the new station") { heard().size == 2 }
        until("online") { online() }
        assertEquals("newest first, although its number is lower", "KK7ABC", heard()[0].name)
        assertEquals(wall - 1_000, heard()[0].latest.heardAtMs)
        assertEquals("a restart is not a gap", 0, latest.missed)
    }

    @Test
    fun `a restart that has already passed the old number is noticed`() = runBlocking {
        bridge.hear(ax25("NI7O", ">before"))
        val job = watch()
        until("one") { heard().size == 1 }
        job.cancel()
        delay(150)

        wall += 3_600_000
        bridge.restart(uptimeMs = 600_000)
        repeat(3) { bridge.hear(ax25("N${it}EW", ">after")) }
        watch()
        until("all four") { heard().size == 4 }
    }

    @Test
    fun `setting the phone's clock stores nothing twice`() = runBlocking {
        repeat(3) { bridge.hear(ax25("NI7O", ">$it")) }
        watch()
        until("three") { heard().singleOrNull()?.count == 3 }
        val before = heard()
        wall += 7_200_000
        until("read again") { bridge.requests.count { it == "/api/frames?since=0" } >= 2 }
        polls()
        assertEquals(before, heard())
    }

    @Test
    fun `remote control states`() = runBlocking {
        watch()
        until("off") { latest.radio == RadioState.RemoteOff }
        bridge.statusExtra = """"remote":{"granted":1}"""
        until("stale") { latest.radio == RadioState.Stale }
        bridge.radio =
            """{"remote":1,"main":"b","tx":0,"a":{"hz":440800000,"mode":"vfo","name":""},"b":{"hz":146520000}}"""
        val live = RadioState.Live(SideState(440_800_000, "vfo", ""), SideState(146_520_000, "", ""), 'b', false)
        until("live") { latest.radio == live }
        bridge.radio = null
        until("no such request") { latest.radio == RadioState.Unavailable }
        assertTrue("the rest goes on", online())
    }

    @Test
    fun `radios are kept apart`() = runBlocking {
        FakeBridge().use { bench ->
            val benchId = add("Bench", bench.address)
            bridge.hear(ax25("NI7O-9", ">truck"))
            bench.hear(ax25("NI7O-9", ">bench"))
            watch()
            watch(benchId)
            until("both") { heard().size == 1 && heard(benchId).size == 1 }
            assertEquals("truck", heard().single().latest.report?.comment)
            assertEquals("bench", heard(benchId).single().latest.report?.comment)

            bench.up = false
            polls()
            assertTrue("one dropping leaves the other", online())
            repository.delete(benchId)
            assertEquals(1, heard().size)
            assertEquals(0, heard(benchId).size)
        }
    }

    @Test
    fun `changing the address moves the polling and reads the new bridge from the start`() = runBlocking {
        repeat(3) { bridge.hear(ax25("NI7O", ">$it")) }
        watch()
        until("three") { heard().singleOrNull()?.count == 3 }
        FakeBridge().use { other ->
            other.hear(ax25("KK7ABC", ">there"))
            assertEquals(SaveResult.Saved(id), repository.save(id, "Truck", other.address))
            until("the other one") { heard().size == 2 }
            delay(100)
            val before = bridge.requests.size
            delay(150)
            assertEquals("the old address is left alone", before, bridge.requests.size)
        }
    }

    @Test
    fun `watchers share one loop, one request at a time, and it stops when they leave`() = runBlocking {
        val jobs = List(3) { watch() }
        polls(10)
        assertEquals(1, bridge.mostAtOnce.get())
        jobs.forEach { it.cancel() }
        delay(200)
        val before = bridge.requests.size
        delay(200)
        assertEquals(before, bridge.requests.size)
    }

    @Test
    fun `the store is capped`() = runBlocking {
        val total = RadioRepository.KEEP_PACKETS + 40
        repeat(total) { bridge.hear(ax25("NI7O", ">$it")) }
        watch()
        until("capped") { heard().singleOrNull()?.count == RadioRepository.KEEP_PACKETS }
        assertEquals("${total - 1}", heard().single().latest.report?.comment)
    }

    @Test
    fun `saving checks the address`() = runBlocking {
        assertEquals(SaveResult.BadAddress, repository.save(null, "x", "https://host"))
        assertEquals(SaveResult.AddressInUse("Truck"), repository.save(null, "x", "http://${bridge.address}/"))
        assertEquals(SaveResult.Saved(id), repository.save(id, " ", bridge.address))
        assertEquals("a blank name becomes the address", bridge.address, repository.radio(id).first()?.name)
    }
}
