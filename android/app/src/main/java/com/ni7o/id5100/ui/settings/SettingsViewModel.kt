package com.ni7o.id5100.ui.settings

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.RadioApi
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.SettingGroup
import com.ni7o.id5100.domain.whyText
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock

private const val SHARING_STOP_TIMEOUT_MILLIS = 5_000L

data class SettingsState(
    val radioName: String = "",
    val loading: Boolean = false,
    val groups: List<SettingGroup> = emptyList(),
    /** By id. Empty: not read yet. */
    val values: List<Int> = emptyList(),
    val search: String = "",
    /** Ids being changed. */
    val changing: Set<Int> = emptySet(),
    val note: String? = null,
)

sealed interface SettingsIntent {
    /** Reads them, unless they are here already. */
    data object Open : SettingsIntent
    data object Reload : SettingsIntent
    data class Search(val text: String) : SettingsIntent
    data class Change(val id: Int, val value: Int) : SettingsIntent
}

@HiltViewModel
class SettingsViewModel @Inject constructor(
    saved: SavedStateHandle,
    repository: RadioRepository,
    private val monitor: BridgeMonitor,
    private val api: RadioApi,
) : ViewModel() {
    private val radioId: Long = checkNotNull(saved["radioId"])
    private val own = MutableStateFlow(SettingsState())
    private val turn = Mutex()

    /** Stays up with this page. */
    private val connection = monitor.watch(radioId).onStart { emit(BridgeSnapshot()) }

    val state: StateFlow<SettingsState> = combine(repository.radio(radioId), own, connection) { radio, state, _ ->
        state.copy(radioName = radio?.name.orEmpty())
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), SettingsState())

    fun onIntent(intent: SettingsIntent) {
        when (intent) {
            SettingsIntent.Open -> if (own.value.values.isEmpty()) load()
            SettingsIntent.Reload -> load()
            is SettingsIntent.Search -> own.update { it.copy(search = intent.text) }
            is SettingsIntent.Change -> change(intent.id, intent.value)
        }
    }

    private fun load() {
        if (own.value.loading) return
        own.update { it.copy(loading = true, note = null) }
        viewModelScope.launch {
            try {
                monitor.connected(radioId) {
                    val groups = api.settingNames(radioId)
                    val values = turn.withLock { api.settings(radioId) }
                    own.update { it.copy(groups = groups, values = values) }
                }
            } catch (e: BridgeException) {
                own.update { it.copy(note = e.message) }
            }
            own.update { it.copy(loading = false) }
        }
    }

    /** The list keeps showing what the radio has until the radio says it took the change. */
    private fun change(id: Int, value: Int) {
        if (id in own.value.changing) return
        own.update { it.copy(changing = it.changing + id, note = null) }
        viewModelScope.launch {
            val why = try {
                monitor.connected(radioId) { turn.withLock { api.act(radioId, "set $id $value") } }?.let(::whyText)
            } catch (e: BridgeException) {
                e.message
            }
            own.update { state ->
                val taken = why == null
                val values = state.values.mapIndexed { i, old -> if (taken && i == id) value else old }
                state.copy(changing = state.changing - id, note = why, values = values)
            }
        }
    }
}
