package com.ni7o.id5100.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.RequestMultiplePermissions
import androidx.compose.runtime.Composable
import com.ni7o.id5100.data.ble.BLUETOOTH_PERMISSIONS

/** Asks for the Nearby devices permission if need be, then runs [then] whatever the answer: it reports a refusal. */
@Composable
fun rememberWithBluetooth(then: () -> Unit): () -> Unit {
    val launcher = rememberLauncherForActivityResult(RequestMultiplePermissions()) { then() }
    return { launcher.launch(BLUETOOTH_PERMISSIONS) }
}
