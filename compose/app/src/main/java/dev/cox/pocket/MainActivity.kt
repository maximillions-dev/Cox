package dev.cox.pocket

import android.content.Context
import android.os.Build
import android.os.Bundle
import android.os.SystemClock
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.selection.selectableGroup
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.semantics.*
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlinx.coroutines.delay

private val Ink = Color(0xFF101211)
private val Tile = Color(0xFF202321)
private val Control = Color(0xFF292D2A)
private val Lime = Color(0xFFC7F977)
private val Ice = Color(0xFFF1F4ED)
private val Muted = Color(0xFFB1B7AF)
private val Lilac = Color(0xFFCEC0FF)
private val palette = darkColorScheme(
    background = Ink, surface = Tile, primary = Lime, onPrimary = Ink,
    onBackground = Ice, onSurface = Ice, onSurfaceVariant = Muted
)

class MainActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(SystemBarStyle.dark(0), SystemBarStyle.dark(0))
        setContent {
            MaterialTheme(colorScheme = palette) {
                Surface(Modifier.fillMaxSize(), color = Ink) { TempoScreen() }
            }
        }
    }
}

@Composable
private fun TempoScreen() {
    val context = LocalContext.current
    val prefs = remember { context.getSharedPreferences("tempo", Context.MODE_PRIVATE) }
    val haptic = LocalHapticFeedback.current
    val clipboard = LocalClipboardManager.current
    var bpm by remember { mutableLongStateOf(prefs.getLong("bpm",120).coerceIn(30,300)) }
    var feel by remember { mutableLongStateOf(prefs.getLong("feel",0).coerceIn(0,2)) }
    var previous by remember { mutableLongStateOf(0) }
    var history by remember { mutableStateOf("") }
    var count by remember { mutableLongStateOf(0) }
    var info by remember { mutableStateOf(false) }
    var copied by remember { mutableIntStateOf(-1) }
    var copyId by remember { mutableIntStateOf(0) }

    // Only recompute these native values when one of their keys changes.
    val times = rememberTempoDelays(bpm, feel)
    fun endTaps() {
        previous = 0
        history = ""
        count = 0
    }
    fun change(amount: Long) {
        bpm = Tempo.adjust(bpm, amount)
        endTaps()
    }
    fun tap() {
        val reading = Tempo.tap(SystemClock.elapsedRealtime(), previous, bpm, history)
        if (reading.accepted) {
            bpm = reading.bpm
            previous = reading.previous
            history = reading.history
            count = reading.count
            haptic.performHapticFeedback(HapticFeedbackType.TextHandleMove)
        }
    }
    LaunchedEffect(bpm, feel) {
        copied = -1
        prefs.edit().putLong("bpm",bpm).putLong("feel",feel).apply()
    }
    LaunchedEffect(previous) {
        if (previous != 0L) {
            delay(2100)
            endTaps()
        }
    }
    LaunchedEffect(copyId) {
        if (copied >= 0) {
            delay(1450)
            copied = -1
        }
    }

    Box(Modifier.fillMaxSize().safeDrawingPadding(), contentAlignment = Alignment.TopCenter) {
        Column(
            Modifier.widthIn(max = 480.dp).fillMaxWidth().fillMaxHeight()
                .verticalScroll(rememberScrollState()).padding(horizontal = 20.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Row(Modifier.fillMaxWidth().height(64.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(painterResource(R.drawable.rooster), null, Modifier.size(32.dp).scale(1.85f), tint = Lime)
                Spacer(Modifier.width(10.dp))
                Text("Cox Tempo", fontSize = 21.sp, fontWeight = FontWeight.Bold, letterSpacing = (-0.65).sp)
                Spacer(Modifier.weight(1f))
                IconButton(onClick = { bpm = 120; feel = 0; copied = -1; endTaps() },
                    modifier = Modifier.semantics { contentDescription = "Reset to 120 BPM and straight notes" }) {
                    Canvas(Modifier.size(22.dp)) {
                        val line = 1.8.dp.toPx()
                        drawArc(Ice, -142f, 285f, false, Offset(size.width*.135f,size.height*.135f),
                            size*.73f, style = Stroke(line, cap = StrokeCap.Round))
                        val a = Offset(size.width*.18f,size.height*.31f)
                        drawLine(Ice,a,a + Offset(0f,-size.height*.24f),line,StrokeCap.Round)
                        drawLine(Ice,a,a + Offset(size.width*.24f,0f),line,StrokeCap.Round)
                    }
                }
                IconButton(onClick = { info = true },
                    modifier = Modifier.semantics { contentDescription = "About Cox Tempo" }) {
                    Canvas(Modifier.size(22.dp)) {
                        drawCircle(Ice, size.width*.42f, style = Stroke(1.8.dp.toPx()))
                        drawCircle(Ice, 1.15.dp.toPx(), Offset(center.x,size.height*.31f))
                        drawLine(Ice,Offset(center.x,size.height*.48f),Offset(center.x,size.height*.69f),
                            2.dp.toPx(), StrokeCap.Round)
                    }
                }
            }
            Spacer(Modifier.height(10.dp))
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween) {
                StepButton(false, bpm > 30) { change(-1) }
                BeatDial(bpm, previous, Modifier.weight(1f), ::tap)
                StepButton(true, bpm < 300) { change(1) }
            }
            Spacer(Modifier.height(14.dp))
            Text(when (count) {
                0L -> "Tap the circle to find the beat"
                1L -> "Tap once more"
                9L -> "Averaging the last 8 beats"
                else -> "$count taps  ·  Keep going"
            }, color = if (count == 0L) Muted else Lime, fontSize = 14.sp)
            Spacer(Modifier.height(26.dp))
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Text("Note lengths", fontSize = 20.sp, fontWeight = FontWeight.Bold, letterSpacing = (-.6).sp)
                Spacer(Modifier.weight(1f))
                Text("Tap to copy", fontSize = 13.sp, color = Muted)
            }
            Spacer(Modifier.height(14.dp))
            Row(Modifier.fillMaxWidth().clip(CircleShape).background(Tile).padding(4.dp).selectableGroup()) {
                listOf("Straight", "Dotted", "Triplet").forEachIndexed { i, title ->
                    val selected = i.toLong() == feel
                    Box(Modifier.weight(1f).clip(CircleShape)
                        .background(if (selected) Lilac else Color.Transparent)
                        .selectable(selected, role = Role.RadioButton, onClick = { feel = i.toLong() })
                        .heightIn(min = 42.dp), contentAlignment = Alignment.Center) {
                        Text(title, fontWeight = FontWeight.SemiBold, fontSize = 14.sp,
                            color = if (selected) Ink else Muted)
                    }
                }
            }
            Spacer(Modifier.height(12.dp))
            val values = listOf(times.quarter,times.eighth,times.sixteenth,times.thirtySecond)
            repeat(2) { row ->
                Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    repeat(2) { col ->
                        val i = row * 2 + col
                        NoteTile(i, values[i], copied == i, Modifier.weight(1f)) {
                            clipboard.setText(AnnotatedString(values[i]))
                            copied = i
                            copyId++
                        }
                    }
                }
                Spacer(Modifier.height(10.dp))
            }
            Spacer(Modifier.height(10.dp))
        }
    }
    if (info) About { info = false }
}

@Composable
private fun BeatDial(bpm: Long, previous: Long, modifier: Modifier, onTap: () -> Unit) {
    val scale = remember { Animatable(1f) }
    LaunchedEffect(previous) {
        if (previous != 0L) {
            scale.snapTo(.945f)
            scale.animateTo(1f, tween(160))
        }
    }
    BoxWithConstraints(modifier.aspectRatio(1f), contentAlignment = Alignment.Center) {
        val sizeDp = maxWidth.value
        Canvas(Modifier.fillMaxSize()) {
            val outer = size.width * .49f
            val active = ((bpm - 30) / 270f * 80f).toInt()
            for (i in 0..80) {
                rotate(-150f + i * 3.75f) {
                    val length = if (i % 5 == 0) .068f else .034f
                    drawLine(if (i <= active) Lime else Color(0xFF4A504B),
                        Offset(center.x,center.y - outer),
                        Offset(center.x,center.y - outer + size.width * length),
                        (if (i == active) 3.3f else 1.6f).dp.toPx(), StrokeCap.Round)
                }
            }
            drawCircle(if (previous == 0L) Muted else Lime, 3.5.dp.toPx(),
                Offset(center.x, size.height*.955f))
        }
        Column(Modifier.fillMaxSize(.80f).scale(scale.value).clip(CircleShape).background(Lime)
            .clickable(role = Role.Button, onClickLabel = "Tap beat", onClick = onTap)
            .semantics { contentDescription = "$bpm beats per minute. Tap along" },
            verticalArrangement = Arrangement.Center, horizontalAlignment = Alignment.CenterHorizontally) {
            Text("BPM", color = Ink, fontSize = (sizeDp*.053f).sp, letterSpacing = 2.sp, fontWeight = FontWeight.Bold)
            Text("$bpm", color = Ink, fontWeight = FontWeight.Black, maxLines = 1,
                fontSize = (sizeDp*.32f).sp, letterSpacing = (-sizeDp*.02f).sp, lineHeight = (sizeDp*.33f).sp)
            Text("TAP", color = Ink, fontSize = (sizeDp*.053f).sp, letterSpacing = 2.sp,
                fontWeight = FontWeight.Bold)
        }
    }
}

@Composable
private fun StepButton(plus: Boolean, enabled: Boolean, action: () -> Unit) {
    Box(Modifier.size(48.dp).clip(CircleShape).background(Control)
        .clickable(enabled = enabled, role = Role.Button, onClick = action)
        .semantics { contentDescription = if (plus) "Increase BPM" else "Decrease BPM" },
        contentAlignment = Alignment.Center) {
        Canvas(Modifier.size(18.dp)) {
            val color = if (enabled) Ice else Muted.copy(alpha = .45f)
            drawLine(color, Offset(0f,center.y),Offset(size.width,center.y),2.dp.toPx(),StrokeCap.Round)
            if (plus) drawLine(color,Offset(center.x,0f),Offset(center.x,size.height),2.dp.toPx(),StrokeCap.Round)
        }
    }
}

@Composable
private fun NoteTile(index: Int, value: String, copied: Boolean, modifier: Modifier, copy: () -> Unit) {
    val title = listOf("Quarter","Eighth","Sixteenth","32nd")[index]
    Column(modifier.clip(RoundedCornerShape(20.dp)).background(if (copied) Color(0xFF303D2C) else Tile)
        .clickable(role = Role.Button, onClickLabel = "Copy $title in milliseconds", onClick = copy)
        .padding(horizontal = 16.dp, vertical = 13.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            // A filled note head, stem and one flag for each subdivision.
            Canvas(Modifier.size(16.dp)) {
                val unit = size.width / 16f
                rotate(-20f, Offset(5*unit,12*unit)) {
                    drawOval(Lilac,Offset(1*unit,9.5f*unit),androidx.compose.ui.geometry.Size(8*unit,5.6f*unit))
                }
                drawLine(Lilac,Offset(8*unit,11*unit),Offset(8*unit,1*unit),1.8f*unit,StrokeCap.Round)
                repeat(index) { n ->
                    drawLine(Lilac,Offset(8*unit,(1+n*3)*unit),Offset(13*unit,(3+n*3)*unit),1.8f*unit,StrokeCap.Round)
                }
            }
            Spacer(Modifier.width(6.dp))
            Text(if (copied) "Copied" else title, color = if (copied) Lime else Muted,
                fontSize = 14.sp, fontWeight = FontWeight.Medium)
        }
        Spacer(Modifier.height(5.dp))
        Row(verticalAlignment = Alignment.Bottom) {
            Text(value, Modifier.alignByBaseline(), fontSize = 26.sp, fontWeight = FontWeight.Bold,
                letterSpacing = (-.9).sp)
            Text(" ms", Modifier.alignByBaseline(), color = Muted, fontSize = 14.sp)
        }
    }
}

@Composable
private fun About(close: () -> Unit) {
    AlertDialog(
        onDismissRequest = close,
        icon = { Icon(painterResource(R.drawable.rooster),null,Modifier.size(42.dp).scale(1.85f),tint = Lime) },
        title = { Text("Cox Tempo", fontWeight = FontWeight.Bold) },
        text = {
            Column(Modifier.verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                Text("Tap along at 30–300 BPM. Cox averages up to eight intervals and trims the extremes after five. Pause for two seconds to start a new count.")
                Text("Select a rhythm and tap a note to copy its duration in milliseconds. Your last tempo and rhythm stay on this device.")
                Text("Cox native  ·  " + Build.SUPPORTED_64_BIT_ABIS.firstOrNull(), color = Lime,
                    fontWeight = FontWeight.Bold)
                Text("Jetpack Compose draws this screen. The tap, adjust and delays functions run as native Cox code through generated Kotlin bindings.")
            }
        },
        confirmButton = { TextButton(onClick = close) { Text("Got it") } },
        containerColor = Tile
    )
}
