package com.ni7o.id5100.ui.heard

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.RadioApi
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.WallClock
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Heard
import com.ni7o.id5100.domain.HeardFilter
import com.ni7o.id5100.domain.Packet
import com.ni7o.id5100.domain.matches
import com.ni7o.id5100.domain.sinceMs
import com.ni7o.id5100.domain.summarize
import com.ni7o.id5100.domain.whyText
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch

private const val SHARING_STOP_TIMEOUT_MILLIS = 5_000L
private const val CLOCK_EVERY_MS = 15_000L
private const val RAW_LINES = 200

enum class HeardView { Map, List, Raw }

data class HeardChoices(
    val ships: Boolean = false,
    val view: HeardView = HeardView.Map,
    val filter: HeardFilter = HeardFilter(),
    val selected: String? = null,
    val askForget: Boolean = false,
    /** The ship channel button is at work. */
    val tuning: Boolean = false,
    val note: String? = null,
)

data class HeardState(
    val radioName: String = "",
    val choices: HeardChoices = HeardChoices(),
    /** Newest first, filtered. */
    val heard: List<Heard> = emptyList(),
    val total: Int = 0,
    val raw: List<Packet> = emptyList(),
)

sealed interface HeardIntent {
    data class Ships(val ships: Boolean) : HeardIntent
    data class View(val view: HeardView) : HeardIntent
    data class Hours(val hours: Int?) : HeardIntent
    data class Search(val text: String) : HeardIntent
    data class Select(val name: String?) : HeardIntent
    data object AskForget : HeardIntent
    data object Forget : HeardIntent
    data object Dismiss : HeardIntent
    data class ListenForShips(val listen: Boolean) : HeardIntent
}

@OptIn(ExperimentalCoroutinesApi::class)
@HiltViewModel
class HeardViewModel @Inject constructor(
    saved: SavedStateHandle,
    private val repository: RadioRepository,
    private val monitor: BridgeMonitor,
    private val api: RadioApi,
    private val clock: WallClock,
) : ViewModel() {
    private val radioId: Long = checkNotNull(saved["radioId"])
    private val choices = MutableStateFlow(HeardChoices())

    private data class Kept(val ships: Boolean, val packets: List<Packet>, val all: List<Heard>)

    private val kept: Flow<Kept> = choices.map { it.ships }.distinctUntilChanged().flatMapLatest { ships ->
        repository.everything(radioId, ships).map { Kept(ships, it, summarize(it, ships)) }
    }.flowOn(Dispatchers.Default)

    val state: StateFlow<HeardState> = combine(
        repository.radio(radioId),
        monitor.watch(radioId).onStart { emit(BridgeSnapshot()) }, // keeps new packets coming in
        kept,
        choices,
        clock(),
    ) { radio, _, kept, choices, now ->
        val filter = choices.filter
        val raw = kept.packets.asSequence()
            .filter { it.heardAtMs >= filter.sinceMs(now, kept.ships) }
            .filter { filter.text.isBlank() || it.frame?.tnc2.orEmpty().contains(filter.text.trim(), true) }
        HeardState(
            radio?.name.orEmpty(),
            choices.copy(ships = kept.ships),
            kept.all.filter { filter.matches(it, now) },
            kept.all.size,
            raw.take(RAW_LINES).toList(),
        )
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), HeardState())

    private fun clock(): Flow<Long> = flow {
        while (true) {
            emit(clock.nowMs())
            delay(CLOCK_EVERY_MS)
        }
    }

    fun onIntent(intent: HeardIntent) {
        when (intent) {
            is HeardIntent.Ships -> choices.update { it.copy(ships = intent.ships, selected = null, note = null) }
            is HeardIntent.View -> choices.update { it.copy(view = intent.view) }
            is HeardIntent.Hours -> choices.update { it.copy(filter = it.filter.copy(hours = intent.hours)) }
            is HeardIntent.Search -> choices.update { it.copy(filter = it.filter.copy(text = intent.text)) }
            is HeardIntent.Select -> choices.update { it.copy(selected = intent.name) }
            HeardIntent.AskForget -> choices.update { it.copy(askForget = true) }
            HeardIntent.Dismiss -> choices.update { it.copy(askForget = false) }
            HeardIntent.Forget -> {
                val ships = choices.value.ships
                choices.update { it.copy(askForget = false, selected = null) }
                viewModelScope.launch { repository.forget(radioId, ships) }
            }
            is HeardIntent.ListenForShips -> tune(intent.listen)
        }
    }

    private fun tune(listen: Boolean) {
        if (choices.value.tuning) return
        choices.update { it.copy(tuning = true, note = "Tuning…") }
        viewModelScope.launch {
            val why = try {
                monitor.connected(radioId) { api.turnToShips(radioId, listen) }?.let(::whyText)
            } catch (e: BridgeException) {
                e.message
            }
            val done = if (listen) "Listening for ships. APRS waits meanwhile." else "Back on APRS"
            choices.update { it.copy(tuning = false, note = why ?: done) }
        }
    }
}
