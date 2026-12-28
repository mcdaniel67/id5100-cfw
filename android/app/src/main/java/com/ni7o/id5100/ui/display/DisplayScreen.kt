@file:Suppress("MagicNumber") // the layout of a 320 × 128 dot frame, eight rows to a byte

package com.ni7o.id5100.ui.display

import android.graphics.Bitmap
import androidx.compose.foundation.Image
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.FilterQuality
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.BezelKey
import com.ni7o.id5100.ui.FaceBezel
import com.ni7o.id5100.ui.theme.Nord0
import com.ni7o.id5100.ui.theme.Nord4
import com.ni7o.id5100.ui.theme.NordOrange

private const val WIDTH = 320
private const val HEIGHT = 128
private val RADIO_KEYS = listOf("menu", "home", "dr", "quick")
private val APP_KEYS = listOf("Prev", "Next", "Open", "Back", "Home")

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun DisplayScreen(
    state: DisplayState,
    onIntent: (DisplayIntent) -> Unit,
    onBack: () -> Unit,
    modifier: Modifier = Modifier,
) {
    Scaffold(modifier = modifier, topBar = { BackTopBar(state.radioName, onBack) }) { padding ->
        Column(
            modifier = Modifier.fillMaxSize().padding(padding).padding(12.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
                listOf(false to "Companion apps", true to "Radio screen").forEachIndexed { i, (mirror, label) ->
                    SegmentedButton(
                        selected = state.mirror == mirror,
                        onClick = { onIntent(DisplayIntent.Mirror(mirror)) },
                        shape = SegmentedButtonDefaults.itemShape(i, 2),
                        icon = {},
                    ) { Text(label) }
                }
            }
            FaceBezel {
                Lcd(state.pixels) { x, y -> onIntent(DisplayIntent.Tap(x, y)) }
                Row {
                    if (state.mirror) {
                        RADIO_KEYS.forEach { key ->
                            BezelKey(key.uppercase(), Modifier.weight(1f)) { onIntent(DisplayIntent.RadioKey(key)) }
                        }
                    } else {
                        APP_KEYS.forEachIndexed { i, key ->
                            BezelKey(key, Modifier.weight(1f)) { onIntent(DisplayIntent.AppKey(i + 1)) }
                        }
                    }
                }
            }
            Text(state.note)
            state.outcome?.let { Text(it, color = NordOrange) }
        }
    }
}

@Composable
private fun Lcd(pixels: ByteArray?, onTap: (Int, Int) -> Unit) {
    val image = remember(pixels) {
        Bitmap.createBitmap(lcdColors(pixels), WIDTH, HEIGHT, Bitmap.Config.ARGB_8888).asImageBitmap()
    }
    Image(
        bitmap = image,
        contentDescription = "Display. Tap it to use it",
        filterQuality = FilterQuality.None,
        contentScale = ContentScale.FillBounds,
        modifier = Modifier.fillMaxWidth().aspectRatio(WIDTH / HEIGHT.toFloat()).pointerInput(Unit) {
            detectTapGestures { at ->
                val x = (at.x * WIDTH / size.width).toInt().coerceIn(0, WIDTH - 1)
                val y = (at.y * HEIGHT / size.height).toInt().coerceIn(0, HEIGHT - 1)
                onTap(x, y)
            }
        },
    )
}

fun lcdColors(pixels: ByteArray?): IntArray {
    val ink = Nord0.toArgb()
    val paper = Nord4.toArgb()
    return IntArray(WIDTH * HEIGHT) { i ->
        val x = i % WIDTH
        val y = i / WIDTH
        val byte = pixels?.getOrNull(y / 8 * WIDTH + x)?.toInt() ?: 0
        if (byte ushr (y % 8) and 1 != 0) ink else paper
    }
}
