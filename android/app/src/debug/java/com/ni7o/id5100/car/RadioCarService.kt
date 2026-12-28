package com.ni7o.id5100.car

import android.content.Intent
import androidx.car.app.CarAppService
import androidx.car.app.Screen
import androidx.car.app.Session
import androidx.car.app.SessionInfo
import androidx.car.app.validation.HostValidator
import com.ni7o.id5100.data.BridgeMonitor
import com.ni7o.id5100.data.RadioRepository
import com.ni7o.id5100.data.WallClock
import dagger.hilt.android.AndroidEntryPoint
import javax.inject.Inject

/** What the car screens read. They only read. */
class CarData @Inject constructor(
    val repository: RadioRepository,
    val monitor: BridgeMonitor,
    val clock: WallClock,
)

@AndroidEntryPoint
class RadioCarService : CarAppService() {
    @Inject lateinit var data: CarData

    /** Lets the desktop head unit in. A release build would need the list of known hosts instead. */
    override fun createHostValidator(): HostValidator = HostValidator.ALLOW_ALL_HOSTS_VALIDATOR

    override fun onCreateSession(sessionInfo: SessionInfo): Session = object : Session() {
        override fun onCreateScreen(intent: Intent): Screen = RadiosCarScreen(carContext, data)
    }
}
