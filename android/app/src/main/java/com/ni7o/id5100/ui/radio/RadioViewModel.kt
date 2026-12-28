package com.ni7o.id5100.ui.radio

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.domain.BridgeSnapshot
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.launch

private const val SHARING_STOP_TIMEOUT_MILLIS = 5_000L

@HiltViewModel
class RadioViewModel @Inject constructor(
    saved: SavedStateHandle,
    private val repository: RadioRepository,
    monitor: BridgeMonitor,
) : ViewModel() {
    /** The property names of RadioRoute are its argument names. */
    val radioId: Long = checkNotNull(saved["radioId"])
    private val ships = MutableStateFlow(false)

    @OptIn(ExperimentalCoroutinesApi::class)
    private val heard = ships.flatMapLatest { which -> repository.heard(radioId, which).map { which to it } }

    val state: StateFlow<RadioScreenState> = combine(
        repository.radio(radioId),
        monitor.watch(radioId).onStart { emit(BridgeSnapshot()) },
        heard,
        repository.unreadable(radioId),
    ) { radio, bridge, (showingShips, stations), unreadable ->
        RadioScreenState(radio, bridge, showingShips, stations, unreadable)
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), RadioScreenState())

    fun onIntent(intent: RadioIntent) {
        when (intent) {
            is RadioIntent.ShowShips -> ships.value = intent.ships
            is RadioIntent.UseBluetooth ->
                viewModelScope.launch { repository.preferBluetooth(radioId, intent.bluetooth) }
        }
    }
}
