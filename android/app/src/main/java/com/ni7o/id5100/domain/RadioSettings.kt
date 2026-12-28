@file:Suppress("MagicNumber") // units the radio stores its settings in

package com.ni7o.id5100.domain

import java.util.Locale
import kotlin.math.abs

/** One of the radio's menu settings: its name, how to show its value, and the highest one it may be set to. */
data class RadioSetting(
    val id: Int,
    val name: String,
    val options: List<String>,
    /** How to show a number, when there are no [options]. */
    val format: String,
    /** Null: only the radio itself can change it. */
    val highest: Int?,
) {
    fun text(values: List<Int>): String {
        val value = values.getOrNull(id) ?: return "?"
        return text(value, values.getOrNull(id + 1) ?: 0)
    }

    fun text(value: Int, next: Int = 0): String = if (options.isNotEmpty()) {
        options.getOrNull(value) ?: "? ($value)"
    } else {
        when (format) {
            "n1" -> "${value + 1}"
            "off" -> if (value == 0) "OFF" else "$value"
            "hex" -> "%02Xh".format(Locale.ROOT, value)
            "mmin" -> "%.2f'".format(Locale.ROOT, value / 1000.0)
            "utc" -> {
                val minutes = if (value > 32_767) value - 65_536 else value
                "%s%d:%02d".format(Locale.ROOT, if (minutes < 0) "−" else "+", abs(minutes) / 60, abs(minutes) % 60)
            }
            "hm" -> "%d:%02d".format(Locale.ROOT, value, next)
            else -> "$value"
        }
    }

    val choices: List<Choice> get() = highest?.let { top -> (0..top).map { Choice("$it", text(it)) } }.orEmpty()
}

data class SettingGroup(val name: String, val settings: List<RadioSetting>)

fun findSettings(all: List<SettingGroup>, typed: String): List<SettingGroup> {
    val text = typed.trim()
    return all.mapNotNull { group ->
        val hit = group.settings.filter { group.name.contains(text, true) || it.name.contains(text, true) }
        if (hit.isEmpty()) null else group.copy(settings = hit)
    }
}
