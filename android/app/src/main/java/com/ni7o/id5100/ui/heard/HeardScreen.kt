package com.ni7o.id5100.ui.heard

import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Card
import androidx.compose.material3.FilterChip
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Heard
import com.ni7o.id5100.domain.inDistress
import com.ni7o.id5100.domain.shipFlag
import com.ni7o.id5100.domain.shipLookupUrl
import com.ni7o.id5100.domain.symbolOf
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.ago
import com.ni7o.id5100.ui.theme.NordOrange
import com.ni7o.id5100.ui.theme.NordRed

private const val HOURS_12 = 12
private const val HOURS_24 = 24
private const val HOURS_WEEK = 168
private val HOURS = listOf(1 to "1 h", HOURS_12 to "12 h", HOURS_24 to "24 h", HOURS_WEEK to "7 d")

/** A ship silent this long has probably moved. */
const val SHIP_OLD_MS = 600_000L

@Suppress("LongParameterList") // state, clock and the ways out, as Compose screens have
@Composable
fun HeardScreen(
    state: HeardState,
    nowMs: Long,
    onIntent: (HeardIntent) -> Unit,
    onOpen: (Heard) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
    map: @Composable (HeardState, Long, (String?) -> Unit) -> Unit = { s, now, select -> HeardMap(s, now, select) },
) {
    val choices = state.choices
    Scaffold(modifier = modifier, topBar = { BackTopBar(state.radioName, onBack) }) { padding ->
        Column(modifier = Modifier.fillMaxSize().padding(padding)) {
            Choices(state, onIntent)
            if (choices.ships) ShipTuning(choices, onIntent)
            Box(modifier = Modifier.weight(1f)) {
                when (choices.view) {
                    HeardView.Map -> map(state, nowMs) { onIntent(HeardIntent.Select(it)) }
                    HeardView.List -> HeardList(state, nowMs, onOpen)
                    HeardView.Raw -> RawList(state, nowMs)
                }
                val selected = state.heard.firstOrNull { it.name == choices.selected }
                if (choices.view == HeardView.Map && selected != null) {
                    SelectedCard(selected, nowMs, onIntent, onOpen, Modifier.align(Alignment.BottomCenter))
                }
            }
        }
    }
    if (choices.askForget) ForgetDialog(choices.ships, onIntent)
}

@Composable
private fun Choices(state: HeardState, onIntent: (HeardIntent) -> Unit) {
    val choices = state.choices
    val chips = Modifier.horizontalScroll(rememberScrollState()).padding(horizontal = 12.dp)
    Row(modifier = chips, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        for (ships in listOf(false, true)) {
            val label = if (ships) "Ships" else "Stations"
            FilterChip(choices.ships == ships, { onIntent(HeardIntent.Ships(ships)) }, { Text(label) })
        }
        HeardView.entries.forEach { view ->
            FilterChip(choices.view == view, { onIntent(HeardIntent.View(view)) }, { Text(view.name) })
        }
    }
    Row(chips, Arrangement.spacedBy(6.dp), Alignment.CenterVertically) {
        HOURS.forEach { (hours, label) ->
            val on = choices.filter.hours == hours
            FilterChip(on, { onIntent(HeardIntent.Hours(if (on) null else hours)) }, { Text(label) })
        }
        TextButton(onClick = { onIntent(HeardIntent.AskForget) }) { Text("Forget") }
    }
    OutlinedTextField(
        value = choices.filter.text,
        onValueChange = { onIntent(HeardIntent.Search(it)) },
        modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp),
        singleLine = true,
        label = {
            val what = if (choices.ships) "Name or number" else "Callsign"
            Text("$what · ${state.heard.size} of ${state.total}")
        },
    )
}

@Composable
private fun ShipTuning(choices: HeardChoices, onIntent: (HeardIntent) -> Unit) {
    choices.note?.let { Text(it, modifier = Modifier.padding(horizontal = 16.dp), color = NordOrange) }
    Row(modifier = Modifier.padding(horizontal = 8.dp)) {
        TextButton(onClick = { onIntent(HeardIntent.ListenForShips(true)) }, enabled = !choices.tuning) {
            Text("Listen for ships")
        }
        TextButton(onClick = { onIntent(HeardIntent.ListenForShips(false)) }, enabled = !choices.tuning) {
            Text("Back to APRS")
        }
    }
    Text(
        "Not for navigation",
        modifier = Modifier.padding(horizontal = 16.dp),
        style = MaterialTheme.typography.bodySmall,
    )
}

@Composable
private fun HeardList(state: HeardState, nowMs: Long, onOpen: (Heard) -> Unit) {
    val ships = state.choices.ships
    if (state.heard.isEmpty()) {
        val filtered = state.choices.filter.hours != null || state.choices.filter.text.isNotBlank()
        val text = when {
            filtered -> "Nothing matches the filter"
            ships -> "No ships in the last hour. A moving ship reports every few seconds, " +
                "one at anchor every three minutes."
            else -> "No stations heard yet"
        }
        Text(text, modifier = Modifier.padding(16.dp))
    }
    LazyColumn {
        items(state.heard, key = { it.name }) { heard ->
            val old = ships && nowMs - heard.lastMs > SHIP_OLD_MS
            Column(modifier = Modifier.clickable { onOpen(heard) }.alpha(if (old) OLD_ALPHA else 1f)) {
                HeardLines(heard, nowMs, Modifier.padding(horizontal = 16.dp, vertical = 8.dp))
                HorizontalDivider()
            }
        }
    }
}

private const val OLD_ALPHA = 0.5f

@Composable
private fun HeardLines(heard: Heard, nowMs: Long, modifier: Modifier = Modifier) {
    val ship = heard.ship
    val color = if (ship != null && inDistress(heard.name, ship)) NordRed else Color.Unspecified
    Column(modifier = modifier) {
        val sign = if (ship != null) shipFlag(heard.name) else symbolOf(heard.position)
        Text("$sign ${heard.title}".trim(), style = MaterialTheme.typography.titleMedium, color = color)
        val number = heard.name.takeIf { ship != null && it != heard.title }
        val line = listOfNotNull(number, ship?.line ?: heard.comment.ifEmpty { null }).joinToString(" · ")
        if (line.isNotEmpty()) Text(line, maxLines = 2, overflow = TextOverflow.Ellipsis)
        val speed = heard.position?.takeIf { ship == null }?.speedKmh
            ?.let { " · $it km/h ${heard.position.courseDegrees}°" }
        Text(
            "${ago(nowMs, heard.lastMs)} · ${heard.count}×${speed.orEmpty()}",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

@Composable
private fun RawList(state: HeardState, nowMs: Long) {
    if (state.raw.isEmpty()) Text("No packets match", modifier = Modifier.padding(16.dp))
    LazyColumn {
        items(state.raw, key = { it.id }) { packet ->
            Column(modifier = Modifier.padding(horizontal = 16.dp, vertical = 6.dp)) {
                Text(ago(nowMs, packet.heardAtMs), style = MaterialTheme.typography.bodySmall)
                val line = packet.frame?.tnc2?.map { if (it in ' '..'~') it else '·' }?.joinToString("") ?: packet.hex
                Text(line, fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
            }
            HorizontalDivider()
        }
    }
}

@Composable
private fun SelectedCard(
    heard: Heard,
    nowMs: Long,
    onIntent: (HeardIntent) -> Unit,
    onOpen: (Heard) -> Unit,
    modifier: Modifier = Modifier,
) {
    val browser = LocalUriHandler.current
    Card(modifier = modifier.fillMaxWidth().padding(12.dp)) {
        HeardLines(heard, nowMs, Modifier.padding(start = 16.dp, end = 16.dp, top = 12.dp))
        Row {
            TextButton(onClick = { onOpen(heard) }) { Text("Packets") }
            shipLookupUrl(heard.name)?.takeIf { heard.ship != null }?.let { url ->
                TextButton(onClick = { browser.openUri(url) }) { Text("MarineTraffic") }
            }
            TextButton(onClick = { onIntent(HeardIntent.Select(null)) }) { Text("Close") }
        }
    }
}

@Composable
private fun ForgetDialog(ships: Boolean, onIntent: (HeardIntent) -> Unit) {
    val what = if (ships) "ships" else "stations"
    AlertDialog(
        onDismissRequest = { onIntent(HeardIntent.Dismiss) },
        title = { Text("Forget all $what?") },
        text = { Text("This deletes this radio's $what and their packets from this phone.") },
        confirmButton = { TextButton(onClick = { onIntent(HeardIntent.Forget) }) { Text("Forget them") } },
        dismissButton = { TextButton(onClick = { onIntent(HeardIntent.Dismiss) }) { Text("Cancel") } },
    )
}
