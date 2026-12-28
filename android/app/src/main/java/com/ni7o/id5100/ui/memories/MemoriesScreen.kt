package com.ni7o.id5100.ui.memories

import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.CreateDocument
import androidx.activity.result.contract.ActivityResultContracts.OpenDocument
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material.icons.filled.Star
import androidx.compose.material.icons.outlined.StarBorder
import androidx.compose.material3.Button
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Choice
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.findMemories
import com.ni7o.id5100.domain.mhz
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.ChoiceMenu
import com.ni7o.id5100.ui.theme.NordOrange
import java.time.LocalDate

@Composable
fun MemoriesScreen(
    state: MemoriesState,
    onIntent: (MemoriesIntent) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    LaunchedEffect(Unit) { onIntent(MemoriesIntent.Open) }
    when {
        state.editor != null -> MemoryEditorPage(state.editor, state.memories.orEmpty(), onIntent, modifier)
        state.transfer != null -> TransferPage(state.transfer, onIntent, modifier)
        else -> MemoryList(state, onIntent, onBack, modifier)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun MemoryList(
    state: MemoriesState,
    onIntent: (MemoriesIntent) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    val all = state.memories.orEmpty()
    val ready = !state.loading && state.memories != null && !state.truncated
    val pick = rememberLauncherForActivityResult(OpenDocument()) { uri ->
        if (uri != null) onIntent(MemoriesIntent.ReadBackup(uri.toString()))
    }
    Scaffold(modifier = modifier, topBar = { BackTopBar("${state.radioName} memories", onBack) }) { padding ->
        Column(modifier = Modifier.fillMaxSize().padding(padding).padding(horizontal = 16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = state.search,
                    onValueChange = { onIntent(MemoriesIntent.Search(it)) },
                    modifier = Modifier.weight(1f),
                    label = { Text("name, A73 or 146.5") },
                    singleLine = true,
                )
                BankMenu(state.bank, all, onIntent)
            }
            FlowRow {
                TextButton(onClick = { onIntent(MemoriesIntent.Reload) }, enabled = !state.loading) { Text("Reload") }
                TextButton(onClick = { onIntent(MemoriesIntent.Add) }, enabled = ready) { Text("Add") }
                TextButton(onClick = { onIntent(MemoriesIntent.Backup) }, enabled = ready) { Text("Back up") }
                val open = { pick.launch(arrayOf("text/*", "application/*")) }
                TextButton(onClick = open, enabled = ready) { Text("Restore") }
                state.undo?.let {
                    TextButton(onClick = { onIntent(MemoriesIntent.UndoLast) }) { Text("Undo ${it.label}") }
                }
            }
            state.note?.let { Text(it, color = NordOrange) }
            val shown = findMemories(all, state.search, state.bank)
            when {
                state.loading -> Text("Reading… ${all.size}")
                state.memories != null && all.isEmpty() -> Text("No memories programmed")
                shown.isEmpty() && all.isNotEmpty() -> Text("Nothing matches")
                state.truncated -> Text("The bridge is out of memory, so the last ones are missing")
            }
            LazyColumn {
                items(shown, key = { it.channel }) { MemoryRow(it, state.favorites, onIntent) }
            }
        }
    }
}

private fun bankName(bank: Char?) = if (bank == null) "All banks" else "Bank $bank"

@Composable
private fun BankMenu(bank: Char?, all: List<MemoryEntry>, onIntent: (MemoriesIntent) -> Unit) {
    val count = all.mapNotNull { it.bank }.groupingBy { it }.eachCount().toSortedMap()
    val choices = listOf(Choice("", bankName(null))) +
        count.map { Choice("${it.key}", "${bankName(it.key)} (${it.value})") }
    ChoiceMenu(bankName(bank), choices) { onIntent(MemoriesIntent.Bank(it.firstOrNull())) }
}

@Composable
private fun MemoryRow(memory: MemoryEntry, favorites: List<Favorite>, onIntent: (MemoriesIntent) -> Unit) {
    val title = memory.name.ifEmpty { mhz(memory.hz) }
    val starred = favorites.any { it.channel == memory.channel }
    Row(modifier = Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Column(modifier = Modifier.weight(1f).padding(vertical = 6.dp)) {
            Text(title, style = MaterialTheme.typography.titleMedium)
            Text(
                "${memory.memory.ifEmpty { "${memory.channel}" }} · ${mhz(memory.hz)}",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        IconButton(onClick = { onIntent(MemoriesIntent.ToggleFavorite(memory)) }) {
            Icon(
                if (starred) Icons.Default.Star else Icons.Outlined.StarBorder,
                contentDescription = if (starred) "Unstar $title" else "Star $title",
            )
        }
        IconButton(onClick = { onIntent(MemoriesIntent.Edit(memory.channel)) }) {
            Icon(Icons.Default.Edit, contentDescription = "Edit $title")
        }
        SideId.entries.forEach { side ->
            TextButton(onClick = { onIntent(MemoriesIntent.Tune(side, memory)) }) { Text(side.name) }
        }
    }
    HorizontalDivider()
}

@Composable
private fun TransferPage(transfer: Transfer, onIntent: (MemoriesIntent) -> Unit, modifier: Modifier = Modifier) {
    val leave = { onIntent(MemoriesIntent.StopTransfer) }
    val save = rememberLauncherForActivityResult(CreateDocument("text/csv")) { uri ->
        if (uri != null) onIntent(MemoriesIntent.SaveBackup(uri.toString()))
    }
    BackHandler(onBack = leave)
    Scaffold(modifier = modifier, topBar = { BackTopBar(transfer.title, leave) }) { padding ->
        Column(
            modifier = Modifier.fillMaxSize().padding(padding).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text(transfer.note)
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                TextButton(onClick = leave) { Text(if (transfer.running) "Stop" else "Close") }
                if (transfer.file != null && !transfer.running) {
                    Button(onClick = { save.launch("id5100-memories-${LocalDate.now()}.csv") }) { Text("Save file") }
                }
                if (transfer.restore.isNotEmpty() && !transfer.running) {
                    Button(onClick = { onIntent(MemoriesIntent.WriteRestore) }) { Text("Write to radio") }
                }
            }
            LazyColumn {
                items(transfer.lines) {
                    Text(it, modifier = Modifier.padding(vertical = 6.dp))
                    HorizontalDivider()
                }
            }
        }
    }
}
