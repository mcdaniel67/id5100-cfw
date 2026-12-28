package com.ni7o.id5100.data

import android.content.Context
import android.database.sqlite.SQLiteDatabase
import androidx.room.Room
import androidx.test.core.app.ApplicationProvider
import com.ni7o.id5100.data.db.Id5100Db
import com.ni7o.id5100.domain.Favorite
import java.io.File
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.runBlocking
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import org.junit.Assert.assertEquals
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

@RunWith(RobolectricTestRunner::class)
class MigrationTest {
    private val context: Context = ApplicationProvider.getApplicationContext()

    /** Builds the database exactly as version 1 exported it. */
    private fun createVersion1(db: SQLiteDatabase) {
        val schema = File("schemas/com.ni7o.id5100.data.db.Id5100Db/1.json").readText()
        val database = Json.parseToJsonElement(schema).jsonObject.getValue("database").jsonObject
        for (entity in database.getValue("entities").jsonArray.map { it.jsonObject }) {
            val table = entity.getValue("tableName").jsonPrimitive.content
            val sql = listOf(entity) + entity["indices"]?.jsonArray.orEmpty().map { it.jsonObject }
            sql.forEach { db.execSQL(it.getValue("createSql").jsonPrimitive.content.replace("\${TABLE_NAME}", table)) }
        }
        database.getValue("setupQueries").jsonArray.forEach { db.execSQL(it.jsonPrimitive.content) }
        db.version = 1
    }

    @Test
    fun `radios, cursors and packets survive the update`() = runBlocking {
        val file = context.getDatabasePath("old.db").apply { parentFile?.mkdirs() }
        SQLiteDatabase.openOrCreateDatabase(file, null).use { old ->
            createVersion1(old)
            old.execSQL("INSERT INTO radios (id, name, address, cursor_seq, cursor_uptimeMs, cursor_startedAtMs) " +
                "VALUES (4, 'Truck', '192.0.2.5', 9, 1000, 500)")
            val hex = ax25("NI7O-9", ">hello")
            old.execSQL("INSERT INTO packets (radioId, seq, uptimeMs, heardAtMs, hex, station, ship) " +
                "VALUES (4, 9, 900, 70, '$hex', 'NI7O-9', 0)")
        }
        val db = Room.databaseBuilder(context, Id5100Db::class.java, "old.db").build()
        val repository = RadioRepository(db)
        val radio = checkNotNull(repository.radio(4).first())
        assertEquals("Truck" to "192.0.2.5", radio.name to radio.address)
        assertEquals(null to false, radio.bluetooth to radio.preferBluetooth)
        assertEquals(9L, repository.cursor(4)?.seq)
        assertEquals("NI7O-9", repository.heard(4, false).first().single().name)
        repository.save(4, "Truck", "", "02:00:00:00:00:01")
        assertEquals(null, repository.radio(4).first()?.address)
        repository.toggleFavorite(4, Favorite(89, 442_625_000, "HOME", "A73"))
        assertEquals("HOME", repository.favorites(4).first().single().name)
        repository.delete(4)
        assertEquals(0, repository.favorites(4).first().size)
        assertEquals("still tied to its radio", 0, repository.heard(4, false).first().size)
        db.close()
    }
}
