package com.ni7o.id5100.ui.settings

import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.HorizontalDivider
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
import com.ni7o.id5100.domain.RadioSetting
import com.ni7o.id5100.domain.findSettings
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.ChoiceMenu
import com.ni7o.id5100.ui.theme.NordOrange

@Composable
fun SettingsScreen(
    state: SettingsState,
    onIntent: (SettingsIntent) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    LaunchedEffect(Unit) { onIntent(SettingsIntent.Open) }
    Scaffold(modifier = modifier, topBar = { BackTopBar("${state.radioName} settings", onBack) }) { padding ->
        Column(modifier = Modifier.fillMaxSize().padding(padding).padding(horizontal = 16.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                OutlinedTextField(
                    value = state.search,
                    onValueChange = { onIntent(SettingsIntent.Search(it)) },
                    modifier = Modifier.weight(1f),
                    label = { Text("beep, GPS, units…") },
                    singleLine = true,
                )
                TextButton(onClick = { onIntent(SettingsIntent.Reload) }, enabled = !state.loading) { Text("Reload") }
            }
            state.note?.let { Text(it, color = NordOrange) }
            if (state.loading) Text("Reading…")
            if (state.values.isEmpty()) return@Column
            LazyColumn {
                item {
                    Text(
                        "Changes are stored in the radio. Scan settings are those of the MAIN side. " +
                            "The rest can be changed on the radio only.",
                        style = MaterialTheme.typography.bodySmall,
                        modifier = Modifier.padding(vertical = 8.dp),
                    )
                }
                findSettings(state.groups, state.search).forEach { group ->
                    item { Text(group.name, style = MaterialTheme.typography.titleMedium) }
                    items(group.settings, key = { it.id }) { SettingRow(it, state, onIntent) }
                }
            }
        }
    }
}

@Composable
private fun SettingRow(setting: RadioSetting, state: SettingsState, onIntent: (SettingsIntent) -> Unit) {
    Row(modifier = Modifier.fillMaxWidth().padding(vertical = 4.dp), verticalAlignment = Alignment.CenterVertically) {
        Text(setting.name, modifier = Modifier.weight(1f))
        val text = setting.text(state.values)
        if (setting.highest == null) {
            Text(text, modifier = Modifier.padding(12.dp), color = MaterialTheme.colorScheme.onSurfaceVariant)
        } else {
            val waiting = setting.id in state.changing
            ChoiceMenu(if (waiting) "$text …" else text, setting.choices, enabled = !waiting) {
                onIntent(SettingsIntent.Change(setting.id, it.toInt()))
            }
        }
    }
    HorizontalDivider()
}
