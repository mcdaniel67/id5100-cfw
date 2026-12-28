package com.ni7o.id5100.ui.display

import androidx.lifecycle.SavedStateHandle
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.data.net.LcdFrame
import com.ni7o.id5100.domain.RadioLink
import com.ni7o.id5100.domain.whyText
import dagger.hilt.android.lifecycle.HiltViewModel
import javax.inject.Inject
import kotlinx.coroutines.ExperimentalCoroutinesApi
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.SharingStarted
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flatMapLatest
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.stateIn
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeoutOrNull

private const val SHARING_STOP_TIMEOUT_MILLIS = 1_000L
private const val MIRROR_EVERY_MS = 250L
private const val APPS_EVERY_MS = 1_000L
private const val RESULT_LOOKS = 20
private const val MAX_WAITING = 8
private const val APP_TOUCH = 6
private val NO_POINT = 320 to 128

data class DisplayState(
    val radioName: String = "",
    /** False: the bridge's companion apps. True: the radio's own screen. */
    val mirror: Boolean = false,
    /** 5,120 bytes, or null before the first frame. */
    val pixels: ByteArray? = null,
    val note: String = "Connecting…",
    val outcome: String? = null,
)

sealed interface DisplayIntent {
    data class Mirror(val mirror: Boolean) : DisplayIntent
    data class Tap(val x: Int, val y: Int) : DisplayIntent
    /** An app key by its number, or a key of the radio by its name. */
    data class AppKey(val key: Int) : DisplayIntent
    data class RadioKey(val key: String) : DisplayIntent
}

/** The two pictures only the bridge's web server has, so they need Wi-Fi. */
@OptIn(ExperimentalCoroutinesApi::class)
@HiltViewModel
class DisplayViewModel @Inject constructor(
    saved: SavedStateHandle,
    repository: RadioRepository,
    private val client: BridgeClient,
) : ViewModel() {
    private val radioId: Long = checkNotNull(saved["radioId"])
    private val address =
        repository.radio(radioId).map { (it?.link as? RadioLink.Wifi)?.address }.distinctUntilChanged()
    private val mirror = MutableStateFlow(false)
    private val outcome = MutableStateFlow<String?>(null)
    private val appKeys = Channel<Triple<Int, Int, Int>>(MAX_WAITING)
    @Volatile private var nowAt: String? = null

    private val frames: Flow<Pair<ByteArray?, String>> =
        combine(address, mirror, ::Pair).flatMapLatest { (at, mirrored) ->
            nowAt = at
            when {
                at == null -> flow { emit(null to "This needs the radio on Wi-Fi") }
                mirrored -> mirrorFrames(at)
                else -> appFrames(at)
            }
        }

    val state: StateFlow<DisplayState> =
        combine(repository.radio(radioId), mirror, frames, outcome) { radio, mirrored, (pixels, note), said ->
            DisplayState(radio?.name.orEmpty(), mirrored, pixels, note, said)
        }.stateIn(viewModelScope, SharingStarted.WhileSubscribed(SHARING_STOP_TIMEOUT_MILLIS), DisplayState())

    private fun mirrorFrames(at: String): Flow<Pair<ByteArray?, String>> = flow {
        var pixels: ByteArray? = null
        var count = -1L
        while (true) {
            val note = try {
                client.head(at, count.coerceAtLeast(0))?.let { frame ->
                    pixels = frame.pixels
                    count = frame.number("X-Fb") ?: count
                }
                if (pixels == null) "No picture yet. A computer must draw it: tools/headsim/live.py" else "Live"
            } catch (e: BridgeException) {
                e.message.orEmpty()
            }
            emit(pixels to note)
            delay(MIRROR_EVERY_MS)
        }
    }

    private fun appFrames(at: String): Flow<Pair<ByteArray?, String>> = flow {
        var pixels: ByteArray? = null
        var place = listOf("0", "0", "0", "0")
        var key = Triple(0, NO_POINT.first, NO_POINT.second)
        while (true) {
            val note = try {
                client.app(at, place, key.first, key.second, key.third)?.let { frame ->
                    pixels = frame.pixels
                    frame.headers["X-App-State"]?.split(',')?.takeIf { it.size == place.size }?.let { place = it }
                }
                "Receive only"
            } catch (e: BridgeException) {
                e.message.orEmpty()
            }
            emit(pixels to note)
            key = withTimeoutOrNull(APPS_EVERY_MS) { appKeys.receive() } ?: Triple(0, NO_POINT.first, NO_POINT.second)
        }
    }

    private fun LcdFrame.number(header: String) = headers[header]?.toLongOrNull()

    fun onIntent(intent: DisplayIntent) {
        when (intent) {
            is DisplayIntent.Mirror -> {
                outcome.value = null
                mirror.value = intent.mirror
            }
            is DisplayIntent.AppKey -> appKeys.trySend(Triple(intent.key, NO_POINT.first, NO_POINT.second))
            is DisplayIntent.Tap ->
                if (mirror.value) send { client.tap(it, intent.x, intent.y) }
                else appKeys.trySend(Triple(APP_TOUCH, intent.x, intent.y))
            is DisplayIntent.RadioKey -> send { client.key(it, intent.key) }
        }
    }

    /** A tap or key goes to the radio, which decides. */
    private fun send(action: suspend (String) -> Int?) {
        val at = nowAt ?: return
        viewModelScope.launch {
            outcome.update { "Sent…" }
            outcome.value = try {
                val id = action(at)
                var result: Int? = null
                var looks = 0
                while (result == null && looks++ < RESULT_LOOKS) {
                    delay(MIRROR_EVERY_MS)
                    result = client.remoteResult(at)?.takeIf { it.first == id }?.second
                }
                when (result) {
                    null -> "No answer from the radio, or nothing to tap there"
                    0 -> "Applied"
                    1 -> whyText("remote_off")
                    2 -> "Busy: the radio's own head is in use"
                    else -> "Refused"
                }
            } catch (e: BridgeException) {
                e.message
            }
        }
    }
}
