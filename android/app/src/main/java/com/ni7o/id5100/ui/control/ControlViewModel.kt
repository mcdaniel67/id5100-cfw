package com.ni7o.id5100.ui.control

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.ControlState
import com.ni7o.id5100.data.ControlTiming
import com.ni7o.id5100.data.RadioApi
import com.ni7o.id5100.data.RadioController
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.Radio
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

private const val SHARING_STOP_TIMEOUT_MILLIS = 1_000L // it asks the radio several times a second

data class ControlScreenState(
    val radio: Radio? = null,
    val control: ControlState = ControlState(),
    val favorites: List<Favorite> = emptyList(),
)

sealed interface ControlIntent {
    /** One Radio API request, made by the tile or button that was used. */
    data class Send(val request: String) : ControlIntent
    data class ToggleFavorite(val favorite: Favorite) : ControlIntent
}

@HiltViewModel
class ControlViewModel @Inject constructor(
    saved: SavedStateHandle,
    private val repository: RadioRepository,
    monitor: BridgeMonitor,
    api: RadioApi,
    timing: ControlTiming,
) : ViewModel() {
    private val radioId: Long = checkNotNull(saved["radioId"])
    private val controller = RadioController(api, radioId, timing)

    val state: StateFlow<ControlScreenState> = combine(
        repository.radio(radioId),
        monitor.watch(radioId).onStart { emit(BridgeSnapshot()) }, // Bluetooth is connected only while watched
        controller.states,
        repository.favorites(radioId),
    ) { radio, _, control, favorites -> ControlScreenState(radio, control, favorites) }
        .stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), ControlScreenState())

    fun onIntent(intent: ControlIntent) {
        when (intent) {
            is ControlIntent.Send -> controller.push(intent.request)
            is ControlIntent.ToggleFavorite ->
                viewModelScope.launch { repository.toggleFavorite(radioId, intent.favorite) }
        }
    }
}
