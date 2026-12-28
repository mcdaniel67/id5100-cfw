package com.ni7o.id5100.ui.radios

import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.SaveResult
import com.ni7o.id5100.data.ble.BleScanner
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Radio
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.Job
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

private const val SHARING_STOP_TIMEOUT_MILLIS = 5_000L
private const val SEARCH_MILLIS = 30_000L

@HiltViewModel
class RadiosViewModel @Inject constructor(
    private val repository: RadioRepository,
    monitor: BridgeMonitor,
    private val scanner: BleScanner,
) : ViewModel() {
    private data class Dialogs(val editor: RadioEditor? = null, val deleting: Radio? = null)

    private val dialogs = MutableStateFlow(Dialogs())
    private var search: Job? = null

    val state: StateFlow<RadiosState> = combine(
        repository.radios,
        monitor.watchAll(),
        dialogs,
    ) { radios, bridges, open ->
        RadiosState(
            loading = false,
            radios = radios.map { RadioCard(it, bridges[it.id] ?: BridgeSnapshot()) },
            editor = open.editor,
            deleting = open.deleting,
        )
    }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), RadiosState())

    fun onIntent(intent: RadiosIntent) {
        when (intent) {
            RadiosIntent.Add -> dialogs.value = Dialogs(editor = RadioEditor())
            is RadiosIntent.Edit ->
                dialogs.value = Dialogs(editor = intent.radio.run {
                    RadioEditor(id, name, address.orEmpty(), bluetooth = bluetooth)
                })
            is RadiosIntent.SetName -> edit { copy(name = intent.text) }
            is RadiosIntent.SetAddress -> edit { copy(address = intent.text, error = null) }
            RadiosIntent.FindBluetooth -> find()
            is RadiosIntent.PickBluetooth -> {
                search?.cancel()
                edit { copy(bluetooth = intent.address, search = null, error = null) }
            }
            RadiosIntent.ForgetBluetooth -> edit { copy(bluetooth = null) }
            RadiosIntent.Save -> save()
            is RadiosIntent.AskDelete -> dialogs.value = Dialogs(deleting = intent.radio)
            RadiosIntent.ConfirmDelete -> {
                dialogs.value.deleting?.let { viewModelScope.launch { repository.delete(it.id) } }
                dialogs.value = Dialogs()
            }
            RadiosIntent.Dismiss -> {
                search?.cancel()
                dialogs.value = Dialogs()
            }
        }
    }

    private fun edit(change: RadioEditor.() -> RadioEditor) = dialogs.update { it.copy(editor = it.editor?.change()) }

    private fun searching(change: BluetoothSearch.() -> BluetoothSearch) = edit { copy(search = search?.change()) }

    private fun find() {
        search?.cancel()
        edit { copy(search = BluetoothSearch()) }
        search = viewModelScope.launch {
            try {
                withTimeoutOrNull(SEARCH_MILLIS) { scanner.scan().collect { searching { copy(found = it) } } }
                searching { copy(running = false) }
            } catch (e: BridgeException) {
                searching { copy(running = false, error = e.message) }
            }
        }
    }

    private fun save() {
        val editor = dialogs.value.editor ?: return
        search?.cancel()
        edit { copy(search = null) }
        viewModelScope.launch {
            when (val result = repository.save(editor.id, editor.name, editor.address, editor.bluetooth)) {
                is SaveResult.Saved -> dialogs.value = Dialogs()
                SaveResult.BadAddress ->
                    edit { copy(error = "Enter a host name or IP address, such as 192.168.1.20") }
                is SaveResult.AddressInUse -> edit { copy(error = "${result.by} already uses this address") }
            }
        }
    }
}
