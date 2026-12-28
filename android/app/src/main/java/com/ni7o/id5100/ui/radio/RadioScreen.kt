package com.ni7o.id5100.ui.radio

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.Card
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.HeardStation
import com.ni7o.id5100.domain.RadioLink
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.ago
import com.ni7o.id5100.ui.connectionColor
import com.ni7o.id5100.ui.connectionText
import com.ni7o.id5100.ui.duration
import com.ni7o.id5100.ui.kindText
import com.ni7o.id5100.ui.linkText
import com.ni7o.id5100.ui.mainText
import com.ni7o.id5100.ui.rememberWithBluetooth
import com.ni7o.id5100.ui.sidesText

@Suppress("LongParameterList") // state, clock and the ways out, as Compose screens have
@Composable
fun RadioScreen(
    state: RadioScreenState,
    nowMs: Long,
    onIntent: (RadioIntent) -> Unit,
    onOpen: (String) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Scaffold(modifier = modifier, topBar = { BackTopBar(state.radio?.name.orEmpty(), onBack) }) { padding ->
        LazyColumn(modifier = Modifier.fillMaxSize().padding(padding)) {
            item { StatusCard(state, nowMs, onIntent) }
            item { HeardHeader(state, onIntent) }
            items(state.heard, key = { it.name }) { StationRow(it, nowMs, onOpen) }
        }
    }
}

@Composable
private fun StatusCard(state: RadioScreenState, nowMs: Long, onIntent: (RadioIntent) -> Unit) {
    val bridge = state.bridge
    val offline = bridge.connection is Connection.Offline
    Card(modifier = Modifier.fillMaxWidth().padding(16.dp)) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            LinkChoice(state, onIntent)
            Fact(
                "Bridge",
                connectionText(bridge, state.radio?.lastContactMs, nowMs),
                connectionColor(bridge.connection),
            )
            if ((bridge.connection as? Connection.Offline)?.needsPermission == true) AllowBluetooth()
            Fact("Radio", mainText(bridge, nowMs))
            if (!offline) Fact("Sides", sidesText(bridge.radio))
            (bridge.status?.version ?: state.radio?.lastVersion)?.let { Fact("Build", it) }
            bridge.status?.takeIf { !offline }?.let { status ->
                Fact("Up", duration(status.uptimeMs + nowMs - bridge.statusAtMs))
                status.rssi?.let { Fact("Wi-Fi", "$it dBm") }
                status.phoneOnBluetooth?.let { Fact("Bluetooth", if (it) "Phone connected" else "No phone") }
            }
            if (bridge.missed > 0) {
                Fact("Skipped", "${bridge.missed} missed, or ship reports replaced by newer ones")
            }
            if (state.unreadable > 0) Fact("Unreadable", "${state.unreadable} packets")
        }
    }
}

/** Only a radio known both ways has a choice. */
@Composable
private fun LinkChoice(state: RadioScreenState, onIntent: (RadioIntent) -> Unit) {
    val radio = state.radio ?: return
    if (radio.address == null || radio.bluetooth == null) return Fact("Link", linkText(radio.link))
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        for (bluetooth in listOf(false, true)) {
            FilterChip(
                selected = (radio.link is RadioLink.Bluetooth) == bluetooth,
                onClick = { onIntent(RadioIntent.UseBluetooth(bluetooth)) },
                label = { Text(if (bluetooth) "Bluetooth" else "Wi-Fi") },
            )
        }
    }
}

/** Nothing to do afterwards: the next try to connect finds the permission. */
@Composable
private fun AllowBluetooth() {
    TextButton(onClick = rememberWithBluetooth { }) { Text("Allow Bluetooth") }
}

@Composable
private fun Fact(label: String, value: String, color: Color = Color.Unspecified) {
    Row {
        Text(
            label,
            modifier = Modifier.width(96.dp),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
        Text(value, style = MaterialTheme.typography.bodyMedium, color = color)
    }
}

@Composable
private fun HeardHeader(state: RadioScreenState, onIntent: (RadioIntent) -> Unit) {
    Column(modifier = Modifier.padding(horizontal = 16.dp)) {
        Text("Last Heard", style = MaterialTheme.typography.titleMedium)
        if (state.bridge.connection is Connection.Offline && state.heard.isNotEmpty()) {
            Text("From before the bridge dropped", style = MaterialTheme.typography.bodySmall)
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            for (ships in listOf(false, true)) {
                FilterChip(
                    selected = state.ships == ships,
                    onClick = { onIntent(RadioIntent.ShowShips(ships)) },
                    label = { Text(if (ships) "Ships" else "Stations") },
                )
            }
        }
        if (state.heard.isEmpty()) {
            Text(
                if (state.ships) "No ships heard yet" else "No stations heard yet",
                modifier = Modifier.padding(vertical = 16.dp),
            )
        }
    }
}

@Composable
private fun StationRow(station: HeardStation, nowMs: Long, onOpen: (String) -> Unit) {
    Column(modifier = Modifier.clickable { onOpen(station.name) }) {
        Row(modifier = Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, top = 12.dp)) {
            Text(station.name, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
            Text(
                "${ago(nowMs, station.latest.heardAtMs)} · ${station.count}×",
                style = MaterialTheme.typography.bodyMedium,
            )
        }
        val report = station.latest.report
        Text(
            report?.comment?.ifEmpty { null } ?: report?.let { kindText(it.kind) }.orEmpty(),
            modifier = Modifier.padding(start = 16.dp, end = 16.dp, bottom = 12.dp),
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
        )
        HorizontalDivider()
    }
}
