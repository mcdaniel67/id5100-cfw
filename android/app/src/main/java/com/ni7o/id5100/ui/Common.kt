package com.ni7o.id5100.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.Color
import com.ni7o.id5100.domain.Choice
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.ui.theme.NordGreen
import com.ni7o.id5100.ui.theme.NordOrange

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun BackTopBar(title: String, onBack: () -> Unit) {
    TopAppBar(
        title = { Text(title) },
        navigationIcon = {
            IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Default.ArrowBack, contentDescription = "Back") }
        },
    )
}

@Composable
fun connectionColor(connection: Connection): Color = when (connection) {
    Connection.Connecting -> MaterialTheme.colorScheme.onSurfaceVariant
    Connection.Online -> NordGreen
    is Connection.Offline -> NordOrange
}

/** A button that shows the present value and opens the list of others. */
@Composable
fun ChoiceMenu(text: String, choices: List<Choice>, enabled: Boolean = true, onChoose: (String) -> Unit) {
    var open by remember { mutableStateOf(false) }
    Box {
        TextButton(onClick = { open = true }, enabled = enabled) { Text(text) }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            choices.forEach { choice ->
                DropdownMenuItem(
                    text = { Text(choice.label) },
                    onClick = {
                        open = false
                        onChoose(choice.value)
                    },
                )
            }
        }
    }
}
