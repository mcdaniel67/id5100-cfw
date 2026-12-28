package com.ni7o.id5100.data.db

import androidx.room.AutoMigration
import androidx.room.ColumnInfo
import androidx.room.Dao
import androidx.room.Database
import androidx.room.Delete
import androidx.room.Embedded
import androidx.room.Entity
import androidx.room.ForeignKey
import androidx.room.Index
import androidx.room.Insert
import androidx.room.OnConflictStrategy
import androidx.room.PrimaryKey
import androidx.room.Query
import androidx.room.RoomDatabase
import androidx.room.Transaction
import androidx.room.Update
import com.ni7o.id5100.domain.Favorite
import com.ni7o.id5100.domain.FrameCursor
import com.ni7o.id5100.domain.Packet
import com.ni7o.id5100.domain.Radio
import kotlinx.coroutines.flow.Flow

@Entity(tableName = "radios", indices = [Index("address", unique = true), Index("bluetooth", unique = true)])
data class RadioEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val name: String,
    val address: String?,
    @Embedded(prefix = "cursor_") val cursor: FrameCursor? = null,
    val lastContactMs: Long? = null,
    val lastVersion: String? = null,
    val bluetooth: String? = null,
    @ColumnInfo(defaultValue = "0") val preferBluetooth: Boolean = false,
) {
    fun toDomain() = Radio(id, name, address, lastContactMs, lastVersion, bluetooth, preferBluetooth)
}

/**
 * A frame is the same frame when sequence, bridge uptime and bytes all agree, even across bridge restarts.
 * Bluetooth brings neither number, so there [seq] is 0, which no bridge uses, and [uptimeMs] is the phone's time.
 */
@Entity(
    tableName = "packets",
    foreignKeys = [
        ForeignKey(
            entity = RadioEntity::class,
            parentColumns = ["id"],
            childColumns = ["radioId"],
            onDelete = ForeignKey.CASCADE,
        ),
    ],
    indices = [
        Index("radioId", "seq", "uptimeMs", "hex", unique = true),
        Index("radioId", "ship", "station"),
    ],
)
data class PacketEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val radioId: Long,
    val seq: Long,
    val uptimeMs: Long,
    val heardAtMs: Long,
    val hex: String,
    /** Null when the frame cannot be read. */
    val station: String?,
    val ship: Boolean,
) {
    fun toDomain() = Packet(id, seq, heardAtMs, hex)
}

/** A starred memory ([channel]) or VFO frequency (no channel). */
@Entity(
    tableName = "favorites",
    foreignKeys = [
        ForeignKey(
            entity = RadioEntity::class,
            parentColumns = ["id"],
            childColumns = ["radioId"],
            onDelete = ForeignKey.CASCADE,
        ),
    ],
    indices = [Index("radioId")],
)
data class FavoriteEntity(
    @PrimaryKey(autoGenerate = true) val id: Long = 0,
    val radioId: Long,
    val channel: Int?,
    val hz: Long,
    val name: String,
    val memory: String,
) {
    fun toDomain() = Favorite(channel, hz, name, memory)
}

data class HeardRow(@Embedded val packet: PacketEntity, val heard: Int)

@Suppress("TooManyFunctions") // one small query each
@Dao
interface RadioDao {
    @Query("SELECT * FROM radios ORDER BY name COLLATE NOCASE, id")
    fun observeAll(): Flow<List<RadioEntity>>

    @Query("SELECT * FROM radios WHERE id = :id")
    fun observe(id: Long): Flow<RadioEntity?>

    @Query("SELECT * FROM radios WHERE id = :id")
    suspend fun find(id: Long): RadioEntity?

    @Query("SELECT * FROM radios WHERE address = :address")
    suspend fun findByAddress(address: String): RadioEntity?

    @Query("SELECT * FROM radios WHERE bluetooth = :bluetooth")
    suspend fun findByBluetooth(bluetooth: String): RadioEntity?

    @Insert
    suspend fun insert(radio: RadioEntity): Long

    @Query("UPDATE radios SET name = :name WHERE id = :id")
    suspend fun rename(id: Long, name: String)

    /** Another address may be another bridge, so its frames are read from the start. */
    @Query(
        "UPDATE radios SET address = :address, cursor_seq = NULL, cursor_uptimeMs = NULL, " +
            "cursor_startedAtMs = NULL WHERE id = :id",
    )
    suspend fun move(id: Long, address: String?)

    @Query("UPDATE radios SET bluetooth = :bluetooth WHERE id = :id")
    suspend fun setBluetooth(id: Long, bluetooth: String?)

    @Query("UPDATE radios SET preferBluetooth = :prefer WHERE id = :id")
    suspend fun setPreferBluetooth(id: Long, prefer: Boolean)

    @Query("UPDATE radios SET lastContactMs = :contactMs WHERE id = :id")
    suspend fun setContact(id: Long, contactMs: Long)

    @Query("DELETE FROM radios WHERE id = :id")
    suspend fun delete(id: Long)

    @Query("UPDATE radios SET lastVersion = :version WHERE id = :id AND address = :address")
    suspend fun setVersion(id: Long, address: String, version: String?)

    @Query(
        "UPDATE radios SET cursor_seq = :seq, cursor_uptimeMs = :uptimeMs, cursor_startedAtMs = :startedAtMs, " +
            "lastContactMs = :contactMs WHERE id = :id",
    )
    suspend fun setCursor(id: Long, seq: Long, uptimeMs: Long, startedAtMs: Long, contactMs: Long)
}

@Dao
interface PacketDao {
    @Insert(onConflict = OnConflictStrategy.IGNORE)
    suspend fun insert(packets: List<PacketEntity>)

    /**
     * Gives a packet first heard over Bluetooth the number the bridge has for it, so reading the same one over
     * Wi-Fi does not add it again. Leaves alone what already is in the list under that number.
     */
    @Query(
        "UPDATE packets SET seq = :seq, uptimeMs = :uptimeMs WHERE id = (" +
            "SELECT id FROM packets WHERE radioId = :radioId AND seq = 0 AND hex = :hex " +
            "AND ABS(heardAtMs - :heardAtMs) <= :withinMs ORDER BY ABS(heardAtMs - :heardAtMs) LIMIT 1) " +
            "AND NOT EXISTS (SELECT 1 FROM packets WHERE radioId = :radioId AND seq = :seq " +
            "AND uptimeMs = :uptimeMs AND hex = :hex)",
    )
    @Suppress("LongParameterList") // one query's values
    suspend fun adopt(radioId: Long, seq: Long, uptimeMs: Long, hex: String, heardAtMs: Long, withinMs: Long)

    @Query(
        "DELETE FROM packets WHERE radioId = :radioId AND id <= " +
            "(SELECT id FROM packets WHERE radioId = :radioId ORDER BY id DESC LIMIT 1 OFFSET :keep)",
    )
    suspend fun prune(radioId: Long, keep: Int)

    /** The newest packet of each station, newest first. Rows are added in the order they were heard. */
    @Transaction
    @Query(
        "SELECT p.*, g.heard FROM packets p JOIN " +
            "(SELECT MAX(id) AS newest, COUNT(*) AS heard FROM packets " +
            "WHERE radioId = :radioId AND ship = :ships AND station IS NOT NULL GROUP BY station) g " +
            "ON p.id = g.newest ORDER BY p.id DESC",
    )
    fun observeHeard(radioId: Long, ships: Boolean): Flow<List<HeardRow>>

    @Query(
        "SELECT * FROM packets WHERE radioId = :radioId AND ship = :ship AND station = :station " +
            "ORDER BY id DESC LIMIT :limit",
    )
    fun observeStation(radioId: Long, station: String, ship: Boolean, limit: Int): Flow<List<PacketEntity>>

    @Query("SELECT * FROM packets WHERE radioId = :radioId AND ship = :ships AND station IS NOT NULL ORDER BY id DESC")
    fun observeAll(radioId: Long, ships: Boolean): Flow<List<PacketEntity>>

    @Query("DELETE FROM packets WHERE radioId = :radioId AND ship = :ships")
    suspend fun clear(radioId: Long, ships: Boolean)

    @Query("SELECT COUNT(*) FROM packets WHERE radioId = :radioId AND station IS NULL")
    fun observeUnreadable(radioId: Long): Flow<Int>
}

@Dao
interface FavoriteDao {
    @Query("SELECT * FROM favorites WHERE radioId = :radioId ORDER BY id")
    fun observe(radioId: Long): Flow<List<FavoriteEntity>>

    @Query("SELECT * FROM favorites WHERE radioId = :radioId ORDER BY id")
    suspend fun all(radioId: Long): List<FavoriteEntity>

    @Insert
    suspend fun insert(favorite: FavoriteEntity)

    @Update
    suspend fun update(favorite: FavoriteEntity)

    @Delete
    suspend fun delete(favorites: List<FavoriteEntity>)
}

@Database(
    entities = [RadioEntity::class, PacketEntity::class, FavoriteEntity::class],
    version = 3,
    exportSchema = true,
    autoMigrations = [AutoMigration(from = 1, to = 2), AutoMigration(from = 2, to = 3)],
)
abstract class Id5100Db : RoomDatabase() {
    abstract fun radios(): RadioDao
    abstract fun packets(): PacketDao
    abstract fun favorites(): FavoriteDao
}
