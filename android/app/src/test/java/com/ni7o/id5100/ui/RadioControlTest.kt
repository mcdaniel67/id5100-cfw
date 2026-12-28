package com.ni7o.id5100.ui

import android.content.Context
import androidx.lifecycle.SavedStateHandle
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.ControlTiming
import com.ni7o.id5100.data.Documents
import com.ni7o.id5100.data.FakeBle
import com.ni7o.id5100.data.FakeBridge
import com.ni7o.id5100.data.FakeRadio
import com.ni7o.id5100.data.PollTiming
import com.ni7o.id5100.data.RadioApi
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.SaveResult
import com.ni7o.id5100.data.ax25
import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.ui.control.ControlIntent
import com.ni7o.id5100.ui.control.ControlScreenState
import com.ni7o.id5100.ui.control.ControlViewModel
import com.ni7o.id5100.ui.display.DisplayIntent
import com.ni7o.id5100.ui.display.DisplayViewModel
import com.ni7o.id5100.ui.heard.HeardIntent
import com.ni7o.id5100.ui.heard.HeardViewModel
import com.ni7o.id5100.ui.memories.MemoriesIntent
import com.ni7o.id5100.ui.memories.MemoriesState
import com.ni7o.id5100.ui.memories.MemoriesViewModel
import com.ni7o.id5100.ui.settings.SettingsIntent
import com.ni7o.id5100.ui.settings.SettingsViewModel
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.launchIn
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.test.resetMain
import kotlinx.coroutines.test.setMain
import kotlinx.coroutines.withTimeout
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.ParameterizedRobolectricTestRunner

/** Each page's logic against a pretend radio, over both links: real HTTP, and real KISS on a pretend transport. */
@OptIn(ExperimentalCoroutinesApi::class)
@RunWith(ParameterizedRobolectricTestRunner::class)
class RadioControlTest(private val bluetooth: Boolean) {
    private val context: Context = ApplicationProvider.getApplicationContext()
    private val radio = FakeRadio().apply {
        memories[1] = FakeRadio.Memory(146_960_000, "HILL", "A73", duplex = "minus", offset = 600_000)
        memories[5] = FakeRadio.Memory(442_000_000, "LAKE", "B01", tone = "tsql", value = "103.5")
        memories[9] = FakeRadio.Memory(145_670_000, "STAR", mode = "dv")
    }
    private val bridge = FakeBridge().also { it.fakeRadio = radio }
    private val ble = FakeBle().also { it.radio = radio }
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Default)
    private val db = Room.inMemoryDatabaseBuilder(context, Id5100Db::class.java).build()
    private val repository = RadioRepository(db)
    private val timing = PollTiming(20, 40, 50, 1, replyMs = 200, outcomeMs = 2)
    private val client = BridgeClient()
    private val reader = BluetoothReader(ble, repository, System::currentTimeMillis, timing)
    private val monitor = BridgeMonitor(client, repository, System::currentTimeMillis, timing, reader, scope)
    private val api = RadioApi(context, repository, client, reader, timing)
    private val files = mutableMapOf<String, String>()
    private val documents = object : Documents {
        override suspend fun read(uri: String) = files.getValue(uri)
        override suspend fun write(uri: String, text: String) { files[uri] = text }
    }
    private lateinit var saved: SavedStateHandle
    private var id = 0L

    @Before
    fun start() = runBlocking {
        Dispatchers.setMain(Dispatchers.Default)
        val result = if (bluetooth) repository.save(null, "Truck", "", "02:00:00:00:00:01")
        else repository.save(null, "Truck", bridge.address)
        id = (result as SaveResult.Saved).id
        saved = SavedStateHandle(mapOf("radioId" to id))
    }

    @After
    fun stop() {
        scope.cancel()
        bridge.close()
        db.close()
        Dispatchers.resetMain()
    }

    private suspend fun <T> StateFlow<T>.until(what: String, condition: (T) -> Boolean): T = try {
        withTimeout(8_000) { first(condition) }
    } catch (e: TimeoutCancellationException) {
        throw AssertionError("never: $what; last $value; asked ${radio.requests.takeLast(8)}", e)
    }

    private fun sent(verb: String) = radio.requests.filter { it.startsWith(verb) }

    private suspend fun control() = ControlViewModel(saved, repository, monitor, api, ControlTiming(5, 5, 5)).also {
        it.state.launchIn(scope)
        it.state.until("the radio") { s -> s.control.remote }
    }

    private fun ControlScreenState.side(id: SideId) = control.status?.side(id)

    @Test
    fun `actions go one by one, and a failure drops the rest`() = runBlocking {
        val page = control()
        assertEquals("F-1", page.state.until("keys") { it.control.keys != null }.control.keys?.page)
        listOf("dial a 1", "power a low", "main b", "tune b 446000000")
            .forEach { page.onIntent(ControlIntent.Send(it)) }
        val now = page.state.until("all done") { it.side(SideId.B)?.hz == 446_000_000L && it.control.pending.isEmpty() }
        assertEquals(146_545_000L to "low", now.side(SideId.A)?.hz to now.side(SideId.A)?.power)
        assertEquals(SideId.B, now.control.status?.main)

        radio.fail["tune"] = "refused"
        listOf("tune a 999000000", "volume a 3").forEach { page.onIntent(ControlIntent.Send(it)) }
        val refused = page.state.until("refused") { it.control.message != null }.control
        assertEquals("The radio has no such frequency or memory", refused.message)
        page.state.until("the message goes away") { it.control.message == null && it.control.pending.isEmpty() }
        assertEquals(emptyList<String>(), sent("volume"))
        if (!bluetooth) assertEquals("one request at a time", 1, bridge.mostAtOnce.get())
    }

    @Test
    fun `remote control off, and a screen that is not Home`() = runBlocking {
        val page = control()
        radio.home = false
        page.onIntent(ControlIntent.Send("main b"))
        page.state.until("away") { it.control.keysProblem == "not_home" }
        page.onIntent(ControlIntent.Send("back"))
        page.state.until("home") { it.control.keys != null }
        radio.remote = false
        page.state.until("off") { it.control.status?.remote == false }
        page.onIntent(ControlIntent.Send("dial a 1"))
        assertTrue(page.state.until("told") { it.control.message != null }.control.message!!.contains("MENU"))
    }

    @Test
    fun `a favorite follows its memory`() = runBlocking {
        val page = control()
        page.onIntent(ControlIntent.Send("memory a A73"))
        val star = page.state.until("memory") { it.side(SideId.A)?.channel == 1 }.side(SideId.A)!!.favorite!!
        page.onIntent(ControlIntent.ToggleFavorite(star))
        assertEquals("HILL", page.state.until("starred") { it.favorites.size == 1 }.favorites.single().name)
        radio.memories[1] = radio.memories.getValue(1).copy(name = "PEAK")
        memories()
        page.state.until("renamed") { it.favorites.single().name == "PEAK" }
        page.onIntent(ControlIntent.ToggleFavorite(star))
        page.state.until("gone") { it.favorites.isEmpty() }
        Unit
    }

    private suspend fun memories() = MemoriesViewModel(saved, repository, monitor, api, documents).also { page ->
        page.state.launchIn(scope)
        page.onIntent(MemoriesIntent.Open)
        page.state.until("the list") { !it.loading && it.memories != null }
    }

    private suspend fun MemoriesViewModel.open(channel: Int): MemoriesState {
        onIntent(MemoriesIntent.Edit(channel))
        return state.until("channel $channel") { it.editor?.channel == channel && it.editor.record != null }
    }

    private suspend fun MemoriesViewModel.close() {
        onIntent(MemoriesIntent.Back)
        state.until("closed") { it.editor == null }
    }

    private suspend fun MemoriesViewModel.write(): MemoriesState {
        state.until("the review") { it.editor?.plan != null }
        onIntent(MemoriesIntent.Write)
        return state.until("the outcome") { it.editor == null || it.editor.closed }
    }

    @Test
    fun `edit, undo, add and clear`() = runBlocking {
        val page = memories()
        assertEquals(listOf(1, 5, 9), page.state.value.memories?.map { it.channel })
        val before = radio.memories.getValue(1)
        val form = page.open(1).editor!!.form
        assertEquals("146.960" to "73", form.hz to form.place)
        page.onIntent(MemoriesIntent.Review)
        page.state.until("no change") { it.editor?.note == "Nothing is changed" }
        page.onIntent(MemoriesIntent.Form(form.copy(name = "PEAK", tone = "tone", toneValue = "88.5")))
        page.onIntent(MemoriesIntent.Review)
        val done = page.write()
        assertEquals("Saved PEAK", done.note)
        assertEquals(before.copy(name = "PEAK", tone = "tone", value = "88.5"), radio.memories[1])
        assertEquals("PEAK", done.memories?.first()?.name)

        page.open(5) // the bridge edits only what it read last
        page.close()
        page.onIntent(MemoriesIntent.UndoLast)
        page.state.until("undone") { it.note == "Put HILL back" }
        assertEquals(before, radio.memories[1])

        page.onIntent(MemoriesIntent.Add)
        val empty = page.state.until("an empty one") { it.editor?.record != null }.editor!!
        assertEquals(0 to null, empty.channel to empty.record?.fields)
        page.onIntent(MemoriesIntent.Form(empty.form.copy(hz = "446")))
        page.onIntent(MemoriesIntent.Review)
        page.write()
        assertEquals(446_000_000L, radio.memories[0]?.hz)
        page.open(0)
        page.onIntent(MemoriesIntent.ReviewClear)
        assertEquals("Channel 0 is empty now", page.write().note)
        assertNull(radio.memories[0])
    }

    @Test
    fun `an edit never overwrites what changed meanwhile, nor repeats itself`() = runBlocking {
        val page = memories()
        val form = page.open(1).editor!!.form
        page.onIntent(MemoriesIntent.Form(form.copy(name = "MINE")))
        page.onIntent(MemoriesIntent.Review)
        radio.memories[1] = radio.memories.getValue(1).copy(name = "THEIRS")
        assertTrue(page.write().editor!!.note!!.contains("has changed"))
        assertEquals("THEIRS", radio.memories[1]?.name)
        assertEquals(emptyList<String>(), sent("write"))
        page.close()

        radio.swallow = "write"
        page.open(5)
        page.onIntent(MemoriesIntent.Form(page.state.value.editor!!.form.copy(name = "LOST")))
        page.onIntent(MemoriesIntent.Review)
        assertTrue(page.write().editor!!.note!!.contains("did not confirm"))
        assertEquals("sent once", 1, sent("write").size)
        radio.swallow = null
        page.state.until("the list shows what is there") { s -> s.memories!!.any { it.name == "LOST" } }

        page.close()
        radio.fail["edit"] = "unverified"
        page.open(5)
        page.onIntent(MemoriesIntent.Form(page.state.value.editor!!.form.copy(name = "ODD")))
        page.onIntent(MemoriesIntent.Review)
        assertTrue(page.write().editor!!.note!!.contains("holds something else"))
        assertEquals("not repeated", 2, sent("write").size)
        assertNull(page.state.value.undo)
    }

    @Test
    fun `backup and restore`() = runBlocking {
        val page = memories()
        page.onIntent(MemoriesIntent.Backup)
        page.state.until("read") { it.transfer?.file != null }
        page.onIntent(MemoriesIntent.SaveBackup("file"))
        page.state.until("saved") { it.transfer?.note == "Saved" }
        val original = radio.memories.toMap()
        assertEquals(4, files.getValue("file").trim().lines().size)

        /* Two that swapped places, one gone, and one that is not in the file. */
        radio.memories[1] = original.getValue(1).copy(place = "B01")
        radio.memories[5] = original.getValue(5).copy(place = "A73")
        radio.memories.remove(9)
        radio.memories[20] = FakeRadio.Memory(145_000_000, "NEW")
        page.onIntent(MemoriesIntent.StopTransfer)
        page.onIntent(MemoriesIntent.ReadBackup("file"))
        val plan = page.state.until("compared") {
            it.transfer?.running == false && it.transfer.title == "Restore"
        }.transfer!!
        assertEquals("a D-STAR one cannot be made again", 2, plan.restore.size)
        assertEquals(3, plan.lines.size)
        assertEquals("nothing yet", emptyList<String>(), sent("write"))
        radio.memories[5] = original.getValue(5).copy(place = "C05") // makes room, but is not what was reviewed
        page.onIntent(MemoriesIntent.WriteRestore)
        val end = page.state.until("written") {
            it.transfer?.running == false && it.transfer.restore.isEmpty()
        }.transfer!!
        assertEquals("1 of 2 written", end.note)
        assertTrue(end.lines.single().contains("has changed"))
        assertEquals(original[1], radio.memories[1])
        assertEquals("C05", radio.memories[5]?.place)
        assertEquals("NEW", radio.memories[20]?.name)

        files["bad"] = "hello"
        page.onIntent(MemoriesIntent.StopTransfer)
        page.onIntent(MemoriesIntent.ReadBackup("bad"))
        page.state.until("bad file") { it.transfer?.note == "This is not a memory backup" }
        Unit
    }

    @Test
    fun `settings are read whole, named and changed`() = runBlocking {
        bridge.settingNames = context.assets.open("radio_settings.json").bufferedReader().use { it.readText() }
        val page = SettingsViewModel(saved, repository, monitor, api)
        page.state.launchIn(scope)
        page.onIntent(SettingsIntent.Open)
        val read = page.state.until("read") { it.values.isNotEmpty() && !it.loading }
        assertEquals(radio.settings, read.values)
        val changeable = read.groups.flatMap { it.settings }.first { (it.highest ?: 0) >= 1 && read.values[it.id] == 0 }
        page.onIntent(SettingsIntent.Change(changeable.id, 1))
        page.state.until("changed") { it.values[changeable.id] == 1 }
        assertEquals(1, radio.settings[changeable.id])
        radio.fail["set"] = "refused"
        page.onIntent(SettingsIntent.Change(changeable.id, 0))
        page.state.until("refused") { it.note == "The radio refused that" }
        assertEquals("still what the radio has", 1, page.state.value.values[changeable.id])
        /* The page keeps the connection, so a change minutes later works at once. */
        delay(200)
        page.onIntent(SettingsIntent.Change(changeable.id, 0))
        page.state.until("changed later") { it.values[changeable.id] == 0 }
        Unit
    }

    @Test
    fun `ships and stations, and the way to the ship channel`() = runBlocking {
        val ship = ax25("AIS", ")477553000!4734.97N/12220.75Ws051/000Ship moored")
        val page = HeardViewModel(saved, repository, monitor, api, System::currentTimeMillis)
        page.state.launchIn(scope)
        if (bluetooth) withTimeout(5_000) { while (ble.asked.get() == 0) delay(5) }
        listOf(ax25("NI7O-9", "!4903.50N/07201.75W>car"), ship)
            .forEach { if (bluetooth) ble.hear(it) else bridge.hear(it) }
        assertEquals("NI7O-9", page.state.until("a station") { it.heard.isNotEmpty() }.heard.single().name)
        page.onIntent(HeardIntent.Ships(true))
        val ships = page.state.until("a ship") { it.choices.ships && it.heard.isNotEmpty() }.heard
        assertEquals("477553000", ships.single().name)

        page.onIntent(HeardIntent.ListenForShips(true))
        page.state.until("no APRS") { !it.choices.tuning && it.choices.note?.contains("APRS on") == true }
        radio.aprs = "b"
        radio.sides.getValue("b").apply { mode = "aprs"; hz = 144_390_000 }
        page.onIntent(HeardIntent.ListenForShips(true))
        page.state.until("listening") { it.choices.note?.startsWith("Listening") == true }
        assertEquals(162_025_000L, radio.sides.getValue("b").hz)
        page.onIntent(HeardIntent.ListenForShips(false))
        page.state.until("back") { it.choices.note == "Back on APRS" }
        assertEquals(listOf("dial b -1", "dial b 1"), sent("dial"))

        page.onIntent(HeardIntent.Forget)
        page.state.until("forgotten") { it.choices.ships && it.heard.isEmpty() }
        page.onIntent(HeardIntent.Ships(false))
        page.state.until("stations stay") { !it.choices.ships && it.heard.size == 1 }
        Unit
    }

    @Test
    fun `the two pictures need Wi-Fi`() = runBlocking {
        val page = DisplayViewModel(saved, repository, client)
        page.state.launchIn(scope)
        if (bluetooth) {
            page.state.until("told") { it.note == "This needs the radio on Wi-Fi" }
            return@runBlocking
        }
        assertNotNull(page.state.until("an app") { it.pixels != null }.pixels)
        page.onIntent(DisplayIntent.Tap(3, 4))
        withTimeout(5_000) { while (bridge.requests.none { "k=6&x=3&y=4" in it && "a=2&c=1&d=0&n=5" in it }) delay(5) }
        page.onIntent(DisplayIntent.Mirror(true))
        assertTrue(page.state.until("nothing drawn") { it.mirror && it.note.startsWith("No picture") }.pixels == null)
        bridge.head = ByteArray(5_120)
        page.state.until("live") { it.note == "Live" }
        page.onIntent(DisplayIntent.RadioKey("menu"))
        page.state.until("applied") { it.outcome == "Applied" }
        assertFalse(bridge.requests.none { it == "/api/key?k=menu" })
    }

    companion object {
        @JvmStatic
        @ParameterizedRobolectricTestRunner.Parameters(name = "bluetooth={0}")
        fun links() = listOf(false, true)
    }
}
