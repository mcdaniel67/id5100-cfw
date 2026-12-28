package com.ni7o.id5100.ui.control

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Slider
import androidx.compose.material3.SliderDefaults
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.LEVEL_MAX
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.Tile
import kotlin.math.roundToInt

private const val MOST_SEGMENTS = 4
private val TITLE_WIDTH = 96.dp

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun Sheet(onClose: () -> Unit, spacing: Dp, content: @Composable ColumnScope.() -> Unit) {
    ModalBottomSheet(
        onDismissRequest = onClose,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true),
    ) {
        Column(
            modifier = Modifier
                .verticalScroll(rememberScrollState())
                .padding(start = 16.dp, end = 16.dp, bottom = 16.dp),
            verticalArrangement = Arrangement.spacedBy(spacing),
            content = content,
        )
    }
}

/** Everything of one side that is not on the page itself. It stays open, so several can be changed. */
@Composable
fun SettingsSheet(id: SideId, tiles: List<Tile>, pending: List<String>, send: (String) -> Unit, onClose: () -> Unit) {
    Sheet(onClose, spacing = 4.dp) {
        Text("Side ${id.name}", style = MaterialTheme.typography.titleLarge)
        tiles.forEach { tile ->
            val waiting = pending.any { it.startsWith("${tile.verb} ${id.letter} ") }
            SettingRow(id, tile, !waiting) { send(tile.request(id, it)) }
        }
    }
}

@Composable
private fun SettingRow(id: SideId, tile: Tile, enabled: Boolean, choose: (String) -> Unit) {
    Row(modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp), verticalAlignment = Alignment.CenterVertically) {
        when (tile) {
            is Tile.Pick -> {
                val few = tile.choices.size <= MOST_SEGMENTS
                val plain = !few || tile.choices.any { it.label == tile.text }
                Title(tile.title, if (plain) null else tile.text)
                if (few) Segments(tile, enabled, choose) else LongPick(tile, enabled, choose)
            }
            is Tile.Switch -> {
                Text(tile.title, modifier = Modifier.weight(1f))
                Switch(
                    checked = tile.on,
                    onCheckedChange = { choose(if (it) "on" else "off") },
                    modifier = Modifier.semantics { contentDescription = tile.title },
                    enabled = enabled,
                    colors = SwitchDefaults.colors(
                        uncheckedThumbColor = MaterialTheme.colorScheme.onSurfaceVariant,
                        uncheckedBorderColor = MaterialTheme.colorScheme.onSurfaceVariant,
                    ),
                )
            }
            is Tile.Level -> LevelSlider(id, tile, enabled, Modifier.weight(1f), choose)
        }
    }
}

@Composable
private fun Title(title: String, detail: String?) {
    Column(Modifier.width(TITLE_WIDTH)) {
        Text(title)
        if (detail != null) Text(detail, style = MaterialTheme.typography.bodySmall)
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun Segments(tile: Tile.Pick, enabled: Boolean, choose: (String) -> Unit) {
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
        tile.choices.forEachIndexed { i, choice ->
            SegmentedButton(
                selected = choice.value == tile.value,
                onClick = { if (choice.value != tile.value) choose(choice.value) },
                shape = SegmentedButtonDefaults.itemShape(i, tile.choices.size),
                enabled = enabled,
                icon = {},
            ) {
                Text( // large text may use the button's margin
                    choice.label,
                    style = MaterialTheme.typography.labelMedium,
                    overflow = TextOverflow.Visible,
                    maxLines = 1,
                    softWrap = false,
                )
            }
        }
    }
}

@Composable
private fun LongPick(tile: Tile.Pick, enabled: Boolean, choose: (String) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box(Modifier.fillMaxWidth()) {
        OutlinedButton(onClick = { open = true }, modifier = Modifier.fillMaxWidth(), enabled = enabled) {
            Text(tile.text)
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            tile.choices.forEach { choice ->
                DropdownMenuItem(
                    text = { Text(choice.label + if (choice.value == tile.value) "  ✓" else "") },
                    onClick = {
                        open = false
                        choose(choice.value)
                    },
                )
            }
        }
    }
}

/** While it is dragged it shows the finger's value; otherwise only what the radio says. */
@Composable
fun LevelSlider(id: SideId, tile: Tile.Level, enabled: Boolean, modifier: Modifier, choose: (String) -> Unit) {
    var dragged by remember { mutableStateOf<Float?>(null) }
    Column(modifier) {
        Row {
            Text(tile.title, modifier = Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
            Text("${dragged?.roundToInt() ?: tile.value}", style = MaterialTheme.typography.labelLarge)
        }
        Slider(
            value = dragged ?: tile.value.toFloat(),
            onValueChange = { dragged = it },
            onValueChangeFinished = {
                dragged?.roundToInt()?.takeIf { it != tile.value }?.let { choose("$it") }
                dragged = null
            },
            enabled = enabled,
            valueRange = 0f..LEVEL_MAX.toFloat(),
            colors = SliderDefaults.colors(inactiveTrackColor = MaterialTheme.colorScheme.outline),
            modifier = Modifier.semantics { contentDescription = "${tile.title}, side ${id.name}" },
        )
    }
}
