package com.ni7o.id5100.ui.radios

import com.ni7o.id5100.data.ble.FoundBridge
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.Radio

data class RadioCard(val radio: Radio, val bridge: BridgeSnapshot)

/** The add or change page; [id] is null while adding. */
data class RadioEditor(
    val id: Long? = null,
    val name: String = "",
    val address: String = "",
    val error: String? = null,
    val bluetooth: String? = null,
    /** Null until a search is started. */
    val search: BluetoothSearch? = null,
)

data class BluetoothSearch(
    val running: Boolean = true,
    val found: List<FoundBridge> = emptyList(),
    val error: String? = null,
)

data class RadiosState(
    val loading: Boolean = true,
    val radios: List<RadioCard> = emptyList(),
    val editor: RadioEditor? = null,
    val deleting: Radio? = null,
)

sealed interface RadiosIntent {
    data object Add : RadiosIntent
    data class Edit(val radio: Radio) : RadiosIntent
    data class SetName(val text: String) : RadiosIntent
    data class SetAddress(val text: String) : RadiosIntent
    data object FindBluetooth : RadiosIntent
    data class PickBluetooth(val address: String) : RadiosIntent
    data object ForgetBluetooth : RadiosIntent
    data object Save : RadiosIntent
    data class AskDelete(val radio: Radio) : RadiosIntent
    data object ConfirmDelete : RadiosIntent
    data object Dismiss : RadiosIntent
}
