@file:Suppress("MagicNumber") // the drawing of a knob, in parts of its radius

package com.ni7o.id5100.ui.control

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.input.pointer.PointerInputScope
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Side
import com.ni7o.id5100.domain.SideId
import com.ni7o.id5100.domain.heldStep
import com.ni7o.id5100.ui.theme.Bezel
import com.ni7o.id5100.ui.theme.Knob
import com.ni7o.id5100.ui.theme.Nord3
import com.ni7o.id5100.ui.theme.Nord4
import kotlin.math.PI
import kotlin.math.atan2
import kotlin.math.sign
import kotlinx.coroutines.delay

private const val HOLD_AFTER_MS = 400L
private const val HOLD_EVERY_MS = 40L
private const val CLICK_DEGREES = 18f
private const val TURN = 360f
private const val RIDGES = 40
private const val VFO_AHEAD = 20
private const val MEMORIES_AHEAD = 5

/** One side's DIAL: turn it, or use the buttons for one step. */
@Composable
fun Dial(id: SideId, side: Side, busy: Boolean, send: (String) -> Unit) {
    val step = { clicks: Int -> send("dial ${id.letter} $clicks") }
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.SpaceBetween,
    ) {
        StepButton("−", "Side ${id.name} down", side.mode, busy) { step(-it) }
        val knob = Modifier.weight(1f, fill = false).size(76.dp).aspectRatio(1f)
        TuningKnob(id, side.mode, busy, knob, step)
        StepButton("+", "Side ${id.name} up", side.mode, busy) { step(it) }
    }
}

/** Clicks turned while the radio is busy go out together, or one by one where it moves one at a time. */
@Composable
private fun TuningKnob(id: SideId, mode: String, busy: Boolean, modifier: Modifier, step: (Int) -> Unit) {
    var angle by remember { mutableFloatStateOf(0f) }
    var waiting by remember(mode) { mutableIntStateOf(0) }
    val haptics = LocalHapticFeedback.current
    val ahead = if (mode == "vfo") VFO_AHEAD else MEMORIES_AHEAD
    val click by rememberUpdatedState { clicks: Int ->
        angle = (angle + clicks * CLICK_DEGREES) % TURN
        waiting = (waiting + clicks).coerceIn(-ahead, ahead)
        haptics.performHapticFeedback(HapticFeedbackType.SegmentTick)
    }
    LaunchedEffect(waiting, busy) {
        if (waiting == 0 || busy) return@LaunchedEffect
        val clicks = if (mode == "vfo") waiting else waiting.sign
        waiting -= clicks
        step(clicks)
    }
    Canvas(modifier.testTag("dial ${id.letter}").pointerInput(Unit) { detectTurns { click(it) } }) {
        val r = size.minDimension / 2
        drawCircle(Bezel, r)
        repeat(RIDGES) { i ->
            rotate(angle + i * TURN / RIDGES) {
                drawLine(Nord3, center - Offset(0f, r * 0.98f), center - Offset(0f, r * 0.86f), 1.5.dp.toPx())
            }
        }
        drawCircle(Knob, r * 0.8f)
        drawCircle(Nord3, r * 0.8f, style = Stroke(1.dp.toPx()))
        rotate(angle) {
            val (outer, inner) = center - Offset(0f, r * 0.68f) to center - Offset(0f, r * 0.42f)
            drawLine(Nord4, outer, inner, 3.dp.toPx(), StrokeCap.Round)
        }
    }
}

/** Calls [onClick] with 1 or −1 for each click of a finger going round the middle. */
private suspend fun PointerInputScope.detectTurns(onClick: (Int) -> Unit) = awaitEachGesture {
    val middle = Offset(size.width / 2f, size.height / 2f)
    val degrees = { at: Offset -> atan2(at.y - middle.y, at.x - middle.x) * 180f / PI.toFloat() }
    val down = awaitFirstDown()
    down.consume() // the page does not scroll from here
    var last = degrees(down.position)
    var turned = 0f
    while (true) {
        val change = awaitPointerEvent().changes.firstOrNull { it.id == down.id }
        change?.consume()
        if (change == null || !change.pressed) break
        val now = degrees(change.position)
        val near = (change.position - middle).getDistance() < size.width / 8f // no direction so near the middle
        if (!near) turned += (now - last + TURN * 1.5f) % TURN - TURN / 2
        last = now
        while (turned >= CLICK_DEGREES) { turned -= CLICK_DEGREES; onClick(1) }
        while (turned <= -CLICK_DEGREES) { turned += CLICK_DEGREES; onClick(-1) }
    }
}

/** Holding repeats, faster the longer it lasts. Never more than one step waits, so it stops where you let go. */
@Composable
private fun StepButton(sign: String, label: String, mode: String, busy: Boolean, step: (Int) -> Unit) {
    var held by remember { mutableStateOf(false) }
    var repeats by remember { mutableIntStateOf(0) }
    val nowBusy by rememberUpdatedState(busy)
    val nowMode by rememberUpdatedState(mode)
    val nowStep by rememberUpdatedState(step)
    LaunchedEffect(held) {
        if (!held) return@LaunchedEffect
        delay(HOLD_AFTER_MS)
        while (true) {
            if (!nowBusy) nowStep(heldStep(nowMode, repeats++))
            delay(HOLD_EVERY_MS)
        }
    }
    FilledTonalButton(
        onClick = {
            if (repeats == 0) nowStep(1) // else this ends a hold
            repeats = 0
        },
        shape = CircleShape,
        contentPadding = PaddingValues(0.dp),
        colors = ButtonDefaults.filledTonalButtonColors(
            containerColor = MaterialTheme.colorScheme.surfaceContainerHigh,
            contentColor = MaterialTheme.colorScheme.onSurface,
        ),
        modifier = Modifier
            .size(48.dp)
            .semantics { contentDescription = label }
            .pointerInput(Unit) {
                awaitEachGesture {
                    awaitFirstDown(requireUnconsumed = false)
                    repeats = 0
                    held = true
                    waitForUpOrCancellation()
                    held = false
                }
            },
    ) { Text(sign, style = MaterialTheme.typography.titleLarge) }
}
