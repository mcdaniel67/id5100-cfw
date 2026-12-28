package com.ni7o.id5100.data

import androidx.room.withTransaction
import com.ni7o.id5100.data.db.FavoriteEntity
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.data.db.PacketEntity
import com.ni7o.id5100.data.db.RadioEntity
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.FrameCursor
import com.ni7o.id5100.domain.HeardStation
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.Packet
import com.ni7o.id5100.domain.Radio
import com.ni7o.id5100.domain.RawFrame
import com.ni7o.id5100.domain.bridgeAddress
import com.ni7o.id5100.domain.decodeAprs
import com.ni7o.id5100.domain.decodeAx25
import com.ni7o.id5100.domain.hexToBytes
import com.ni7o.id5100.domain.isShip
import javax.inject.Inject
import javax.inject.Singleton
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.conflate
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.flowOn
import kotlinx.coroutines.flow.map

sealed interface SaveResult {
    data class Saved(val id: Long) : SaveResult
    data object BadAddress : SaveResult
    data class AddressInUse(val by: String) : SaveResult
}

/** The remembered radios and what each one heard. Everything is kept per radio. */
@Suppress("TooManyFunctions") // mostly one-line reads
@Singleton
class RadioRepository @Inject constructor(private val db: Id5100Db) {
    val radios: Flow<List<Radio>> = db.radios().observeAll().map { all -> all.map { it.toDomain() } }

    fun radio(id: Long): Flow<Radio?> = db.radios().observe(id).map { it?.toDomain() }

    fun heard(radioId: Long, ships: Boolean): Flow<List<HeardStation>> =
        db.packets().observeHeard(radioId, ships).map { rows ->
            rows.map { HeardStation(it.packet.station.orEmpty(), it.heard, it.packet.toDomain()) }
        }

    fun packets(radioId: Long, station: String, ship: Boolean): Flow<List<Packet>> =
        db.packets().observeStation(radioId, station, ship, STATION_PACKETS).map { all -> all.map { it.toDomain() } }

    /** Everything kept, newest first. Each packet is decoded once while this is collected. */
    fun everything(radioId: Long, ships: Boolean): Flow<List<Packet>> = flow {
        var known = emptyMap<Long, Packet>()
        db.packets().observeAll(radioId, ships).conflate().collect { rows ->
            val packets = rows.map { known[it.id] ?: it.toDomain() }
            known = packets.associateBy { it.id }
            emit(packets)
        }
    }.flowOn(Dispatchers.Default)

    suspend fun forget(radioId: Long, ships: Boolean) = db.packets().clear(radioId, ships)

    fun favorites(radioId: Long): Flow<List<Favorite>> =
        db.favorites().observe(radioId).map { all -> all.map { it.toDomain() } }

    suspend fun toggleFavorite(radioId: Long, favorite: Favorite) = db.withTransaction {
        val same = db.favorites().all(radioId).filter { it.toDomain().sameAs(favorite) }
        if (same.isEmpty()) {
            db.favorites().insert(
                FavoriteEntity(0, radioId, favorite.channel, favorite.hz, favorite.name, favorite.memory),
            )
        } else {
            db.favorites().delete(same)
        }
    }

    /** A memory may have been changed or cleared since it was starred. [memories] is the radio's whole list. */
    suspend fun freshenFavorites(radioId: Long, memories: List<MemoryEntry>, cleared: Int? = null) =
        db.withTransaction {
            val all = db.favorites().all(radioId)
            db.favorites().delete(all.filter { cleared != null && it.channel == cleared })
            for (old in all) {
                val now = memories.firstOrNull { it.channel == old.channel } ?: continue
                db.favorites().update(old.copy(hz = now.hz, name = now.name, memory = now.memory))
            }
        }

    fun unreadable(radioId: Long): Flow<Int> = db.packets().observeUnreadable(radioId)

    /**
     * Adds a radio, or changes [id]. A blank name becomes the address. The typed address may be blank when there
     * is a [bluetooth] one.
     */
    suspend fun save(id: Long?, name: String, typedAddress: String, bluetooth: String? = null): SaveResult {
        val address = bridgeAddress(typedAddress)
        if (address == null && (bluetooth == null || typedAddress.isNotBlank())) return SaveResult.BadAddress
        val title = name.trim().ifEmpty { address ?: bluetooth.orEmpty() }
        return db.withTransaction {
            val holder = listOfNotNull(
                address?.let { db.radios().findByAddress(it) },
                bluetooth?.let { db.radios().findByBluetooth(it) },
            ).firstOrNull { it.id != id }
            when {
                holder != null -> SaveResult.AddressInUse(holder.name)
                id == null -> SaveResult.Saved(
                    db.radios().insert(RadioEntity(name = title, address = address, bluetooth = bluetooth)),
                )
                else -> {
                    db.radios().rename(id, title)
                    if (db.radios().find(id)?.address != address) db.radios().move(id, address)
                    db.radios().setBluetooth(id, bluetooth)
                    SaveResult.Saved(id)
                }
            }
        }
    }

    suspend fun preferBluetooth(id: Long, prefer: Boolean) = db.radios().setPreferBluetooth(id, prefer)

    /** Also deletes what it heard. */
    suspend fun delete(id: Long) = db.radios().delete(id)

    suspend fun cursor(radioId: Long): FrameCursor? = db.radios().find(radioId)?.cursor

    suspend fun setVersion(radioId: Long, address: String, version: String?) =
        db.radios().setVersion(radioId, address, version)

    /**
     * Stores [frames] and moves the cursor, both or neither, so a poll cut short is simply repeated. Does
     * nothing when the radio was deleted or got another address while the request was out.
     */
    suspend fun store(radioId: Long, address: String, frames: List<RawFrame>, cursor: FrameCursor, wallMs: Long) {
        val packets = frames.sortedBy { it.seq }.map { frame ->
            packet(radioId, frame, heardAtMs = wallMs - FrameCursor.ageMs(cursor.uptimeMs, frame.uptimeMs))
        }
        db.withTransaction {
            if (db.radios().find(radioId)?.address != address) return@withTransaction
            db.radios().setCursor(radioId, cursor.seq, cursor.uptimeMs, cursor.startedAtMs, wallMs)
            if (packets.isEmpty()) return@withTransaction
            packets.forEach {
                db.packets().adopt(radioId, it.seq, it.uptimeMs, it.hex, it.heardAtMs, SAME_PACKET_MS)
            }
            db.packets().insert(packets)
            db.packets().prune(radioId, KEEP_PACKETS)
        }
    }

    /** Stores a frame that came over Bluetooth just now, unless the radio no longer has that [bluetooth] address. */
    suspend fun storeBluetooth(radioId: Long, bluetooth: String, frame: ByteArray, wallMs: Long) {
        val hex = frame.joinToString("") { "%02x".format(it) }
        val packet = packet(radioId, RawFrame(BLUETOOTH_SEQ, wallMs, hex), wallMs)
        db.withTransaction {
            if (db.radios().find(radioId)?.bluetooth != bluetooth) return@withTransaction
            db.radios().setContact(radioId, wallMs)
            db.packets().insert(listOf(packet))
            db.packets().prune(radioId, KEEP_PACKETS)
        }
    }

    suspend fun contact(radioId: Long, wallMs: Long) = db.radios().setContact(radioId, wallMs)

    private fun packet(radioId: Long, frame: RawFrame, heardAtMs: Long): PacketEntity {
        val decoded = hexToBytes(frame.hex)?.let(::decodeAx25)
        return PacketEntity(
            radioId = radioId,
            seq = frame.seq,
            uptimeMs = frame.uptimeMs,
            heardAtMs = heardAtMs,
            hex = frame.hex,
            station = decoded?.let { decodeAprs(it).name },
            ship = decoded?.isShip == true,
        )
    }

    companion object {
        /** Per radio. Must stay well above the 176 frames a bridge holds, or a second reading brings back old ones. */
        const val KEEP_PACKETS = 5_000
        /** Marks a packet from Bluetooth, which brings no numbers; bridges count from 1. */
        const val BLUETOOTH_SEQ = 0L
        private const val SAME_PACKET_MS = 5_000L
        private const val STATION_PACKETS = 50
    }
}
