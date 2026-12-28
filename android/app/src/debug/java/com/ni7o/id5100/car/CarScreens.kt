package com.ni7o.id5100.car

import androidx.car.app.CarContext
import androidx.car.app.Screen
import androidx.car.app.model.Action
import androidx.car.app.model.ItemList
import androidx.car.app.model.ListTemplate
import androidx.car.app.model.Pane
import androidx.car.app.model.PaneTemplate
import androidx.car.app.model.Row
import androidx.car.app.model.Template
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.lifecycleScope
import androidx.lifecycle.repeatOnLifecycle
import com.ni7o.id5100.domain.BridgeSnapshot
import com.ni7o.id5100.domain.HeardStation
import com.ni7o.id5100.domain.Radio
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.flow
import kotlinx.coroutines.flow.onStart
import kotlinx.coroutines.launch

private const val CLOCK_EVERY_MS = 15_000L

/** What every car shows (content_limit_list). Some allow more, but only those with API level 2 can be asked. */
private const val LIST_ROWS = 6

/** Redraws only when what it shows has changed, and reads the bridge only while it is on the display. */
abstract class LiveScreen<T : Any>(context: CarContext, protected val data: CarData) : Screen(context) {
    protected var shown: T? = null
        private set

    protected abstract fun content(): Flow<T>

    /** Subclasses call this last in their constructor. */
    protected fun start() {
        lifecycleScope.launch {
            repeatOnLifecycle(Lifecycle.State.STARTED) {
                content().distinctUntilChanged().collect {
                    shown = it
                    onShown(it)
                    invalidate()
                }
            }
        }
    }

    protected open fun onShown(content: T) = Unit

    protected fun now(): Flow<Long> = flow {
        while (true) {
            emit(data.clock.nowMs())
            delay(CLOCK_EVERY_MS)
        }
    }

    protected fun bridge(radioId: Long): Flow<BridgeSnapshot> =
        data.monitor.watch(radioId).onStart { emit(BridgeSnapshot()) }
}

private fun CarRow.toRow(onClick: (() -> Unit)? = null): Row = Row.Builder().setTitle(title).apply {
    lines.forEach(::addText)
    if (onClick != null) setBrowsable(true).setOnClickListener(onClick)
}.build()

/** Every remembered radio with its connection. The only one is opened at once. */
class RadiosCarScreen(context: CarContext, data: CarData) :
    LiveScreen<List<Pair<Radio, String>>>(context, data) {
    private var opened = false

    init { start() }

    override fun content() = combine(data.repository.radios, data.monitor.watchAll()) { radios, bridges ->
        /* Without the time of the last contact, which changes every few seconds and is not shown. */
        radios.map { it.copy(lastContactMs = null) to carConnection(bridges[it.id] ?: BridgeSnapshot()) }
    }

    override fun onShown(content: List<Pair<Radio, String>>) {
        if (!opened && content.size == 1) open(content.single().first)
        opened = true
    }

    private fun open(radio: Radio) = screenManager.push(RadioCarScreen(carContext, data, radio))

    override fun onGetTemplate(): Template {
        val template = ListTemplate.Builder().setTitle("ID-5100").setHeaderAction(Action.APP_ICON)
        val radios = shown ?: return template.setLoading(true).build()
        val list = ItemList.Builder().setNoItemsMessage("Add a radio in the phone app first")
        radios.take(LIST_ROWS).forEach { (radio, connection) ->
            list.addItem(CarRow(radio.name, listOf(connection)).toRow { open(radio) })
        }
        return template.setSingleList(list.build()).build()
    }
}

/** Connection, both sides and the last station heard, on one unchanging layout. */
class RadioCarScreen(context: CarContext, data: CarData, private val radio: Radio) :
    LiveScreen<List<CarRow>>(context, data) {
    init { start() }

    override fun content() =
        combine(bridge(radio.id), data.repository.heard(radio.id, ships = false), now(), ::statusRows)

    override fun onGetTemplate(): Template {
        val pane = Pane.Builder()
        val rows = shown
        if (rows == null) {
            pane.setLoading(true)
        } else {
            rows.forEach { pane.addRow(it.toRow()) }
            pane.addAction(
                Action.Builder().setTitle("Last Heard")
                    .setOnClickListener { screenManager.push(LastHeardCarScreen(carContext, data, radio)) }
                    .build(),
            )
        }
        return PaneTemplate.Builder(pane.build()).setTitle(radio.name).setHeaderAction(Action.BACK).build()
    }
}

/**
 * The stations that were on top when this was opened. Their times stay current, but newer stations show only
 * when it is opened again: a changed list would use up the car's five steps while nobody touches anything.
 */
class LastHeardCarScreen(context: CarContext, data: CarData, private val radio: Radio) :
    LiveScreen<List<CarRow>>(context, data) {
    private var listed = emptyList<HeardStation>()

    init { start() }

    override fun content() = combine(
        bridge(radio.id), // keeps new packets coming in
        data.repository.heard(radio.id, ships = false),
        now(),
    ) { _, heard, nowMs ->
        val latest = heard.associateBy { it.name }
        listed = if (listed.isEmpty()) heard.take(LIST_ROWS) else listed.map { latest[it.name] ?: it }
        listed.map { CarRow(it.name, listOf(heardLine(it, nowMs))) }
    }

    override fun onGetTemplate(): Template {
        val template = ListTemplate.Builder().setTitle("Last Heard").setHeaderAction(Action.BACK)
        val rows = shown ?: return template.setLoading(true).build()
        val list = ItemList.Builder().setNoItemsMessage("No stations heard yet")
        rows.forEach { list.addItem(it.toRow()) }
        return template.setSingleList(list.build()).build()
    }
}
