@file:Suppress("MatchingDeclarationName") // the tabs and the bar that shows them

package com.ni7o.id5100.ui.radio

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.consumeWindowInsets
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.List
import androidx.compose.material.icons.filled.Info
import androidx.compose.material.icons.filled.Place
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.Icon
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector

enum class RadioTab(val icon: ImageVector) {
    Status(Icons.Default.Info),
    Control(Icons.Default.PlayArrow),
    Heard(Icons.Default.Place),
    Memories(Icons.AutoMirrored.Default.List),
    Settings(Icons.Default.Settings),
}

/** The pages of one radio. Only the one shown runs. */
@Composable
fun RadioTabs(modifier: Modifier = Modifier, page: @Composable (RadioTab) -> Unit) {
    var tab by rememberSaveable { mutableStateOf(RadioTab.Status) }
    Scaffold(
        modifier = modifier,
        bottomBar = {
            NavigationBar {
                RadioTab.entries.forEach {
                    NavigationBarItem(
                        selected = tab == it,
                        onClick = { tab = it },
                        icon = { Icon(it.icon, contentDescription = null) },
                        label = { Text(it.name, maxLines = 1) },
                    )
                }
            }
        },
    ) { padding ->
        val bottom = PaddingValues(bottom = padding.calculateBottomPadding())
        Box(Modifier.padding(bottom).consumeWindowInsets(bottom).imePadding()) { page(tab) }
    }
}
