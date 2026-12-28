package com.ni7o.id5100.ui.station

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Connection
import com.ni7o.id5100.domain.Packet
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn

private const val SHARING_STOP_TIMEOUT_MILLIS = 5_000L

/** No intents: this screen only shows. */
data class StationState(
    val station: String,
    val radioName: String = "",
    val offline: Boolean = false,
    /** Newest first. */
    val packets: List<Packet> = emptyList(),
)

@HiltViewModel
class StationViewModel @Inject constructor(
    saved: SavedStateHandle,
    repository: RadioRepository,
    monitor: BridgeMonitor,
) : ViewModel() {
    /* The property names of StationRoute are its argument names. */
    private val radioId: Long = checkNotNull(saved["radioId"])
    private val station: String = checkNotNull(saved["station"])
    private val ship: Boolean = checkNotNull(saved["ship"])

    /** Watching the bridge here keeps new packets coming in while the screen is open. */
    val state: StateFlow<StationState> = combine(
        repository.radio(radioId),
        monitor.watch(radioId).onStart { emit(BridgeSnapshot()) },
        repository.packets(radioId, station, ship),
    ) { radio, bridge, packets ->
        StationState(station, radio?.name.orEmpty(), bridge.connection is Connection.Offline, packets)
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), StationState(station))
}
