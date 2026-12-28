package com.ni7o.id5100.ui

import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.ui.Modifier
import androidx.hilt.navigation.compose.hiltViewModel
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import androidx.navigation.NavController
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.rememberNavController
import androidx.navigation.toRoute
import com.ni7o.id5100.ui.control.ControlScreen
import com.ni7o.id5100.ui.control.ControlViewModel
import com.ni7o.id5100.ui.display.DisplayScreen
import com.ni7o.id5100.ui.display.DisplayViewModel
import com.ni7o.id5100.ui.heard.HeardScreen
import com.ni7o.id5100.ui.heard.HeardViewModel
import com.ni7o.id5100.ui.memories.MemoriesScreen
import com.ni7o.id5100.ui.memories.MemoriesViewModel
import com.ni7o.id5100.ui.radio.RadioScreen
import com.ni7o.id5100.ui.radio.RadioTab
import com.ni7o.id5100.ui.radio.RadioTabs
import com.ni7o.id5100.ui.radio.RadioViewModel
import com.ni7o.id5100.ui.radios.RadiosScreen
import com.ni7o.id5100.ui.radios.RadiosViewModel
import com.ni7o.id5100.ui.settings.SettingsScreen
import com.ni7o.id5100.ui.settings.SettingsViewModel
import com.ni7o.id5100.ui.station.StationScreen
import com.ni7o.id5100.ui.station.StationViewModel
import kotlinx.serialization.Serializable

@Serializable
data object RadiosRoute

@Serializable
data class RadioRoute(val radioId: Long)

@Serializable
data class StationRoute(val radioId: Long, val station: String, val ship: Boolean)

@Serializable
data class DisplayRoute(val radioId: Long)

@Composable
fun Id5100NavHost(modifier: Modifier = Modifier) {
    val nav = rememberNavController()
    NavHost(navController = nav, startDestination = RadiosRoute, modifier = modifier) {
        composable<RadiosRoute> {
            val viewModel: RadiosViewModel = hiltViewModel()
            val state by viewModel.state.collectAsStateWithLifecycle()
            RadiosScreen(state, rememberNow(), viewModel::onIntent, onOpen = { nav.navigate(RadioRoute(it)) })
        }
        composable<RadioRoute> { RadioPages(it.toRoute<RadioRoute>().radioId, nav) }
        composable<DisplayRoute> {
            val viewModel: DisplayViewModel = hiltViewModel()
            val state by viewModel.state.collectAsStateWithLifecycle()
            DisplayScreen(state, viewModel::onIntent, onBack = { nav.popBackStack() })
        }
        composable<StationRoute> {
            val viewModel: StationViewModel = hiltViewModel()
            val state by viewModel.state.collectAsStateWithLifecycle()
            StationScreen(state, rememberNow(), onBack = { nav.popBackStack() })
        }
    }
}

@Composable
private fun RadioPages(radioId: Long, nav: NavController) {
    val back: () -> Unit = { nav.popBackStack() }
    RadioTabs { tab ->
        when (tab) {
            RadioTab.Status -> {
                val viewModel: RadioViewModel = hiltViewModel()
                val state by viewModel.state.collectAsStateWithLifecycle()
                RadioScreen(
                    state = state,
                    nowMs = rememberNow(),
                    onIntent = viewModel::onIntent,
                    onOpen = { nav.navigate(StationRoute(radioId, it, state.ships)) },
                    onBack = back,
                )
            }
            RadioTab.Control -> {
                val viewModel: ControlViewModel = hiltViewModel()
                val state by viewModel.state.collectAsStateWithLifecycle()
                ControlScreen(state, viewModel::onIntent, { nav.navigate(DisplayRoute(radioId)) }, onBack = back)
            }
            RadioTab.Heard -> {
                val viewModel: HeardViewModel = hiltViewModel()
                val state by viewModel.state.collectAsStateWithLifecycle()
                HeardScreen(
                    state = state,
                    nowMs = rememberNow(),
                    onIntent = viewModel::onIntent,
                    onOpen = { nav.navigate(StationRoute(radioId, it.name, it.ship != null)) },
                    onBack = back,
                )
            }
            RadioTab.Memories -> {
                val viewModel: MemoriesViewModel = hiltViewModel()
                val state by viewModel.state.collectAsStateWithLifecycle()
                MemoriesScreen(state, viewModel::onIntent, onBack = back)
            }
            RadioTab.Settings -> {
                val viewModel: SettingsViewModel = hiltViewModel()
                val state by viewModel.state.collectAsStateWithLifecycle()
                SettingsScreen(state, viewModel::onIntent, onBack = back)
            }
        }
    }
}
