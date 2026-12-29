package com.resound.app.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

object ReSoundColors {
    val Canvas = Color(0xFF161618)
    val Sidebar = Color(0xFF1C1C1E)
    val Card = Color(0xFF222225)
    val Control = Color(0xFF2C2C2E)
    val ControlActive = Color(0xFF444448)
    val Hairline = Color(0x14FFFFFF)

    val TextPrimary = Color(0xFFF5F5F7)
    val TextSecondary = Color(0xFF98989D)
    val TextTertiary = Color(0xFF636366)

    val Blue = Color(0xFF0A84FF)
    val Green = Color(0xFF30D158)
    val Orange = Color(0xFFFF9F0A)
    val Red = Color(0xFFFF453A)
}

private val ReSoundDarkColors = darkColorScheme(
    primary = ReSoundColors.Blue,
    secondary = ReSoundColors.Green,
    error = ReSoundColors.Red,
    background = ReSoundColors.Canvas,
    surface = ReSoundColors.Card,
    surfaceVariant = ReSoundColors.Control,
    onPrimary = Color.White,
    onBackground = ReSoundColors.TextPrimary,
    onSurface = ReSoundColors.TextPrimary,
    onSurfaceVariant = ReSoundColors.TextSecondary,
)

@Composable
fun ReSoundTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = ReSoundDarkColors,
        content = content
    )
}
