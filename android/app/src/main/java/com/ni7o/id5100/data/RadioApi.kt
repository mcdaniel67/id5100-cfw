package com.ni7o.id5100.data

import android.content.Context
import com.ni7o.id5100.data.ble.BluetoothReader
import com.ni7o.id5100.data.net.BridgeClient
import com.ni7o.id5100.data.net.BridgeException
import com.ni7o.id5100.data.net.NoReply
import com.ni7o.id5100.data.net.long
import com.ni7o.id5100.data.net.next
import com.ni7o.id5100.data.net.parseSettingNames
import com.ni7o.id5100.data.net.refusal
import com.ni7o.id5100.data.net.flag
import com.ni7o.id5100.data.net.toKeys
import com.ni7o.id5100.data.net.toMemories
import com.ni7o.id5100.data.net.toRecord
import com.ni7o.id5100.data.net.toSettings
import com.ni7o.id5100.data.net.toStatus
import com.ni7o.id5100.domain.KeyBar
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.MemoryRecord
import com.ni7o.id5100.domain.RadioLink
import com.ni7o.id5100.domain.RadioStatus
import com.ni7o.id5100.domain.SettingGroup
import com.ni7o.id5100.domain.onShipChannel
import com.ni7o.id5100.domain.shipDialStep
import com.ni7o.id5100.domain.whyText
import dagger.hilt.android.qualifiers.ApplicationContext
import javax.inject.Inject
import javax.inject.Singleton
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.first
import kotlinx.serialization.json.JsonObject

/** The radio, or the bridge for it, said no. [code] is the Radio API's word for why. */
class Refused(val code: String) : BridgeException(whyText(code))

data class MemoryList(val memories: List<MemoryEntry>, /** The bridge ran out of room. */ val truncated: Boolean)

/**
 * The Radio API of one radio, over whichever link it uses. The radio itself checks its remote control grant for
 * every action. Over Bluetooth the radio must be watched ([BridgeMonitor.watch]) meanwhile.
 *
 * Reading throws [Refused] or another [BridgeException]. No action is ever sent twice here.
 */
@Suppress("TooManyFunctions", "ReturnCount") // one for each request; loops that end when the radio has answered
@Singleton
class RadioApi @Inject constructor(
    @ApplicationContext private val context: Context,
    private val repository: RadioRepository,
    private val client: BridgeClient,
    private val bluetooth: BluetoothReader,
    private val timing: PollTiming,
) {
    private suspend fun link(radioId: Long) = repository.radio(radioId).first()?.link

    private suspend fun ask(radioId: Long, request: String): JsonObject = when (val link = link(radioId)) {
        null -> throw BridgeException("This radio has no address")
        is RadioLink.Wifi -> client.ask(link.address, request)
        is RadioLink.Bluetooth -> bluetooth.ask(radioId, request)
    }

    private suspend fun read(radioId: Long, request: String): JsonObject =
        ask(radioId, request).also { reply -> reply.refusal()?.let { throw Refused(it) } }

    suspend fun status(radioId: Long): RadioStatus = read(radioId, "status").toStatus()

    suspend fun keys(radioId: Long): KeyBar = read(radioId, "keys").toKeys()

    /** Sends an action and waits for its outcome. Null: applied. Else the code of what went wrong. */
    suspend fun act(radioId: Long, request: String, onStatus: (RadioStatus) -> Unit = {}): String? {
        val reply = ask(radioId, request)
        reply.refusal()?.let { return it }
        val id = reply.long("id")?.toInt() ?: return "no_answer"
        if (id == 0) return null // nothing to do
        repeat(OUTCOME_LOOKS) {
            delay(timing.outcomeMs)
            val status = status(radioId).also(onStatus)
            if (status.lastId == id) return status.lastResult.takeIf { it != "applied" }
        }
        return "no_answer"
    }

    /**
     * Turns the APRS side's dial to a ship channel or back to APRS, one click at a time as a hand would.
     * Null: it is there. Else the code of what went wrong.
     */
    suspend fun turnToShips(radioId: Long, toShips: Boolean): String? {
        var status = status(radioId)
        repeat(DIAL_CLICKS) {
            val side = status.aprs ?: return "no_aprs"
            val hz = status.aprsSide?.hz
            val step = hz?.let { shipDialStep(it, toShips) } ?: return "not_moved"
            if (step == 0) return null
            act(radioId, "dial ${side.letter} $step") { status = it }?.let { return it }
            var looks = 0
            while (status.aprsSide?.hz == hz) {
                if (++looks > OUTCOME_LOOKS) return "not_moved"
                delay(timing.outcomeMs)
                status = status(radioId)
            }
        }
        return if (status.aprsSide?.let(::onShipChannel) == toShips) null else "not_moved"
    }

    suspend fun memories(radioId: Long, again: Boolean, onMore: (List<MemoryEntry>) -> Unit = {}): MemoryList {
        if (again) read(radioId, "memories reload")
        val all = mutableListOf<MemoryEntry>()
        var truncated = false
        pages(radioId, "memories") { page ->
            truncated = truncated || page.flag("truncated") == true
            page.toMemories().also { all += it; if (it.isNotEmpty()) onMore(all.toList()) }.size
        }
        return MemoryList(all, truncated)
    }

    /** Every menu setting's stored value, by id. */
    suspend fun settings(radioId: Long): List<Int> {
        read(radioId, "settings reload")
        val all = mutableListOf<Int>()
        pages(radioId, "settings") { page -> page.toSettings().also { all += it }.size }
        return all
    }

    /** The bridge's own list if it can be had; over Bluetooth, the copy in this app. */
    suspend fun settingNames(radioId: Long): List<SettingGroup> {
        val link = link(radioId)
        val own = if (link is RadioLink.Wifi) client.settingNames(link.address) else null
        val text = own ?: context.assets.open("radio_settings.json").bufferedReader().use { it.readText() }
        return try {
            parseSettingNames(text)
        } catch (e: IllegalArgumentException) {
            throw BridgeException("The bridge's list of settings cannot be read", e)
        }
    }

    /** An empty page with a next number means that the radio is still sending. */
    private suspend fun pages(radioId: Long, what: String, take: (JsonObject) -> Int) {
        var from: Int? = 0
        var idle = 0
        while (from != null) {
            val page = read(radioId, "$what $from")
            if (take(page) > 0) idle = 0 else if (page.next() != null) wait(++idle)
            from = page.next()
        }
    }

    private suspend fun wait(times: Int) {
        if (times >= IDLE_LOOKS) throw Refused("no_answer")
        delay(timing.outcomeMs * 2)
    }

    @Suppress("ThrowsCount") // each refusal has its own words
    suspend fun memory(radioId: Long, channel: Int): MemoryRecord {
        repeat(IDLE_LOOKS) {
            val reply = ask(radioId, "channel $channel")
            when (val why = reply.refusal()) {
                null -> reply.toRecord()?.let { return it }
                "busy" -> Unit
                "bad_request" -> throw Refused("old_firmware")
                else -> throw Refused(why)
            }
            delay(timing.outcomeMs * 2)
        }
        throw Refused("no_answer")
    }

    /**
     * Runs a `write` or `clear` to its end, if the memory still is what [seen], the tag its owner looked at,
     * stands for. The bridge edits only the memory it read last, so that is read again first. Null: the radio
     * stored it. After `no_answer` or `unverified` it may have been written: read the memory again, do not
     * repeat the request.
     */
    suspend fun edit(radioId: Long, channel: Int, seen: String, request: String): String? {
        val now = try {
            memory(radioId, channel).etag
        } catch (@Suppress("SwallowedException") e: Refused) {
            return e.code
        } catch (@Suppress("SwallowedException") e: BridgeException) {
            return "not_connected"
        }
        return if (now == seen) sendEdit(radioId, channel, request) else "changed"
    }

    private suspend fun sendEdit(radioId: Long, channel: Int, request: String): String? = try {
        var refusal = ask(radioId, request).refusal()
        var tries = 0
        while (refusal == "busy" && ++tries < BUSY_TRIES) { // nothing was started, so the same request may go again
            delay(timing.outcomeMs * 2)
            refusal = ask(radioId, request).refusal()
        }
        refusal ?: editOutcome(radioId, channel)
    } catch (@Suppress("SwallowedException") e: BridgeException) {
        "no_answer"
    }

    private suspend fun editOutcome(radioId: Long, channel: Int): String? {
        repeat(EDIT_LOOKS) {
            delay(timing.outcomeMs * 2)
            val status = try {
                status(radioId)
            } catch (@Suppress("SwallowedException") e: NoReply) {
                return@repeat
            }
            if (status.editChannel == channel && status.editState != "working") {
                return status.editState.takeIf { it != "applied" }
            }
        }
        return "no_answer"
    }

    private companion object {
        const val OUTCOME_LOOKS = 30
        const val DIAL_CLICKS = 5
        const val IDLE_LOOKS = 40
        const val BUSY_TRIES = 15
        const val EDIT_LOOKS = 75
    }
}
