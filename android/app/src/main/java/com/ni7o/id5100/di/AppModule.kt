package com.ni7o.id5100.di

import android.content.Context
import androidx.room.Room
import com.ni7o.id5100.data.AndroidDocuments
import com.ni7o.id5100.data.ControlTiming
import com.ni7o.id5100.data.Documents
import com.ni7o.id5100.data.PollTiming
import com.ni7o.id5100.data.WallClock
import com.ni7o.id5100.data.ble.AndroidBleScanner
import com.ni7o.id5100.data.ble.BleScanner
import com.ni7o.id5100.data.ble.BleTransport
import com.ni7o.id5100.data.ble.GattTransport
import com.ni7o.id5100.data.db.Id5100Db
import dagger.Module
import dagger.Provides
import dagger.hilt.InstallIn
import dagger.hilt.android.qualifiers.ApplicationContext
import dagger.hilt.components.SingletonComponent
import javax.inject.Qualifier
import javax.inject.Singleton
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob

/** Lives as long as the process. */
@Qualifier
annotation class AppScope

@Module
@InstallIn(SingletonComponent::class)
object AppModule {
    private const val DATABASE_NAME = "id5100.db"

    @Provides
    @Singleton
    fun provideDb(@ApplicationContext context: Context): Id5100Db =
        Room.databaseBuilder(context, Id5100Db::class.java, DATABASE_NAME).build()

    @Provides
    @Singleton
    @AppScope
    fun provideAppScope(): CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.Default)

    @Provides
    fun provideClock(): WallClock = WallClock(System::currentTimeMillis)

    @Provides
    fun provideTiming(): PollTiming = PollTiming()

    @Provides
    fun provideControlTiming(): ControlTiming = ControlTiming()

    @Provides
    fun provideDocuments(documents: AndroidDocuments): Documents = documents

    @Provides
    fun provideBleTransport(gatt: GattTransport): BleTransport = gatt

    @Provides
    fun provideBleScanner(scanner: AndroidBleScanner): BleScanner = scanner
}
