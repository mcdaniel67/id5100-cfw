package com.ni7o.id5100.ui.radio

import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.HeardStation
import com.ni7o.id5100.domain.Radio

data class RadioScreenState(
    val radio: Radio? = null,
    val bridge: BridgeSnapshot = BridgeSnapshot(),
    val ships: Boolean = false,
    val heard: List<HeardStation> = emptyList(),
    val unreadable: Int = 0,
)

sealed interface RadioIntent {
    data class ShowShips(val ships: Boolean) : RadioIntent
    data class UseBluetooth(val bluetooth: Boolean) : RadioIntent
}
