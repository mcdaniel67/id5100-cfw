package com.ni7o.id5100.data

import android.content.Context
import android.net.Uri
import dagger.hilt.android.qualifiers.ApplicationContext
import java.io.IOException
import javax.inject.Inject
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext

/** Files the owner picked in Android's own file screen. */
interface Documents {
    suspend fun read(uri: String): String
    suspend fun write(uri: String, text: String)
}

class AndroidDocuments @Inject constructor(@ApplicationContext private val context: Context) : Documents {
    override suspend fun read(uri: String): String = withContext(Dispatchers.IO) {
        val stream = context.contentResolver.openInputStream(Uri.parse(uri)) ?: throw IOException("cannot be opened")
        val bytes = stream.use { it.readNBytes(MAX_BYTES + 1) }
        if (bytes.size > MAX_BYTES) throw IOException("too big to be a memory backup")
        bytes.decodeToString()
    }

    override suspend fun write(uri: String, text: String) = withContext(Dispatchers.IO) {
        val stream = context.contentResolver.openOutputStream(Uri.parse(uri), "wt")
            ?: throw IOException("cannot be opened")
        stream.use { it.write(text.encodeToByteArray()) }
    }

    private companion object {
        const val MAX_BYTES = 500_000
    }
}
