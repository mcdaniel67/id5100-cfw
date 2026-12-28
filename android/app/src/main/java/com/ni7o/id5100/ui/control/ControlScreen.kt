package com.ni7o.id5100.ui.control

import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Star
import androidx.compose.material.icons.outlined.StarBorder
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.RadioLink
import com.ni7o.id5100.domain.RadioStatus
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.Tile
import com.ni7o.id5100.domain.mhz
import com.ni7o.id5100.domain.tiles
import com.ni7o.id5100.ui.BackTopBar

/** The radio's head: the display, and under each half that side's DIAL and VOL. The rest is a touch further away. */
@Composable
fun ControlScreen(
    state: ControlScreenState,
    onIntent: (ControlIntent) -> Unit,
    onDisplay: () -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val control = state.control
    val status = control.status?.takeIf { it.remote }
    val send = { request: String -> onIntent(ControlIntent.Send(request)) }
    var keypad by rememberSaveable { mutableStateOf<SideId?>(null) }
    var settings by rememberSaveable { mutableStateOf<SideId?>(null) }
    Scaffold(modifier = modifier, topBar = { BackTopBar(state.radio?.name.orEmpty(), onBack) }) { padding ->
        Column(
            modifier = Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(12.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Lcd(control, send, onFrequency = { keypad = it })
            if (status != null) {
                Row(horizontalArrangement = Arrangement.spacedBy(20.dp)) {
                    SideId.entries.forEach { id ->
                        SideControls(id, status, control.pending, Modifier.weight(1f), send) { settings = id }
                    }
                }
                Favorites(state.favorites, status, onIntent)
            }
            if (state.radio?.link is RadioLink.Wifi) {
                TextButton(onClick = onDisplay, modifier = Modifier.align(Alignment.CenterHorizontally)) {
                    Text("Radio screen and companion apps")
                }
            }
        }
    }
    if (status == null) return
    keypad?.let { id -> KeypadSheet(id, send) { keypad = null } }
    settings?.let { id ->
        SettingsSheet(id, tiles(status, id).filter { it.verb != "volume" }, control.pending, send) { settings = null }
    }
}

@Suppress("LongParameterList") // one side's part of the page
@Composable
private fun SideControls(
    id: SideId,
    status: RadioStatus,
    pending: List<String>,
    modifier: Modifier,
    send: (String) -> Unit,
    onSettings: () -> Unit,
) {
    val side = status.side(id) ?: return
    Column(modifier, verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Dial(id, side, pending.isNotEmpty(), send)
        side.volume?.let { volume ->
            val tile = Tile.Level("volume", "Volume", volume)
            val waiting = pending.any { it.startsWith("volume ${id.letter} ") }
            LevelSlider(id, tile, !waiting, Modifier.fillMaxWidth()) { send(tile.request(id, it)) }
        }
        OutlinedButton(onClick = onSettings, modifier = Modifier.fillMaxWidth()) { Text("${id.name} settings") }
    }
}

/** The star keeps what MAIN is on; a favorite tunes MAIN. */
@Composable
private fun Favorites(favorites: List<Favorite>, status: RadioStatus, onIntent: (ControlIntent) -> Unit) {
    val now = status.side(status.main)?.favorite
    if (now == null && favorites.isEmpty()) return
    Row(verticalAlignment = Alignment.CenterVertically) {
        if (now != null) {
            val starred = favorites.any { it.sameAs(now) }
            IconButton(onClick = { onIntent(ControlIntent.ToggleFavorite(now)) }) {
                Icon(
                    if (starred) Icons.Default.Star else Icons.Outlined.StarBorder,
                    contentDescription = if (starred) "Remove from favorites" else "Add to favorites",
                    tint = MaterialTheme.colorScheme.primary,
                )
            }
        }
        if (favorites.isEmpty()) {
            Text(
                "Star what MAIN is on to keep it here",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            favorites.forEach { favorite ->
                FilterChip(
                    selected = now?.sameAs(favorite) == true,
                    onClick = { onIntent(ControlIntent.Send(favorite.request(status.main))) },
                    label = { Text(favorite.name.ifEmpty { mhz(favorite.hz) }) },
                )
            }
        }
    }
}
