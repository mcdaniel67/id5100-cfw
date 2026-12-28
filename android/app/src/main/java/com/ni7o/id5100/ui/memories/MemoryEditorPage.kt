package com.ni7o.id5100.ui.memories

import androidx.activity.compose.BackHandler
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.ni7o.id5100.domain.Choice
import com.ni7o.id5100.domain.MEMORY_DUPLEXES
import com.ni7o.id5100.domain.MEMORY_MODES
import com.ni7o.id5100.domain.MEMORY_SKIPS
import com.ni7o.id5100.domain.MEMORY_TONES
import com.ni7o.id5100.domain.MemoryEntry
import com.ni7o.id5100.domain.title
import com.ni7o.id5100.domain.toneValues
import com.ni7o.id5100.domain.typedHz
import com.ni7o.id5100.ui.BackTopBar
import com.ni7o.id5100.ui.ChoiceMenu
import com.ni7o.id5100.ui.theme.NordOrange
import kotlinx.coroutines.delay

private const val WRITE_ENABLED_AFTER_MS = 500L
private const val UHF_HZ = 300_000_000L

/** Three steps: the form, then what changes, then the radio writes. */
@Composable
fun MemoryEditorPage(
    editor: MemoryEditor,
    memories: List<MemoryEntry>,
    onIntent: (MemoriesIntent) -> Unit,
    modifier: Modifier = Modifier,
) {
    val leave = { onIntent(MemoriesIntent.Back) }
    BackHandler(onBack = leave)
    val title = editor.record?.let { record -> record.fields?.let { "Memory ${record.label}" } ?: "New memory" }
    Scaffold(modifier = modifier, topBar = { BackTopBar(title ?: "Memory ${editor.channel}", leave) }) { padding ->
        Column(
            modifier = Modifier.fillMaxSize().padding(padding).verticalScroll(rememberScrollState()).padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            editor.note?.let { Text(it, color = NordOrange) }
            when {
                editor.record == null -> if (!editor.closed) Text("Reading…")
                editor.plan != null -> Review(editor, editor.plan, onIntent)
                !editor.closed -> Form(editor, memories, onIntent)
            }
            if (editor.closed) TextButton(onClick = { onIntent(MemoriesIntent.Back) }) { Text("Close") }
        }
    }
}

@Composable
private fun Review(editor: MemoryEditor, plan: MemoryPlan, onIntent: (MemoriesIntent) -> Unit) {
    Row(modifier = Modifier.fillMaxWidth()) {
        listOf("", "Now", "After").forEach {
            Text(it, modifier = Modifier.weight(1f), style = MaterialTheme.typography.labelLarge)
        }
    }
    plan.differences.forEach { line ->
        Row(modifier = Modifier.fillMaxWidth()) {
            val weight = if (line.changed) FontWeight.Bold else FontWeight.Normal
            Text(line.label, modifier = Modifier.weight(1f), color = MaterialTheme.colorScheme.onSurfaceVariant)
            Text(line.now, modifier = Modifier.weight(1f))
            Text(line.after, modifier = Modifier.weight(1f), fontWeight = weight)
        }
    }
    if (editor.closed) return
    /* A double tap on Review must not write. */
    var armed by remember { mutableStateOf(false) }
    LaunchedEffect(plan) {
        delay(WRITE_ENABLED_AFTER_MS)
        armed = true
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        TextButton(onClick = { onIntent(MemoriesIntent.Back) }, enabled = !editor.writing) { Text("Change more") }
        Button(onClick = { onIntent(MemoriesIntent.Write) }, enabled = armed && !editor.writing) {
            Text(if (plan.after == null) "Clear it" else "Write to radio")
        }
    }
}

@Suppress("CyclomaticComplexMethod") // one line for each field
@Composable
private fun Form(editor: MemoryEditor, memories: List<MemoryEntry>, onIntent: (MemoriesIntent) -> Unit) {
    val form = editor.form
    val before = editor.record?.fields
    val set = { changed: MemoryForm -> onIntent(MemoriesIntent.Form(changed)) }
    val number = KeyboardOptions(keyboardType = KeyboardType.Decimal)
    Field("Frequency, MHz", form.hz, number) { set(form.copy(hz = it)) }
    Field("Name", form.name) { set(form.copy(name = it)) }
    val modes = MEMORY_MODES.filter { it.first != "dv" || before?.mode == "dv" }
    Line("Mode", form.mode, modes) { set(form.copy(mode = it)) }
    Line("Duplex", form.duplex, MEMORY_DUPLEXES) { duplex ->
        val usual = if ((typedHz(form.hz) ?: 0) > UHF_HZ) "5" else "0.6"
        val offset = if (duplex != "off" && (typedHz(form.offset) ?: 0) == 0L) usual else form.offset
        set(form.copy(duplex = duplex, offset = offset))
    }
    if (form.duplex != "off") Field("Offset, MHz", form.offset, number) { set(form.copy(offset = it)) }
    val tones = MEMORY_TONES + if (before?.tone == "other") listOf("other" to "Keep as it is") else emptyList()
    Line("Tone", form.tone, tones) { tone ->
        val values = toneValues(tone)
        val value = if (form.toneValue in values) form.toneValue else if (tone == "dtcs") "023" else "100.0"
        set(form.copy(tone = tone, toneValue = if (values.isEmpty()) "" else value))
    }
    val values = toneValues(form.tone)
    if (values.isNotEmpty()) {
        Line("Tone value", form.toneValue, values.map { it to it }) { set(form.copy(toneValue = it)) }
    }
    val banks = listOf("" to "None") + ('A'..'Z').map { "$it" to "$it" }
    Line("Bank", form.bank, banks) { bank ->
        val place = if (bank.isEmpty()) "" else freePlaces(memories, bank, editor.channel).firstOrNull().orEmpty()
        set(form.copy(bank = bank, place = place))
    }
    if (form.bank.isNotEmpty()) {
        val free = freePlaces(memories, form.bank, editor.channel).map { it to it }
        Line("Place in bank", form.place, free) { set(form.copy(place = it)) }
    }
    Line("Scan skip", form.skip, MEMORY_SKIPS) { set(form.copy(skip = it)) }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(onClick = { onIntent(MemoriesIntent.Review) }) { Text("Review") }
        if (before != null) {
            TextButton(onClick = { onIntent(MemoriesIntent.ReviewClear) }) { Text("Clear ${before.title}") }
        }
    }
}

@Composable
private fun Field(
    label: String,
    value: String,
    keyboard: KeyboardOptions = KeyboardOptions.Default,
    onChange: (String) -> Unit,
) = OutlinedTextField(
    value = value,
    onValueChange = onChange,
    modifier = Modifier.fillMaxWidth(),
    label = { Text(label) },
    singleLine = true,
    keyboardOptions = keyboard,
)

@Composable
private fun Line(label: String, value: String, options: List<Pair<String, String>>, onChoose: (String) -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(label, modifier = Modifier.weight(1f))
        val shown = options.firstOrNull { it.first == value }?.second ?: value
        ChoiceMenu(shown, options.map { Choice(it.first, it.second) }, onChoose = onChoose)
    }
}
