package com.ni7o.id5100.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable

// Dark-first Nord M3 theme (house convention): dark is the default regardless
// of system setting; a light scheme exists for an eventual in-app toggle.
val NordDarkColorScheme = darkColorScheme(
    primary = Nord8,
    onPrimary = Nord0,
    secondary = Nord9,
    onSecondary = Nord0,
    tertiary = Nord7,
    onTertiary = Nord0,
    background = Nord0,
    onBackground = Nord4,
    surface = Nord0,
    onSurface = Nord4,
    surfaceVariant = Nord1,
    onSurfaceVariant = Nord4,
    surfaceContainerLowest = Nord0,
    surfaceContainerLow = Nord1,
    surfaceContainer = Nord1,
    surfaceContainerHigh = Nord2,
    surfaceContainerHighest = Nord2,
    primaryContainer = Nord10,
    onPrimaryContainer = Nord6,
    secondaryContainer = Nord10,
    onSecondaryContainer = Nord6,
    tertiaryContainer = Nord3,
    onTertiaryContainer = Nord6,
    outline = Nord3,
    outlineVariant = Nord3,
    error = NordRed,
    onError = Nord6,
)

val NordLightColorScheme = lightColorScheme(
    primary = Nord10,
    onPrimary = Nord6,
    secondary = Nord9,
    onSecondary = Nord6,
    tertiary = Nord7,
    onTertiary = Nord0,
    background = Nord6,
    onBackground = Nord0,
    surface = Nord6,
    onSurface = Nord0,
    surfaceVariant = Nord5,
    onSurfaceVariant = Nord1,
    outline = Nord3,
    error = NordRed,
    onError = Nord6,
)

@Composable
fun Id5100Theme(
    darkTheme: Boolean = true,
    content: @Composable () -> Unit,
) {
    MaterialTheme(
        colorScheme = if (darkTheme) NordDarkColorScheme else NordLightColorScheme,
        typography = Id5100Typography,
        content = content,
    )
}
