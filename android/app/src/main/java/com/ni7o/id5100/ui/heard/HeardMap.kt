@file:Suppress("MagicNumber") // sizes of the drawn markers in dp

package com.ni7o.id5100.ui.heard

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.drawable.BitmapDrawable
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clipToBounds
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import com.ni7o.id5100.domain.Heard
import com.ni7o.id5100.domain.inDistress
import com.ni7o.id5100.domain.symbolOf
import com.ni7o.id5100.ui.theme.Nord0
import com.ni7o.id5100.ui.theme.Nord6
import com.ni7o.id5100.ui.theme.Nord8
import com.ni7o.id5100.ui.theme.NordGreen
import com.ni7o.id5100.ui.theme.NordOrange
import com.ni7o.id5100.ui.theme.NordRed
import com.ni7o.id5100.ui.theme.NordYellow
import java.io.File
import org.osmdroid.config.Configuration
import org.osmdroid.tileprovider.MapTileProviderBasic
import org.osmdroid.tileprovider.modules.INetworkAvailablityCheck
import org.osmdroid.tileprovider.tilesource.TileSourceFactory
import org.osmdroid.tileprovider.util.SimpleRegisterReceiver
import org.osmdroid.util.BoundingBox
import org.osmdroid.util.GeoPoint
import org.osmdroid.views.CustomZoomButtonsController
import org.osmdroid.views.MapView
import org.osmdroid.views.overlay.Marker
import org.osmdroid.views.overlay.Polyline

private const val CLOSE_ZOOM = 13.0
private const val FIT_ZOOM = 12.0

/** After the D878 app's map: osmdroid with OpenStreetMap tiles, kept in this app's own cache. */
@Composable
fun HeardMap(state: HeardState, nowMs: Long, onSelect: (String?) -> Unit, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    val map = remember { openMap(context) }
    val icons = remember { HashMap<String, BitmapDrawable>() }
    val fitted = remember { mutableSetOf<Boolean>() }
    DisposableEffect(map) {
        map.onResume()
        onDispose {
            map.onPause()
            map.onDetach()
        }
    }
    val placed = state.heard.filter { it.position != null }
    val selected = state.choices.selected
    LaunchedEffect(placed, selected, nowMs / 60_000) {
        map.overlays.clear()
        placed.filter { it.track.size > 1 }.forEach { map.overlays.add(trail(map, it)) }
        placed.reversed().forEach { heard ->
            val look = lookOf(heard, heard.name == selected, nowMs)
            map.overlays.add(marker(map, heard, icons.getOrPut(look.key) { look.draw(context) }, onSelect))
        }
        map.invalidate()
    }
    LaunchedEffect(placed.isEmpty(), state.choices.ships) {
        if (placed.isEmpty() || !fitted.add(state.choices.ships)) return@LaunchedEffect
        val points = placed.map { it.point }
        map.post {
            if (points.size == 1) {
                map.controller.setZoom(FIT_ZOOM)
                map.controller.setCenter(points.single())
            } else {
                map.zoomToBoundingBox(BoundingBox.fromGeoPoints(points).increaseByScale(1.2f), false, 0, FIT_ZOOM, 0L)
            }
        }
    }
    LaunchedEffect(selected) {
        val point = placed.firstOrNull { it.name == selected }?.point ?: return@LaunchedEffect
        map.controller.animateTo(point, maxOf(map.zoomLevelDouble, CLOSE_ZOOM), null)
    }
    Box(modifier = modifier.fillMaxSize().clipToBounds()) {
        AndroidView({ map }, Modifier.fillMaxSize())
        Text(
            "© OpenStreetMap contributors",
            modifier = Modifier.align(Alignment.TopStart).padding(4.dp),
            style = MaterialTheme.typography.labelSmall,
            color = Nord0,
        )
    }
}

private val Heard.point get() = GeoPoint(position!!.latitude, position.longitude)

private fun openMap(context: Context): MapView {
    Configuration.getInstance().apply {
        osmdroidBasePath = File(context.filesDir, "osmdroid")
        osmdroidTileCache = File(context.cacheDir, "tiles")
        userAgentValue = "ID5100Companion/0.2" // OpenStreetMap wants to know the app, not who runs it
    }
    /* osmdroid's own check for internet says no on some phones; the request itself knows better. */
    val online = object : INetworkAvailablityCheck {
        override fun getNetworkAvailable() = true
        override fun getWiFiNetworkAvailable() = true
        override fun getCellularDataNetworkAvailable() = true

        @Deprecated("Required by the interface")
        override fun getRouteToPathExists(hostAddress: Int) = true
    }
    val tiles = MapTileProviderBasic(SimpleRegisterReceiver(context), online, TileSourceFactory.MAPNIK, context, null)
    return MapView(context, tiles).apply {
        isTilesScaledToDpi = true
        setMultiTouchControls(true)
        zoomController.setVisibility(CustomZoomButtonsController.Visibility.NEVER)
        minZoomLevel = 2.0
        controller.setZoom(2.0)
    }
}

private fun trail(map: MapView, heard: Heard) = Polyline(map).apply {
    setPoints(heard.track.map { GeoPoint(it.latitude, it.longitude) })
    outlinePaint.color = Nord8.toArgb()
    outlinePaint.strokeWidth = 2 * map.resources.displayMetrics.density
    setOnClickListener { _, _, _ -> false }
}

private fun marker(map: MapView, heard: Heard, image: BitmapDrawable, onSelect: (String?) -> Unit) = Marker(map).apply {
    position = heard.point
    icon = image
    setAnchor(Marker.ANCHOR_CENTER, 20f / 64f)
    setInfoWindow(null)
    setOnMarkerClickListener { _, _ ->
        onSelect(heard.name)
        true
    }
}

/** How a marker looks. Two with the same [key] share one picture. */
private data class Look(
    val label: String,
    val symbol: String?,
    val color: Int,
    val course: Int?,
    val selected: Boolean,
    val old: Boolean,
) {
    val key get() = toString()

    fun draw(context: Context): BitmapDrawable {
        val d = context.resources.displayMetrics.density
        val alpha = if (old) 128 else 255
        fun paint(color: Color) = Paint(Paint.ANTI_ALIAS_FLAG).also { it.color = color.toArgb(); it.alpha = alpha }
        val text = paint(Nord6).apply {
            textSize = 11 * d
            typeface = Typeface.DEFAULT_BOLD
            textAlign = Paint.Align.CENTER
        }
        val labelWidth = text.measureText(label) + 12 * d
        val width = maxOf(labelWidth, 44 * d)
        val bitmap = Bitmap.createBitmap(width.toInt(), (64 * d).toInt(), Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        val middle = width / 2
        canvas.drawCircle(middle, 20 * d, 19 * d, paint(if (selected) Nord8 else Nord0))
        if (symbol != null) {
            val emoji = paint(Nord6).apply { textSize = 24 * d; textAlign = Paint.Align.CENTER }
            canvas.drawText(symbol, middle, 28 * d, emoji)
        } else {
            canvas.save()
            canvas.translate(middle, 20 * d)
            canvas.rotate((course ?: 0).toFloat())
            canvas.drawPath(shipShape(d), Paint(Paint.ANTI_ALIAS_FLAG).also { it.color = color; it.alpha = alpha })
            canvas.restore()
        }
        val pill = RectF(middle - labelWidth / 2, 44 * d, middle + labelWidth / 2, 62 * d)
        canvas.drawRoundRect(pill, 9 * d, 9 * d, paint(Nord0))
        canvas.drawText(label, middle, 57 * d, text)
        return BitmapDrawable(context.resources, bitmap)
    }

    /** An arrow for what moves, a dot for what does not. */
    private fun shipShape(d: Float) = Path().apply {
        if (course == null) {
            addCircle(0f, 0f, 6 * d, Path.Direction.CW)
        } else {
            moveTo(0f, -11 * d)
            lineTo(7 * d, 10 * d)
            lineTo(0f, 5 * d)
            lineTo(-7 * d, 10 * d)
            close()
        }
    }
}

private fun lookOf(heard: Heard, selected: Boolean, nowMs: Long): Look {
    val ship = heard.ship ?: return Look(heard.name, symbolOf(heard.position), 0, null, selected, old = false)
    val color = when {
        inDistress(heard.name, ship) -> NordRed
        ship.what == "Boat" -> NordGreen
        ship.what == "Ship" -> if (selected) NordYellow else Nord8
        else -> NordOrange
    }
    val course = ship.course.takeIf { ship.moving }
    return Look(heard.title, null, color.toArgb(), course, selected, nowMs - heard.lastMs > SHIP_OLD_MS)
}
