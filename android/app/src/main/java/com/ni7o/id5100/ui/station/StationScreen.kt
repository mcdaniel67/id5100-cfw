package com.ni7o.id5100.ui.station

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.AprsPosition
import com.ni7o.id5100.domain.Packet
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.ago
import com.ni7o.id5100.ui.kindText
import java.text.DateFormat
import java.util.Date
import java.util.Locale

@Composable
fun StationScreen(state: StationState, nowMs: Long, onBack: () -> Unit, modifier: Modifier = Modifier) {
    Scaffold(modifier = modifier, topBar = { BackTopBar(state.station, onBack) }) { padding ->
        SelectionContainer {
            LazyColumn(modifier = Modifier.fillMaxSize().padding(padding).padding(horizontal = 16.dp)) {
                item {
                    Text(
                        "Heard by ${state.radioName}" + if (state.offline) ", which is offline now" else "",
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    state.packets.firstOrNull()?.let { LatestPacket(it, nowMs) }
                }
                val earlier = state.packets.drop(1)
                if (earlier.isNotEmpty()) {
                    item { Text("Earlier packets", style = MaterialTheme.typography.titleMedium) }
                }
                items(earlier, key = { it.id }) {
                    Column(modifier = Modifier.padding(vertical = 8.dp)) {
                        Text(ago(nowMs, it.heardAtMs), style = MaterialTheme.typography.bodySmall)
                        Mono(it.line)
                    }
                    HorizontalDivider()
                }
            }
        }
    }
}

@Composable
private fun LatestPacket(packet: Packet, nowMs: Long) {
    val frame = packet.frame
    val report = packet.report
    Column(modifier = Modifier.padding(vertical = 8.dp)) {
        val time = DateFormat.getDateTimeInstance().format(Date(packet.heardAtMs))
        Detail("Heard", "${ago(nowMs, packet.heardAtMs)}, $time")
        if (report != null) {
            Detail("Type", kindText(report.kind))
            if (report.comment.isNotEmpty()) Detail("Text", report.comment)
            report.position?.let {
                Detail("Position", coordinates(it))
                if (it.speedKmh != null) Detail("Moving", "${it.speedKmh} km/h, ${it.courseDegrees}°")
            }
        }
        if (frame != null) {
            Detail("From", report?.sender ?: frame.source)
            Detail("To", frame.destination)
            if (frame.path.isNotEmpty()) Detail("Path", frame.path)
        }
        Label("Packet ${packet.seq}")
        Mono(packet.line)
        Label("Bytes")
        Mono(packet.hex)
    }
}

/** Bytes that are not printable are shown as dots; the hex dump has them. */
private val Packet.line: String
    get() = frame?.tnc2?.map { if (it in ' '..'~') it else '·' }?.joinToString("") ?: hex

private fun coordinates(position: AprsPosition) =
    "%.5f, %.5f".format(Locale.ROOT, position.latitude, position.longitude)

@Composable
private fun Label(text: String) = Text(
    text,
    modifier = Modifier.padding(top = 8.dp),
    style = MaterialTheme.typography.labelMedium,
    color = MaterialTheme.colorScheme.onSurfaceVariant,
)

@Composable
private fun Detail(label: String, value: String) {
    Label(label)
    Text(value)
}

@Composable
private fun Mono(text: String) =
    Text(text, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
