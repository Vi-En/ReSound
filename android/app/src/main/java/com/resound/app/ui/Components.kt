package com.resound.app.ui

import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.animateDpAsState
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.resound.app.theme.ReSoundColors
import kotlin.math.log10
import kotlin.math.max

@Composable
fun HigGroupedCard(
    title: String? = null,
    modifier: Modifier = Modifier,
    content: @Composable ColumnScope.() -> Unit,
) {
    Column(modifier = modifier.fillMaxWidth()) {
        if (!title.isNullOrEmpty()) {
            Text(
                text = title.uppercase(),
                fontSize = 11.sp,
                fontWeight = FontWeight.SemiBold,
                letterSpacing = 0.5.sp,
                color = ReSoundColors.TextSecondary,
                modifier = Modifier.padding(start = 6.dp, bottom = 6.dp)
            )
        }
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .clip(RoundedCornerShape(12.dp))
                .background(ReSoundColors.Card)
                .border(0.75.dp, ReSoundColors.Hairline, RoundedCornerShape(12.dp))
                .padding(horizontal = 14.dp, vertical = 12.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
            content = content
        )
    }
}

@Composable
fun HigSettingRow(
    label: String,
    subtitle: String? = null,
    showDivider: Boolean = false,
    trailing: @Composable () -> Unit,
) {
    Column(modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(vertical = 4.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Column(modifier = Modifier.weight(1f).padding(end = 12.dp)) {
                Text(label, fontSize = 14.sp, fontWeight = FontWeight.Medium, color = ReSoundColors.TextPrimary)
                if (!subtitle.isNullOrEmpty()) {
                    Text(subtitle, fontSize = 11.sp, color = ReSoundColors.TextTertiary)
                }
            }
            trailing()
        }
        if (showDivider) {
            HorizontalDivider(
                thickness = 0.5.dp,
                color = ReSoundColors.Hairline,
                modifier = Modifier.padding(top = 8.dp)
            )
        }
    }
}

@Composable
fun HigSegmentedControl(
    items: List<String>,
    selectedIndex: Int,
    onSelected: (Int) -> Unit,
    modifier: Modifier = Modifier,
) {
    BoxWithConstraints(
        modifier = modifier
            .fillMaxWidth()
            .height(34.dp)
            .clip(RoundedCornerShape(9.dp))
            .background(ReSoundColors.Control)
            .border(0.5.dp, ReSoundColors.Hairline, RoundedCornerShape(9.dp))
            .padding(3.dp)
    ) {
        val segWidth = maxWidth / max(1, items.size)
        val thumbOffset by animateDpAsState(
            targetValue = segWidth * selectedIndex,
            animationSpec = spring(
                dampingRatio = Spring.DampingRatioNoBouncy,
                stiffness = Spring.StiffnessMedium
            ),
            label = "segmentThumb"
        )

        Box(
            modifier = Modifier
                .offset(x = thumbOffset)
                .width(segWidth)
                .fillMaxHeight()
                .clip(RoundedCornerShape(7.dp))
                .background(ReSoundColors.ControlActive)
                .border(0.5.dp, Color(0x22FFFFFF), RoundedCornerShape(7.dp))
        )

        Row(modifier = Modifier.fillMaxSize()) {
            items.forEachIndexed { idx, label ->
                val active = idx == selectedIndex
                Box(
                    modifier = Modifier
                        .weight(1f)
                        .fillMaxHeight()
                        .clickable(
                            interactionSource = remember { MutableInteractionSource() },
                            indication = null
                        ) { onSelected(idx) },
                    contentAlignment = Alignment.Center
                ) {
                    Text(
                        text = label,
                        fontSize = 12.sp,
                        fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal,
                        color = if (active) ReSoundColors.TextPrimary else ReSoundColors.TextSecondary,
                        maxLines = 1
                    )
                }
            }
        }
    }
}

@Composable
fun AcousticStatusOrb(
    running: Boolean,
    connected: Boolean,
    energy: Float,
    modifier: Modifier = Modifier,
) {
    val infinite = rememberInfiniteTransition(label = "orbPulse")
    val breath by infinite.animateFloat(
        initialValue = 0f,
        targetValue = 1f,
        animationSpec = infiniteRepeatable(
            animation = tween(durationMillis = if (connected) 1400 else 2000, easing = LinearEasing),
            repeatMode = RepeatMode.Reverse
        ),
        label = "breath"
    )
    val smoothEnergy by animateFloatAsState(
        targetValue = energy.coerceIn(0f, 1f),
        animationSpec = tween(durationMillis = 80),
        label = "energy"
    )
    val coreColor by animateColorAsState(
        targetValue = when {
            connected -> ReSoundColors.Green
            running -> ReSoundColors.Blue
            else -> ReSoundColors.TextTertiary
        },
        animationSpec = tween(durationMillis = 240),
        label = "coreColor"
    )

    Canvas(modifier = modifier.size(44.dp)) {
        val c = Offset(size.width / 2f, size.height / 2f)
        if (running) {
            val outerR = 13.dp.toPx() + breath * 4.dp.toPx() + smoothEnergy * 4.dp.toPx()
            drawCircle(color = coreColor.copy(alpha = 0.16f + smoothEnergy * 0.18f), radius = outerR, center = c)
            val midR = 10.dp.toPx() + breath * 2.dp.toPx()
            drawCircle(color = coreColor.copy(alpha = 0.28f), radius = midR, center = c)
        } else {
            drawCircle(color = Color(0x14FFFFFF), radius = 15.dp.toPx(), center = c)
        }
        drawCircle(color = coreColor, radius = 7.dp.toPx(), center = c)
    }
}

private fun linToNormDb(lin: Float): Float {
    if (lin <= 0.0005f) return 0f
    val db = (20f * log10(lin)).coerceIn(-60f, 0f)
    return (db + 60f) / 60f
}

@Composable
fun AudioLevelMeters(
    peakL: Float,
    peakR: Float,
    peakMic: Float,
    modifier: Modifier = Modifier,
) {
    val l by animateFloatAsState(linToNormDb(peakL), tween(70), label = "meterL")
    val r by animateFloatAsState(linToNormDb(peakR), tween(70), label = "meterR")
    val m by animateFloatAsState(linToNormDb(peakMic), tween(70), label = "meterMic")

    Column(modifier = modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        listOf("Out L" to l, "Out R" to r, "Mic" to m).forEach { (label, value) ->
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                Text(
                    label,
                    fontSize = 11.sp,
                    color = ReSoundColors.TextSecondary,
                    modifier = Modifier.width(40.dp)
                )
                Canvas(
                    modifier = Modifier
                        .weight(1f)
                        .height(8.dp)
                ) {
                    val corner = CornerRadius(4.dp.toPx(), 4.dp.toPx())
                    drawRoundRect(color = ReSoundColors.Control, size = size, cornerRadius = corner)
                    if (value > 0.01f) {
                        val brush = Brush.horizontalGradient(
                            0.0f to ReSoundColors.Green,
                            0.78f to ReSoundColors.Green,
                            0.90f to ReSoundColors.Orange,
                            1.0f to ReSoundColors.Red,
                        )
                        drawRoundRect(
                            brush = brush,
                            size = Size(size.width * value, size.height),
                            cornerRadius = corner
                        )
                    }
                }
            }
        }
    }
}

@Composable
fun LatencySplineChart(
    rttHistory: List<Double>,
    jitterHistory: List<Double>,
    modifier: Modifier = Modifier,
) {
    Canvas(
        modifier = modifier
            .fillMaxWidth()
            .height(104.dp)
            .clip(RoundedCornerShape(10.dp))
            .background(ReSoundColors.Sidebar)
            .padding(horizontal = 10.dp, vertical = 12.dp)
    ) {
        val maxVal = max(15.0, max(rttHistory.maxOrNull() ?: 0.0, jitterHistory.maxOrNull() ?: 0.0) * 1.25)

        fun buildPath(data: List<Double>): Path {
            val path = Path()
            if (data.size < 2) return path
            val pts = data.mapIndexed { idx, v ->
                val x = size.width * idx / max(1, data.size - 1)
                val norm = (v / maxVal).coerceIn(0.0, 1.0).toFloat()
                val y = size.height - size.height * norm
                Offset(x, y)
            }
            path.moveTo(pts.first().x, pts.first().y)
            for (i in 0 until pts.size - 1) {
                val p1 = pts[i]
                val p2 = pts[i + 1]
                val cx = (p1.x + p2.x) * 0.5f
                path.cubicTo(cx, p1.y, cx, p2.y, p2.x, p2.y)
            }
            return path
        }

        if (rttHistory.size >= 2) {
            val line = buildPath(rttHistory)
            val fill = Path().apply {
                addPath(line)
                lineTo(size.width, size.height)
                lineTo(0f, size.height)
                close()
            }
            drawPath(
                path = fill,
                brush = Brush.verticalGradient(
                    listOf(ReSoundColors.Blue.copy(alpha = 0.28f), Color.Transparent)
                )
            )
            drawPath(
                path = line,
                color = ReSoundColors.Blue,
                style = Stroke(width = 2.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
            )
        }

        if (jitterHistory.size >= 2) {
            drawPath(
                path = buildPath(jitterHistory),
                color = ReSoundColors.Green,
                style = Stroke(width = 1.5.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
            )
        }
    }
}

@Composable
fun MetricTile(label: String, value: String, accent: Color, modifier: Modifier = Modifier) {
    Column(
        modifier = modifier
            .clip(RoundedCornerShape(9.dp))
            .background(ReSoundColors.Sidebar)
            .border(0.5.dp, ReSoundColors.Hairline, RoundedCornerShape(9.dp))
            .padding(horizontal = 10.dp, vertical = 8.dp)
    ) {
        Text(label, fontSize = 10.sp, fontWeight = FontWeight.SemiBold, color = ReSoundColors.TextTertiary)
        Spacer(modifier = Modifier.height(2.dp))
        Text(
            value,
            fontSize = 13.sp,
            fontWeight = FontWeight.SemiBold,
            fontFamily = FontFamily.Monospace,
            color = accent
        )
    }
}
