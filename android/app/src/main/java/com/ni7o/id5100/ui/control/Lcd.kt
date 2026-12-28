@file:Suppress("TooManyFunctions") // the parts of one display

package com.ni7o.id5100.ui.control

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LocalTextStyle
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.data.ControlState
import com.ni7o.id5100.domain.RadioStatus
import com.ni7o.id5100.domain.Side
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.mhz
import com.ni7o.id5100.domain.whyText
import com.ni7o.id5100.ui.FaceBezel
import com.ni7o.id5100.ui.LcdKey
import com.ni7o.id5100.ui.LcdTag
import com.ni7o.id5100.ui.theme.Nord0
import com.ni7o.id5100.ui.theme.Nord3
import com.ni7o.id5100.ui.theme.Nord4
import com.ni7o.id5100.ui.theme.NordOrange
import kotlin.math.ceil

private const val SIGNAL_MAX = 1_023f
private const val SIGNAL_BARS = 12
private const val SHORT_FREQUENCY = 7 // 146.520, not 446.00625
private const val EMPTY_BAR = 0.15f
private const val SHORTEST_BAR = 0.35f
private const val BAR_WIDTH = 0.65f

/** Both sides and the soft keys, laid out as on the radio's Home screen. Without a radio it says why. */
@Composable
fun Lcd(control: ControlState, send: (String) -> Unit, onFrequency: (SideId) -> Unit) {
    val status = control.status
    FaceBezel {
        Column(
            modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(6.dp)).background(Nord4)
                .heightIn(min = 200.dp).padding(horizontal = 8.dp),
            verticalArrangement = if (status?.remote == true) Arrangement.Top else Arrangement.Center,
        ) {
            if (status == null || !status.remote) {
                Text(
                    if (status == null) control.problem ?: "Connecting…" else whyText("remote_off"),
                    modifier = Modifier.fillMaxWidth().padding(16.dp),
                    color = Nord0,
                    textAlign = TextAlign.Center,
                )
            } else {
                Row(Modifier.height(IntrinsicSize.Min)) {
                    LcdSide(SideId.A, status, Modifier.weight(1f), send, onFrequency)
                    val gap = Modifier.padding(horizontal = 8.dp).padding(top = 8.dp)
                    Spacer(gap.width(1.dp).fillMaxHeight().background(Nord3))
                    LcdSide(SideId.B, status, Modifier.weight(1f), send, onFrequency)
                }
                SoftKeys(control, send)
            }
        }
        val message = control.message?.takeIf { status?.remote == true }
        Text( // the lettering gives way to a message, so that nothing moves
            message ?: "DUAL BAND TRANSCEIVER",
            modifier = Modifier.fillMaxWidth(),
            color = if (message == null) Nord3 else NordOrange,
            style = MaterialTheme.typography.bodySmall,
            textAlign = TextAlign.Center,
        )
    }
}

@Composable
private fun LcdSide(
    id: SideId,
    status: RadioStatus,
    modifier: Modifier,
    send: (String) -> Unit,
    onFrequency: (SideId) -> Unit,
) {
    val side = status.side(id) ?: return Spacer(modifier)
    val main = status.main == id
    Column(modifier) {
        SideHeader(id, side, main, send)
        val tune = if (side.mode == "aprs") {
            Modifier
        } else {
            Modifier.clickable(role = Role.Button, onClickLabel = "Enter a frequency or memory") { onFrequency(id) }
        }
        Column(tune.fillMaxWidth()) {
            Frequency(mhz(side.hz))
            LcdText(side.name.ifBlank { " " }, bold = true)
            LcdText(settingsLine(side))
        }
        Row(
            modifier = Modifier.fillMaxWidth().height(26.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            SignalBars(side.signal, Modifier.weight(1f).height(16.dp))
            when {
                main && status.transmitting -> LcdTag("TX")
                id in status.scanning.orEmpty() -> LcdTag("SCAN")
                side.busy -> LcdTag("BUSY")
            }
        }
    }
}

/** As large as its half of the display allows, whatever the phone's text size. */
@Composable
private fun Frequency(mhz: String) {
    val size = if (mhz.length <= SHORT_FREQUENCY) 36.dp else 25.dp
    Box(Modifier.fillMaxWidth().height(46.dp), contentAlignment = Alignment.CenterStart) {
        Text(
            mhz,
            color = Nord0,
            fontSize = with(LocalDensity.current) { size.toSp() },
            fontWeight = FontWeight.Bold,
            style = LocalTextStyle.current.copy(fontFeatureSettings = "tnum"),
            maxLines = 1,
            softWrap = false,
        )
    }
}

/** Touching MAIN or SUB moves MAIN, as on the radio. */
@Composable
private fun SideHeader(id: SideId, side: Side, main: Boolean, send: (String) -> Unit) {
    val makeMain = if (main) {
        Modifier
    } else {
        Modifier
            .clickable(role = Role.Button) { send("main ${id.letter}") }
            .semantics { contentDescription = "Make side ${id.name} main" }
    }
    Row(
        modifier = makeMain.fillMaxWidth().height(44.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        LcdTag(if (main) "${id.name} MAIN" else "${id.name} SUB", filled = main)
        Spacer(Modifier.weight(1f))
        LcdText(place(side), bold = true)
    }
}

private fun place(side: Side) = when (side.mode) {
    "vfo" -> "VFO"
    "memory" -> side.memory.ifEmpty { side.channel?.toString().orEmpty() }
    "aprs" -> "APRS"
    else -> ""
}

/** What the radio shows as icons: mode, shift, tone, power. */
private fun settingsLine(side: Side): String = listOfNotNull(
    side.oper?.uppercase(),
    when (side.duplex) {
        "minus" -> "DUP−"
        "plus" -> "DUP+"
        else -> null
    },
    side.tone?.takeIf { it != "off" }?.uppercase(),
    side.power?.uppercase(),
).joinToString("  ").ifEmpty { " " }

@Composable
private fun LcdText(text: String, bold: Boolean = false) {
    Text(
        text,
        color = Nord0,
        style = MaterialTheme.typography.labelMedium,
        fontWeight = if (bold) FontWeight.Bold else FontWeight.Medium,
        maxLines = 1,
        overflow = TextOverflow.Ellipsis,
    )
}

@Composable
private fun SignalBars(signal: Int, modifier: Modifier) {
    val lit = ceil(signal / SIGNAL_MAX * SIGNAL_BARS).toInt()
    Canvas(modifier) {
        val step = size.width / SIGNAL_BARS
        repeat(SIGNAL_BARS) { i ->
            val tall = size.height * (SHORTEST_BAR + (1 - SHORTEST_BAR) * i / (SIGNAL_BARS - 1))
            drawRect(
                Nord0,
                topLeft = Offset(i * step, size.height - tall),
                size = Size(step * BAR_WIDTH, tall),
                alpha = if (i < lit) 1f else EMPTY_BAR,
            )
        }
    }
}

/** The radio's own bar for the MAIN side. A dimmed key could transmit or overwrite a memory. */
@Composable
private fun SoftKeys(control: ControlState, send: (String) -> Unit) {
    val hold = control.pending.any { it == "back" || it.startsWith("press ") }
    val bar = control.keys
    Row(
        modifier = Modifier.fillMaxWidth().heightIn(min = 48.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        if (bar != null) {
            LcdKey(bar.page.ifEmpty { "F" }, Modifier.weight(1f), filled = true, enabled = !hold) { send("press F") }
            bar.keys.forEach { key ->
                LcdKey(key.label, Modifier.weight(1f), enabled = key.press && !hold) { send("press ${key.label}") }
            }
        } else {
            val away = control.keysProblem ?: return@Row
            Box(Modifier.weight(1f)) {
                LcdText(if (away == "not_home") "Another screen is open on the radio" else whyText(away))
            }
            if (away == "not_home") LcdKey("BACK", Modifier.width(72.dp), enabled = !hold) { send("back") }
        }
    }
}
