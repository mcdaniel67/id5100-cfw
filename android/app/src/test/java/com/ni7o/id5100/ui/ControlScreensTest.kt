package com.ni7o.id5100.ui

import androidx.activity.ComponentActivity
import androidx.compose.material3.Text
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.assertHasNoClickAction
import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.assertIsNotEnabled
import androidx.compose.ui.test.click
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onLast
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.onNodeWithTag
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performSemanticsAction
import androidx.compose.ui.test.performTextReplacement
import androidx.compose.ui.test.performTouchInput
import com.ni7o.id5100.data.ControlState
import com.ni7o.id5100.data.ax25
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.KeyBar
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.MemoryFields
import com.ni7o.id5100.domain.MemoryRecord
import com.ni7o.id5100.domain.Packet
import com.ni7o.id5100.domain.Radio
import com.ni7o.id5100.domain.RadioKey
import com.ni7o.id5100.domain.RadioSetting
import com.ni7o.id5100.domain.RadioStatus
import com.ni7o.id5100.domain.SettingGroup
import com.ni7o.id5100.domain.Side
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.differences
import com.ni7o.id5100.domain.summarize
import com.ni7o.id5100.ui.control.ControlIntent
import com.ni7o.id5100.ui.control.ControlScreen
import com.ni7o.id5100.ui.control.ControlScreenState
import com.ni7o.id5100.ui.display.DisplayIntent
import com.ni7o.id5100.ui.display.DisplayScreen
import com.ni7o.id5100.ui.display.DisplayState
import com.ni7o.id5100.ui.heard.HeardChoices
import com.ni7o.id5100.ui.heard.HeardIntent
import com.ni7o.id5100.ui.heard.HeardScreen
import com.ni7o.id5100.ui.heard.HeardState
import com.ni7o.id5100.ui.memories.MemoriesIntent
import com.ni7o.id5100.ui.memories.MemoriesScreen
import com.ni7o.id5100.ui.memories.MemoriesState
import com.ni7o.id5100.ui.memories.MemoryEditor
import com.ni7o.id5100.ui.memories.MemoryForm
import com.ni7o.id5100.ui.memories.MemoryPlan
import com.ni7o.id5100.ui.settings.SettingsIntent
import com.ni7o.id5100.ui.settings.SettingsScreen
import com.ni7o.id5100.ui.settings.SettingsState
import kotlin.math.cos
import kotlin.math.sin
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config

private const val NOW = 1_700_000_000_000L

/** What the pages for the web page's functions show, and what a finger on them asks for. */
@RunWith(RobolectricTestRunner::class)
@Config(qualifiers = "w411dp-h1600dp-420dpi")
class ControlScreensTest {
    @get:Rule
    val compose = createAndroidComposeRule<ComponentActivity>()

    private val truck = Radio(1, "Truck", "192.0.2.5", NOW, null)
    private val a = Side(
        146_520_000, "vfo", power = "low", oper = "fm", step = "25", volume = 9, squelch = 2, monitor = false,
    )
    private val b = Side(442_625_000, "memory", "HILL", "A73", 89)
    private val keys = KeyBar("F-1", listOf(RadioKey("SCAN", 2, true, null), RadioKey("MW", 3, false, "writes_memory")))
    private val live = ControlState(RadioStatus(true, main = SideId.A, a = a, b = b), keys = keys)

    private fun control(state: ControlState, favorites: List<Favorite> = emptyList()): List<ControlIntent> {
        val intents = mutableListOf<ControlIntent>()
        compose.setContent { ControlScreen(ControlScreenState(truck, state, favorites), intents::add, {}, {}) }
        return intents
    }

    private fun sent(vararg requests: String) = requests.map { ControlIntent.Send(it) }

    @Test
    fun `a tap is one step, for a finger and for TalkBack`() {
        val intents = control(live)
        compose.onNodeWithContentDescription("Side A up").performClick()
        compose.onNodeWithContentDescription("Side B down").performTouchInput { click() }
        compose.onNodeWithContentDescription("Side A up").performSemanticsAction(SemanticsActions.OnClick)
        assertEquals(sent("dial a 1", "dial b -1", "dial a 1"), intents)
    }

    @Test
    fun `holding repeats until the finger lifts, and waits for the radio`() {
        val intents = mutableListOf<ControlIntent>()
        var state by mutableStateOf(live)
        compose.setContent { ControlScreen(ControlScreenState(truck, state), intents::add, {}, {}) }
        val up = compose.onNodeWithContentDescription("Side A up")
        compose.mainClock.autoAdvance = false
        up.performTouchInput { down(center) }
        compose.mainClock.advanceTimeBy(300)
        assertEquals("not yet a hold", 0, intents.size)
        compose.mainClock.advanceTimeBy(700)
        assertTrue("$intents", intents.size in 5..15)
        assertEquals(ControlIntent.Send("dial a 5"), intents.last())
        state = live.copy(pending = listOf("dial a 1"))
        compose.mainClock.advanceTimeBy(100)
        val before = intents.size
        compose.mainClock.advanceTimeBy(500)
        assertEquals("nothing more while one waits", before, intents.size)
        up.performTouchInput { up() }
        state = live
        compose.mainClock.advanceTimeBy(1_000)
        assertEquals("the end of a hold is no tap", before, intents.size)
    }

    @Test
    fun `the control page sends what is touched`() {
        val intents = control(live, listOf(Favorite(89, 442_625_000, "HILL", "A73")))
        compose.onAllNodesWithText("HILL").onLast().performClick() // the first is on the display
        compose.onNodeWithContentDescription("Make side B main").performClick()
        compose.onNodeWithText("SCAN").performClick()
        compose.onNodeWithText("MW").assertIsNotEnabled()
        compose.onNodeWithContentDescription("Add to favorites").performClick()
        val star = ControlIntent.ToggleFavorite(Favorite(null, 146_520_000))
        assertEquals(sent("memory a 89", "main b", "press SCAN") + star, intents)
    }

    @Test
    fun `the settings of a side stay open, and hold still while one waits`() {
        val intents = mutableListOf<ControlIntent>()
        var state by mutableStateOf(live)
        compose.setContent { ControlScreen(ControlScreenState(truck, state), intents::add, {}, {}) }
        compose.onNodeWithText("A settings").performClick()
        compose.onNodeWithText("High").performClick()
        compose.onNodeWithText("Low").performClick() // already so
        compose.onNodeWithContentDescription("Monitor").performClick()
        compose.onNodeWithText("25 kHz").performClick()
        compose.onNodeWithText("12.5 kHz").performClick()
        assertEquals(sent("power a high", "monitor a on", "step a 12.5"), intents)
        state = live.copy(pending = listOf("power a high"))
        compose.onNodeWithText("High").assertIsNotEnabled()
    }

    @Test
    fun `the dial sends a click for each notch, and those turned while the radio is busy together`() {
        val intents = mutableListOf<ControlIntent>()
        var state by mutableStateOf(live)
        compose.setContent { ControlScreen(ControlScreenState(truck, state), intents::add, {}, {}) }
        val knob = compose.onNodeWithTag("dial a")
        fun turn(from: Int, to: Int) = knob.performTouchInput {
            fun at(degrees: Int) = (degrees * Math.PI / 180).let {
                center + Offset((sin(it) * width * 0.4).toFloat(), (-cos(it) * width * 0.4).toFloat())
            }
            down(at(from))
            for (degrees in if (to > from) from..to step 5 else from downTo to step 5) moveTo(at(degrees))
            up()
        }
        turn(0, 20)
        compose.waitForIdle()
        assertEquals(sent("dial a 1"), intents)
        state = live.copy(pending = listOf("dial a 1"))
        compose.waitForIdle()
        turn(20, -80)
        compose.waitForIdle()
        assertEquals("nothing while one waits", 1, intents.size)
        state = live
        compose.waitForIdle()
        assertEquals(sent("dial a 1", "dial a -5"), intents)
    }

    @Test
    fun `memories are turned one at a time`() {
        val intents = control(live)
        compose.onNodeWithTag("dial b").performTouchInput {
            down(Offset(centerX, height * 0.1f))
            moveTo(Offset(width * 0.5f + width * 0.3f, height * 0.2f))
            up()
        }
        compose.waitForIdle()
        assertEquals(sent("dial b 1", "dial b 1"), intents)
    }

    @Test
    fun `the keypad takes a frequency or a memory`() {
        val intents = control(live.copy(status = live.status!!.copy(b = b.copy(mode = "aprs", hz = 144_390_000))))
        fun type(digits: String) = digits.forEach { digit ->
            compose.onAllNodesWithText("$digit").onLast().performClick()
        }
        compose.onNodeWithText("144.390").assertHasNoClickAction() // APRS has that side
        compose.onNodeWithText("146.520").performClick()
        compose.onNodeWithText("Tune side A").assertIsNotEnabled()
        type("14523")
        compose.onNodeWithText("Tune side A to 145.23 MHz").performClick()
        compose.onNodeWithText("146.520").performClick()
        type("14")
        compose.onNodeWithText("Memory 14 on side A").performClick()
        assertEquals(sent("tune a 145230000", "memory a 14"), intents)
    }

    @Test
    fun `remote control off says where to turn it on`() {
        control(ControlState(RadioStatus(false)))
        compose.onNodeWithText("Remote control is off", substring = true).assertIsDisplayed()
        compose.onNodeWithText("Radio screen and companion apps").assertIsDisplayed()
    }

    private val hill = MemoryFields(146_960_000, "HILL", memory = "A73")

    @Test
    fun `memories, a form, and a review before writing`() {
        val intents = mutableListOf<MemoriesIntent>()
        val list = listOf(MemoryEntry(89, "A73", 146_960_000, "HILL"))
        var state by mutableStateOf(MemoriesState("Truck", memories = list))
        compose.setContent { MemoriesScreen(state, intents::add, {}) }
        compose.onNodeWithContentDescription("Edit HILL").performClick()
        compose.onNodeWithText("B").performClick()
        assertEquals(
            listOf(MemoriesIntent.Open, MemoriesIntent.Edit(89), MemoriesIntent.Tune(SideId.B, list.single())),
            intents,
        )
        val editor = MemoryEditor(89, MemoryRecord(89, "12ab", hill), MemoryForm.of(hill))
        state = state.copy(editor = editor)
        compose.onNodeWithText("HILL").performTextReplacement("PEAK")
        assertEquals("PEAK", (intents.last() as MemoriesIntent.Form).form.name)
        compose.onNodeWithText("Review").performClick()
        assertEquals(MemoriesIntent.Review, intents.last())
        val after = hill.copy(name = "PEAK")
        state = state.copy(editor = editor.copy(plan = MemoryPlan(after, differences(hill, after))))
        compose.mainClock.autoAdvance = false
        compose.mainClock.advanceTimeBy(100)
        compose.onNodeWithText("Write to radio").assertIsNotEnabled()
        compose.mainClock.advanceTimeBy(1_000)
        compose.onNodeWithText("PEAK").assertIsDisplayed()
        compose.onNodeWithText("Write to radio").performClick()
        assertEquals(MemoriesIntent.Write, intents.last())
    }

    @Test
    fun `only settings the radio lets go of can be changed`() {
        val intents = mutableListOf<SettingsIntent>()
        val beep = RadioSetting(0, "Key beep", listOf("OFF", "ON"), "", 1)
        val fixed = RadioSetting(1, "REC mode", listOf("TX&RX", "RX Only"), "", null)
        val groups = listOf(SettingGroup("Sounds", listOf(beep, fixed)))
        val state = SettingsState("Truck", groups = groups, values = listOf(0, 1))
        compose.setContent { SettingsScreen(state, intents::add, {}) }
        compose.onNodeWithText("RX Only").assertIsDisplayed().performClick()
        compose.onNodeWithText("OFF").performClick()
        compose.onNodeWithText("ON").performClick()
        assertEquals(listOf(SettingsIntent.Open, SettingsIntent.Change(0, 1)), intents)
    }

    @Test
    fun `the heard page`() {
        val intents = mutableListOf<HeardIntent>()
        val opened = mutableListOf<String>()
        val report = ")477553000!4734.97N/12220.75Ws051/012BIG BOAT Ship under way"
        val packets = listOf(Packet(1, 1, NOW, ax25("AIS", report)))
        val ships = summarize(packets, ships = true)
        var state by mutableStateOf(HeardState("Truck", HeardChoices(ships = true), ships, 1, packets))
        compose.setContent {
            HeardScreen(
                state, NOW, intents::add, { opened += it.name }, {},
                map = { s, _, _ -> Text("map of ${s.heard.size}") },
            )
        }
        compose.onNodeWithText("map of 1").assertIsDisplayed()
        compose.onNodeWithText("Listen for ships").performClick()
        compose.onNodeWithText("Forget").performClick()
        state = state.copy(choices = state.choices.copy(selected = "477553000"))
        compose.onNodeWithText("🇭🇰 BIG BOAT").assertIsDisplayed()
        compose.onNodeWithText("477553000 · Ship · under way · 12 kn · 51°").assertIsDisplayed()
        compose.onNodeWithText("MarineTraffic").assertIsDisplayed()
        compose.onNodeWithText("Packets").performClick()
        assertEquals(listOf("477553000"), opened)
        assertEquals(listOf(HeardIntent.ListenForShips(true), HeardIntent.AskForget), intents)
        state = state.copy(choices = state.choices.copy(askForget = true))
        compose.onNodeWithText("Forget them").performClick()
        assertEquals(HeardIntent.Forget, intents.last())
    }

    @Test
    fun `a tap on the display lands on the same dot`() {
        val intents = mutableListOf<DisplayIntent>()
        val state = DisplayState("Truck", mirror = true, pixels = ByteArray(5_120))
        compose.setContent { DisplayScreen(state, intents::add, {}) }
        compose.onNodeWithContentDescription("Display. Tap it to use it").performTouchInput { click(center) }
        compose.onNodeWithText("MENU").performClick()
        assertEquals(listOf(DisplayIntent.Tap(160, 64), DisplayIntent.RadioKey("menu")), intents)
    }
}
