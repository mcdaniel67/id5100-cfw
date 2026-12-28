package com.ni7o.id5100.ui.control

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Backspace
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.entryRequest
import com.ni7o.id5100.domain.keyed
import com.ni7o.id5100.domain.unkeyed

/** A frequency, a memory number, or a bank letter and channel. The one button says which it took it for. */
@Composable
fun KeypadSheet(id: SideId, send: (String) -> Unit, onClose: () -> Unit) {
    var typed by rememberSaveable { mutableStateOf("") }
    val request = entryRequest(id, typed)
    Sheet(onClose, spacing = 8.dp) {
        Text(
            typed.ifEmpty { "Frequency or memory" },
            modifier = Modifier.fillMaxWidth(),
            style = if (typed.isEmpty()) MaterialTheme.typography.titleLarge else MaterialTheme.typography.displaySmall,
            textAlign = TextAlign.Center,
        )
        listOf("123", "456", "789").forEach { row ->
            KeyRow { row.forEach { DigitKey(it, Modifier.weight(1f)) { typed = keyed(typed, it) } } }
        }
        KeyRow {
            BankKey(Modifier.weight(1f)) { typed = it }
            DigitKey('0', Modifier.weight(1f)) { typed = keyed(typed, '0') }
            OutlinedButton(
                onClick = { typed = unkeyed(typed) },
                modifier = Modifier.weight(1f).heightIn(min = 56.dp),
            ) {
                Icon(Icons.AutoMirrored.Outlined.Backspace, contentDescription = "Delete")
            }
        }
        Button(
            onClick = {
                request?.let(send)
                onClose()
            },
            modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp),
            enabled = request != null,
        ) {
            Text(
                when {
                    request == null -> "Tune side ${id.name}"
                    request.startsWith("tune") -> "Tune side ${id.name} to $typed MHz"
                    else -> "Memory $typed on side ${id.name}"
                },
            )
        }
    }
}

@Composable
private fun KeyRow(content: @Composable RowScope.() -> Unit) {
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), content = content)
}

@Composable
private fun DigitKey(digit: Char, modifier: Modifier, onClick: () -> Unit) {
    FilledTonalButton(
        onClick = onClick,
        modifier = modifier.heightIn(min = 56.dp),
        colors = ButtonDefaults.filledTonalButtonColors(
            containerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
            contentColor = MaterialTheme.colorScheme.onSurface,
        ),
    ) { Text("$digit", style = MaterialTheme.typography.titleLarge) }
}

@Composable
private fun BankKey(modifier: Modifier, choose: (String) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box(modifier) {
        OutlinedButton(onClick = { open = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp)) {
            Text("Bank")
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            for (bank in 'A'..'Z') {
                DropdownMenuItem(
                    text = { Text("$bank") },
                    onClick = {
                        open = false
                        choose("$bank")
                    },
                )
            }
        }
    }
}
