package com.ni7o.id5100.ui.radios

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Radio
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.connectionColor
import com.ni7o.id5100.ui.connectionText
import com.ni7o.id5100.ui.linkText
import com.ni7o.id5100.ui.rememberWithBluetooth

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun RadiosScreen(
    state: RadiosState,
    nowMs: Long,
    onIntent: (RadiosIntent) -> Unit,
    onOpen: (Long) -> Unit,
    modifier: Modifier = Modifier,
) {
    if (state.editor != null) {
        EditorPage(state.editor, onIntent, modifier)
        return
    }
    Scaffold(
        modifier = modifier,
        topBar = { TopAppBar(title = { Text("Radios") }) },
        floatingActionButton = {
            FloatingActionButton(onClick = { onIntent(RadiosIntent.Add) }) {
                Icon(Icons.Default.Add, contentDescription = "Add radio")
            }
        },
    ) { padding ->
        if (!state.loading && state.radios.isEmpty()) {
            Text(
                "Add a radio by its modchip's address, or find it over Bluetooth. " +
                    "The radio shows the address under MENU > Modchip.",
                modifier = Modifier.padding(padding).padding(16.dp),
            )
        }
        LazyColumn(
            modifier = Modifier.fillMaxSize().padding(padding),
            contentPadding = PaddingValues(16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            items(state.radios, key = { it.radio.id }) { RadioRow(it, nowMs, onIntent, onOpen) }
        }
    }
    state.deleting?.let { DeleteDialog(it, onIntent) }
}

@Composable
private fun RadioRow(card: RadioCard, nowMs: Long, onIntent: (RadiosIntent) -> Unit, onOpen: (Long) -> Unit) {
    val radio = card.radio
    Card(modifier = Modifier.fillMaxWidth().clickable { onOpen(radio.id) }) {
        Row(modifier = Modifier.padding(start = 16.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(modifier = Modifier.weight(1f).padding(vertical = 12.dp)) {
                Text(radio.name, style = MaterialTheme.typography.titleMedium)
                Text(linkText(radio.link), style = MaterialTheme.typography.bodyMedium)
                Text(
                    connectionText(card.bridge, radio.lastContactMs, nowMs),
                    style = MaterialTheme.typography.bodyMedium,
                    color = connectionColor(card.bridge.connection),
                )
            }
            IconButton(onClick = { onIntent(RadiosIntent.Edit(radio)) }) {
                Icon(Icons.Default.Edit, contentDescription = "Change ${radio.name}")
            }
            IconButton(onClick = { onIntent(RadiosIntent.AskDelete(radio)) }) {
                Icon(Icons.Default.Delete, contentDescription = "Delete ${radio.name}")
            }
        }
    }
}

/** A page, not a dialog, so the keyboard has room. */
@Composable
private fun EditorPage(editor: RadioEditor, onIntent: (RadiosIntent) -> Unit, modifier: Modifier = Modifier) {
    val leave = { onIntent(RadiosIntent.Dismiss) }
    BackHandler(onBack = leave)
    Scaffold(
        modifier = modifier,
        topBar = { BackTopBar(if (editor.id == null) "Add radio" else "Change radio", onBack = leave) },
    ) { padding ->
        Column(
            modifier = Modifier.fillMaxSize().padding(padding).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            OutlinedTextField(
                value = editor.name,
                onValueChange = { onIntent(RadiosIntent.SetName(it)) },
                modifier = Modifier.fillMaxWidth(),
                label = { Text("Name") },
                singleLine = true,
            )
            OutlinedTextField(
                value = editor.address,
                onValueChange = { onIntent(RadiosIntent.SetAddress(it)) },
                modifier = Modifier.fillMaxWidth(),
                label = { Text("Address") },
                singleLine = true,
                isError = editor.error != null,
                supportingText = { Text(editor.error ?: "Shown at the radio under MENU > Modchip") },
                keyboardOptions = KeyboardOptions(autoCorrectEnabled = false, keyboardType = KeyboardType.Uri),
            )
            BluetoothPart(editor, onIntent)
            Button(onClick = { onIntent(RadiosIntent.Save) }) { Text("Save") }
        }
    }
}

@Composable
private fun BluetoothPart(editor: RadioEditor, onIntent: (RadiosIntent) -> Unit) {
    if (editor.bluetooth != null) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text("Bluetooth ${editor.bluetooth}", modifier = Modifier.weight(1f))
            TextButton(onClick = { onIntent(RadiosIntent.ForgetBluetooth) }) { Text("Forget") }
        }
        return
    }
    val search = editor.search
    val find = rememberWithBluetooth { onIntent(RadiosIntent.FindBluetooth) }
    OutlinedButton(onClick = find, enabled = search?.running != true) {
        Text(if (search?.running == true) "Searching…" else "Find over Bluetooth")
    }
    if (search == null) return
    search.found.forEach { bridge ->
        TextButton(onClick = { onIntent(RadiosIntent.PickBluetooth(bridge.address)) }) {
            Text("${bridge.address}  ${bridge.rssi} dBm")
        }
    }
    val note = search.error ?: "Nearest first. A bridge is not listed while another app or phone is connected to it."
    Text(note, style = MaterialTheme.typography.bodySmall)
}

@Composable
private fun DeleteDialog(radio: Radio, onIntent: (RadiosIntent) -> Unit) {
    AlertDialog(
        onDismissRequest = { onIntent(RadiosIntent.Dismiss) },
        title = { Text("Delete ${radio.name}?") },
        text = { Text("This also deletes the stations and packets this phone keeps for it.") },
        confirmButton = { TextButton(onClick = { onIntent(RadiosIntent.ConfirmDelete) }) { Text("Delete") } },
        dismissButton = { TextButton(onClick = { onIntent(RadiosIntent.Dismiss) }) { Text("Cancel") } },
    )
}
