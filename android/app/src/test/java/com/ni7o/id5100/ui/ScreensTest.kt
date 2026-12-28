package com.ni7o.id5100.ui

import androidx.activity.ComponentActivity
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performTextReplacement
import com.ni7o.id5100.data.ax25
import com.ni7o.id5100.data.ble.FoundBridge
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.BridgeStatus
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.HeardStation
import com.ni7o.id5100.domain.Packet
import com.ni7o.id5100.domain.Radio
import com.ni7o.id5100.domain.RadioState
import com.ni7o.id5100.domain.SideState
import com.ni7o.id5100.domain.mhz
import com.ni7o.id5100.ui.radio.RadioIntent
import com.ni7o.id5100.ui.radio.RadioScreen
import com.ni7o.id5100.ui.radio.RadioScreenState
import com.ni7o.id5100.ui.radios.BluetoothSearch
import com.ni7o.id5100.ui.radios.RadioCard
import com.ni7o.id5100.ui.radios.RadioEditor
import com.ni7o.id5100.ui.radios.RadiosIntent
import com.ni7o.id5100.ui.radios.RadiosScreen
import com.ni7o.id5100.ui.radios.RadiosState
import com.ni7o.id5100.ui.station.StationScreen
import com.ni7o.id5100.ui.station.StationState
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

private const val NOW = 1_700_000_000_000L

@RunWith(RobolectricTestRunner::class)
@Config(qualifiers = "w411dp-h1600dp-420dpi")
class ScreensTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    private val truck = Radio(1, "Truck", "192.0.2.5", NOW - 120_000, "d962eff")
    private val status = BridgeStatus(60_000, "d962eff", -50, false, 1_000, false)
    private val packet = Packet(7, 42, NOW - 90_000, ax25("NI7O-9", "!4903.50N/07201.75W>On the road"))
    private val offline = BridgeSnapshot(Connection.Offline("No answer from the bridge"), status, NOW - 120_000)

    @Test
    fun `two radios each show their own state`() {
        val bench = Radio(2, "Bench", "192.0.2.6", null, null)
        val opened = mutableListOf<Long>()
        val cards = listOf(RadioCard(truck, offline), RadioCard(bench, BridgeSnapshot(Connection.Online)))
        val state = RadiosState(false, cards)
        compose.setContent { RadiosScreen(state, NOW, {}, opened::add) }
        compose.onNodeWithText("No answer from the bridge. Last contact 2 min ago").assertIsDisplayed()
        compose.onNodeWithText("Connected").assertIsDisplayed()
        compose.onNodeWithText("Bench").performClick()
        assertEquals(listOf(2L), opened)
    }

    @Test
    fun `a refused address is explained`() {
        val intents = mutableListOf<RadiosIntent>()
        val editor = RadioEditor(1, "Truck", "192.0.2.6", error = "Bench already uses this address")
        compose.setContent { RadiosScreen(RadiosState(false, editor = editor), NOW, intents::add, {}) }
        compose.onNodeWithText("Bench already uses this address").assertIsDisplayed()
        compose.onNodeWithText("192.0.2.6").performTextReplacement("192.0.2.7")
        compose.onNodeWithText("Save").performClick()
        compose.onNodeWithContentDescription("Back").performClick()
        assertEquals(listOf(RadiosIntent.SetAddress("192.0.2.7"), RadiosIntent.Save, RadiosIntent.Dismiss), intents)
    }

    @Test
    fun `delete asks first`() {
        val intents = mutableListOf<RadiosIntent>()
        var state by mutableStateOf(RadiosState(false, listOf(RadioCard(truck, offline))))
        compose.setContent { RadiosScreen(state, NOW, intents::add, {}) }
        compose.onNodeWithContentDescription("Delete Truck").performClick()
        assertEquals(listOf<RadiosIntent>(RadiosIntent.AskDelete(truck)), intents)
        state = state.copy(deleting = truck)
        compose.onNodeWithText("Delete Truck?").assertIsDisplayed()
        compose.onNodeWithText("Delete").performClick()
        assertEquals(RadiosIntent.ConfirmDelete, intents.last())
    }

    @Test
    fun `last heard stays, marked as old, when the bridge drops`() {
        val opened = mutableListOf<String>()
        val intents = mutableListOf<RadioIntent>()
        val state = RadioScreenState(truck, offline, heard = listOf(HeardStation("NI7O-9", 2, packet)))
        compose.setContent { RadioScreen(state, NOW, intents::add, opened::add, {}) }
        compose.onNodeWithText("From before the bridge dropped").assertIsDisplayed()
        compose.onNodeWithText("Unknown now, last heard 2 min ago").assertIsDisplayed()
        compose.onNodeWithText("1 min ago · 2×").assertIsDisplayed()
        compose.onNodeWithText("NI7O-9").performClick()
        compose.onNodeWithText("Ships").performClick()
        assertEquals(listOf("NI7O-9"), opened)
        assertEquals(listOf<RadioIntent>(RadioIntent.ShowShips(true)), intents)
    }

    @Test
    fun `a connected radio shows its sides and the link`() {
        val aprs = SideState(144_390_000, "aprs", "N AMERICA")
        val radio = RadioState.Live(SideState(440_800_000, "vfo", ""), aprs, 'a', false)
        val state = RadioScreenState(truck, BridgeSnapshot(Connection.Online, status, NOW, radio))
        compose.setContent { RadioScreen(state, NOW, {}, {}, {}) }
        compose.onNodeWithText("Live").assertIsDisplayed()
        compose.onNodeWithText("A  440.800  MAIN\nB  144.390  N AMERICA").assertIsDisplayed()
        compose.onNodeWithText("No stations heard yet").assertIsDisplayed()
    }

    @Test
    fun `a radio known both ways offers the choice, and asks for the permission`() {
        val intents = mutableListOf<RadioIntent>()
        val blocked = BridgeSnapshot(Connection.Offline("Not allowed", needsPermission = true), overBluetooth = true)
        val both = truck.copy(bluetooth = "02:00:00:00:00:01", preferBluetooth = true)
        var state by mutableStateOf(RadioScreenState(both, blocked))
        compose.setContent { RadioScreen(state, NOW, intents::add, {}, {}) }
        compose.onNodeWithText("Allow Bluetooth").assertIsDisplayed()
        compose.onNodeWithText("Wi-Fi").performClick()
        assertEquals(listOf<RadioIntent>(RadioIntent.UseBluetooth(false)), intents)

        val online = BridgeSnapshot(Connection.Online, radio = RadioState.NoReport, overBluetooth = true)
        state = RadioScreenState(both.copy(address = null), online)
        compose.onNodeWithText("Bluetooth 02:00:00:00:00:01").assertIsDisplayed()
        compose.onNodeWithText("Not reported over Bluetooth").assertIsDisplayed()
        compose.onNodeWithText("No report. Remote control is off, or the radio is quiet").assertIsDisplayed()
        compose.onNodeWithText("Allow Bluetooth").assertDoesNotExist()
    }

    @Test
    fun `picking and forgetting a bridge`() {
        val intents = mutableListOf<RadiosIntent>()
        val search = BluetoothSearch(found = listOf(FoundBridge("02:00:00:00:00:01", -50)))
        var editor by mutableStateOf(RadioEditor(search = search))
        compose.setContent { RadiosScreen(RadiosState(false, editor = editor), NOW, intents::add, {}) }
        compose.onNodeWithText("Searching…").assertIsDisplayed()
        compose.onNodeWithText("02:00:00:00:00:01  -50 dBm").performClick()
        editor = RadioEditor(bluetooth = "02:00:00:00:00:01")
        compose.onNodeWithText("Forget").performClick()
        assertEquals(listOf(RadiosIntent.PickBluetooth("02:00:00:00:00:01"), RadiosIntent.ForgetBluetooth), intents)
    }

    @Test
    fun `packet detail`() {
        compose.setContent { StationScreen(StationState("NI7O-9", "Truck", true, listOf(packet)), NOW, {}) }
        compose.onNodeWithText("Heard by Truck, which is offline now").assertIsDisplayed()
        compose.onNodeWithText("49.05833, -72.02917").assertIsDisplayed()
        compose.onNodeWithText("On the road").assertIsDisplayed()
        compose.onNodeWithText("NI7O-9>APRS,WIDE1-1:!4903.50N/07201.75W>On the road").assertIsDisplayed()
        compose.onNodeWithText(packet.hex).assertIsDisplayed()
    }

    @Test
    fun `frequencies and times`() {
        assertEquals(listOf("146.520", "433.0125", "8.000"), listOf(146_520_000L, 433_012_500L, 8_000_000L).map(::mhz))
        assertEquals(
            listOf("0 s", "59 s", "2 min", "1 h 1 min", "2 d 1 h"),
            listOf(-5L, 59_999, 125_000, 3_660_000, 176_400_000).map(::duration),
        )
    }
}
