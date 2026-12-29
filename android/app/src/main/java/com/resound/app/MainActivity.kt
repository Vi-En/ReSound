package com.resound.app

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.ContextCompat
import com.resound.app.theme.ReSoundColors
import com.resound.app.theme.ReSoundTheme
import com.resound.app.ui.*
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlin.math.max

class MainActivity : ComponentActivity() {
    private val permLauncher = registerForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) {}

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        requestAudioPermissions()
        val initialUri = intent?.data?.toString().orEmpty()

        setContent {
            ReSoundTheme {
                Surface(
                    modifier = Modifier.fillMaxSize(),
                    color = ReSoundColors.Canvas
                ) {
                    ReSoundScreen(
                        initialUri = initialUri,
                        onStartService = {
                            val svc = Intent(this, AudioStreamService::class.java).apply {
                                action = AudioStreamService.ACTION_START
                            }
                            ContextCompat.startForegroundService(this, svc)
                        },
                        onStopService = {
                            val svc = Intent(this, AudioStreamService::class.java).apply {
                                action = AudioStreamService.ACTION_STOP
                            }
                            startService(svc)
                        }
                    )
                }
            }
        }
    }

    private fun requestAudioPermissions() {
        val perms = mutableListOf(Manifest.permission.RECORD_AUDIO)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            perms.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        val missing = perms.filter {
            ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED
        }
        if (missing.isNotEmpty()) {
            permLauncher.launch(missing.toTypedArray())
        }
    }
}

@Composable
fun ReSoundScreen(
    initialUri: String,
    onStartService: () -> Unit,
    onStopService: () -> Unit,
) {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()

    var activeTab by remember { mutableIntStateOf(0) } // 0=Stream, 1=Connect, 2=Audio
    var uriText by remember { mutableStateOf(initialUri) }
    var host by remember { mutableStateOf("192.168.1.100") }
    var port by remember { mutableStateOf("59100") }
    var psk by remember { mutableStateOf("") }
    var useTcp by remember { mutableStateOf(false) }
    var errorMessage by remember { mutableStateOf<String?>(null) }

    var modeIdx by remember { mutableIntStateOf(2) }
    var codecIdx by remember { mutableIntStateOf(0) }
    var bitrateKbps by remember { mutableFloatStateOf(192f) }
    var latencyIdx by remember { mutableIntStateOf(1) }
    var volume by remember { mutableFloatStateOf(1.0f) }
    var muted by remember { mutableStateOf(false) }

    var hosts by remember { mutableStateOf<List<DiscoveredHost>>(emptyList()) }
    var stats by remember { mutableStateOf(TelemetrySnapshot()) }
    val rttHistory = remember { mutableStateListOf<Double>() }
    val jitterHistory = remember { mutableStateListOf<Double>() }

    fun applyPairingUri(raw: String) {
        val parsed = Uri.parse(raw.trim())
        if (parsed.scheme == "resound" && parsed.host == "pair") {
            val h = parsed.getQueryParameter("host").orEmpty()
            if (!LanNetworkGuard.isStrictlyLanIpv4(h)) {
                errorMessage = "Blocked non-LAN pairing address."
                return
            }
            errorMessage = null
            host = h
            parsed.getQueryParameter("port")?.let { port = it }
            parsed.getQueryParameter("psk")?.let { psk = it }
            parsed.getQueryParameter("transport")?.let { useTcp = (it == "tcp") }
            parsed.getQueryParameter("mode")?.let {
                modeIdx = when (it) {
                    "speaker" -> 0
                    "mic" -> 1
                    else -> 2
                }
            }
        }
    }

    LaunchedEffect(initialUri) {
        if (initialUri.isNotEmpty()) applyPairingUri(initialUri)
    }

    LaunchedEffect(Unit) {
        while (true) {
            val snap = ReSoundNative.getTelemetry()
            stats = snap
            if (snap.connected) {
                rttHistory.add(snap.rttMs)
                jitterHistory.add(snap.jitterMs)
                if (rttHistory.size > 60) rttHistory.removeAt(0)
                if (jitterHistory.size > 60) jitterHistory.removeAt(0)
            }
            delay(100)
        }
    }

    Scaffold(
        containerColor = ReSoundColors.Canvas,
        bottomBar = {
            NavigationBar(
                containerColor = ReSoundColors.Sidebar,
                tonalElevation = 0.dp
            ) {
                listOf("Stream", "Connect", "Audio").forEachIndexed { idx, label ->
                    NavigationBarItem(
                        selected = activeTab == idx,
                        onClick = { activeTab = idx },
                        icon = {
                            Box(
                                modifier = Modifier
                                    .size(6.dp)
                                    .clip(RoundedCornerShape(3.dp))
                                    .background(if (activeTab == idx) ReSoundColors.Blue else ReSoundColors.TextTertiary)
                            )
                        },
                        label = {
                            Text(
                                label,
                                fontSize = 11.sp,
                                fontWeight = if (activeTab == idx) FontWeight.SemiBold else FontWeight.Normal
                            )
                        },
                        colors = NavigationBarItemDefaults.colors(
                            selectedTextColor = ReSoundColors.TextPrimary,
                            unselectedTextColor = ReSoundColors.TextSecondary,
                            indicatorColor = ReSoundColors.Control
                        )
                    )
                }
            }
        }
    ) { innerPadding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(innerPadding)
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 14.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp)
        ) {
            // Minimal header
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    "ReSound",
                    fontSize = 22.sp,
                    fontWeight = FontWeight.SemiBold,
                    color = ReSoundColors.TextPrimary
                )
                Box(
                    modifier = Modifier
                        .clip(RoundedCornerShape(6.dp))
                        .background(ReSoundColors.Green.copy(alpha = 0.14f))
                        .border(0.75.dp, ReSoundColors.Green.copy(alpha = 0.35f), RoundedCornerShape(6.dp))
                        .padding(horizontal = 8.dp, vertical = 3.dp)
                ) {
                    Text("LAN Only", fontSize = 11.sp, fontWeight = FontWeight.SemiBold, color = ReSoundColors.Green)
                }
            }

            errorMessage?.let { msg ->
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .clip(RoundedCornerShape(10.dp))
                        .background(ReSoundColors.Red.copy(alpha = 0.14f))
                        .border(0.75.dp, ReSoundColors.Red.copy(alpha = 0.4f), RoundedCornerShape(10.dp))
                        .padding(horizontal = 12.dp, vertical = 9.dp)
                ) {
                    Text(msg, fontSize = 12.sp, color = ReSoundColors.Red)
                }
            }

            AnimatedContent(
                targetState = activeTab,
                transitionSpec = { fadeIn(tween(180)) togetherWith fadeOut(tween(140)) },
                label = "tabTransition"
            ) { tab ->
                Column(verticalArrangement = Arrangement.spacedBy(14.dp)) {
                    when (tab) {
                        0 -> {
                            HigGroupedCard {
                                Row(
                                    verticalAlignment = Alignment.CenterVertically,
                                    horizontalArrangement = Arrangement.spacedBy(12.dp)
                                ) {
                                    AcousticStatusOrb(
                                        running = stats.running,
                                        connected = stats.connected,
                                        energy = max(max(stats.peakL, stats.peakR), stats.peakMic)
                                    )
                                    Column(modifier = Modifier.weight(1f)) {
                                        Text(
                                            when {
                                                stats.connected -> "Streaming"
                                                stats.running -> "Connecting"
                                                else -> "Ready"
                                            },
                                            fontSize = 16.sp,
                                            fontWeight = FontWeight.SemiBold,
                                            color = ReSoundColors.TextPrimary
                                        )
                                        Text(stats.status, fontSize = 12.sp, color = ReSoundColors.TextSecondary)
                                    }
                                    Box(
                                        modifier = Modifier
                                            .clip(RoundedCornerShape(8.dp))
                                            .background(ReSoundColors.Control)
                                            .padding(horizontal = 10.dp, vertical = 5.dp)
                                    ) {
                                        Text(
                                            "SAS ${stats.sasCode}",
                                            fontSize = 12.sp,
                                            fontFamily = FontFamily.Monospace,
                                            color = ReSoundColors.TextPrimary
                                        )
                                    }
                                }
                            }

                            HigGroupedCard(title = "Levels") {
                                AudioLevelMeters(stats.peakL, stats.peakR, stats.peakMic)
                                HigSettingRow(label = "Volume ${(volume * 100).toInt()}%") {
                                    TextButton(onClick = {
                                        muted = !muted
                                        ReSoundNative.nativeSetMuted(muted)
                                    }) {
                                        Text(
                                            if (muted) "Muted" else "Mute",
                                            color = if (muted) ReSoundColors.Red else ReSoundColors.Blue
                                        )
                                    }
                                }
                                Slider(
                                    value = volume,
                                    onValueChange = {
                                        volume = it
                                        ReSoundNative.nativeSetVolume(it)
                                    },
                                    valueRange = 0f..1.5f
                                )
                            }

                            HigGroupedCard(title = "Latency") {
                                Row(
                                    modifier = Modifier.fillMaxWidth(),
                                    horizontalArrangement = Arrangement.spacedBy(8.dp)
                                ) {
                                    MetricTile("RTT", "%.1f ms".format(stats.rttMs), ReSoundColors.Blue, Modifier.weight(1f))
                                    MetricTile("JITTER", "%.1f ms".format(stats.jitterMs), ReSoundColors.Green, Modifier.weight(1f))
                                    MetricTile("LOSS", "%.1f%%".format(stats.lossPct), ReSoundColors.TextPrimary, Modifier.weight(1f))
                                }
                                LatencySplineChart(rttHistory, jitterHistory)
                                Text(
                                    "RX ${stats.rxKbps} / TX ${stats.txKbps} kbps  •  Blocked non-LAN: ${stats.blockedNonLan}",
                                    fontSize = 11.sp,
                                    fontFamily = FontFamily.Monospace,
                                    color = ReSoundColors.TextTertiary
                                )
                            }

                            Button(
                                onClick = {
                                    if (stats.running) {
                                        onStopService()
                                        rttHistory.clear()
                                        jitterHistory.clear()
                                    } else {
                                        val targetHost = host.trim()
                                        if (!LanNetworkGuard.isStrictlyLanIpv4(targetHost)) {
                                            errorMessage = "Only LAN IPv4 addresses (10.x, 172.16-31.x, 192.168.x, 169.254.x, 127.0.0.1) are allowed."
                                            return@Button
                                        }
                                        if (targetHost != "127.0.0.1" && LanNetworkGuard.isCellularOnly(context)) {
                                            errorMessage = "Connect to Wi-Fi or use USB Cable (ADB). Mobile data is blocked."
                                            return@Button
                                        }
                                        errorMessage = null
                                        val ok = ReSoundNative.nativeStartClient(
                                            host = targetHost,
                                            port = port.toIntOrNull() ?: 59100,
                                            useTcp = useTcp,
                                            psk = psk.trim(),
                                            name = Build.MODEL ?: "Android",
                                            modeIdx = modeIdx,
                                            codecIdx = codecIdx,
                                            frameMsX10 = 50,
                                            bitrateKbps = bitrateKbps.toInt(),
                                            latencyIdx = latencyIdx,
                                        )
                                        if (ok) onStartService()
                                    }
                                },
                                shape = RoundedCornerShape(10.dp),
                                colors = ButtonDefaults.buttonColors(
                                    containerColor = if (stats.running) ReSoundColors.Red else ReSoundColors.Blue
                                ),
                                modifier = Modifier.fillMaxWidth().height(46.dp)
                            ) {
                                Text(
                                    if (stats.running) "Stop Streaming" else "Start Streaming",
                                    fontWeight = FontWeight.SemiBold,
                                    color = Color.White
                                )
                            }
                        }

                        1 -> {
                            HigGroupedCard(title = "Discovered on LAN") {
                                Button(
                                    onClick = {
                                        scope.launch {
                                            hosts = withContext(Dispatchers.IO) { ReSoundNative.discover(800) }
                                        }
                                    },
                                    colors = ButtonDefaults.buttonColors(containerColor = ReSoundColors.Control),
                                    shape = RoundedCornerShape(8.dp)
                                ) {
                                    Text("Scan LAN", color = ReSoundColors.TextPrimary)
                                }
                                if (hosts.isEmpty()) {
                                    Text("No hosts found yet.", fontSize = 12.sp, color = ReSoundColors.TextTertiary)
                                }
                                hosts.forEach { h ->
                                    Row(
                                        modifier = Modifier
                                            .fillMaxWidth()
                                            .clip(RoundedCornerShape(8.dp))
                                            .background(ReSoundColors.Control)
                                            .clickable {
                                                host = h.host
                                                port = h.port.toString()
                                                useTcp = false
                                                errorMessage = null
                                            }
                                            .padding(10.dp),
                                        horizontalArrangement = Arrangement.SpaceBetween
                                    ) {
                                        Text(h.name, fontWeight = FontWeight.Medium, color = ReSoundColors.TextPrimary)
                                        Text(
                                            "${h.host}:${h.port}",
                                            fontFamily = FontFamily.Monospace,
                                            fontSize = 12.sp,
                                            color = ReSoundColors.TextSecondary
                                        )
                                    }
                                }
                            }

                            HigGroupedCard(title = "Host & Key") {
                                HigSegmentedControl(
                                    items = listOf("Wi-Fi UDP", "USB ADB"),
                                    selectedIndex = if (useTcp) 1 else 0,
                                    onSelected = { idx ->
                                        useTcp = (idx == 1)
                                        if (useTcp) {
                                            host = "127.0.0.1"
                                            port = "59100"
                                            errorMessage = null
                                        }
                                    }
                                )
                                OutlinedTextField(
                                    value = uriText,
                                    onValueChange = {
                                        uriText = it
                                        applyPairingUri(it)
                                    },
                                    label = { Text("Pairing URI (resound://pair?...)") },
                                    modifier = Modifier.fillMaxWidth(),
                                    singleLine = true
                                )
                                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                                    OutlinedTextField(
                                        value = host,
                                        onValueChange = {
                                            host = it
                                            errorMessage = null
                                        },
                                        label = { Text("LAN Host IP") },
                                        modifier = Modifier.weight(2f),
                                        singleLine = true
                                    )
                                    OutlinedTextField(
                                        value = port,
                                        onValueChange = { port = it },
                                        label = { Text("Port") },
                                        modifier = Modifier.weight(1f),
                                        singleLine = true
                                    )
                                }
                                OutlinedTextField(
                                    value = psk,
                                    onValueChange = { psk = it },
                                    label = { Text("Pairing Key or PIN") },
                                    modifier = Modifier.fillMaxWidth(),
                                    singleLine = true
                                )
                            }
                        }

                        2 -> {
                            HigGroupedCard(title = "Routing") {
                                HigSettingRow(label = "Mode", showDivider = false) {}
                                HigSegmentedControl(
                                    items = listOf("Speaker", "Mic", "Duplex"),
                                    selectedIndex = modeIdx,
                                    onSelected = { modeIdx = it }
                                )
                            }

                            HigGroupedCard(title = "Encoding & Buffer") {
                                HigSettingRow(label = "Codec") {}
                                HigSegmentedControl(
                                    items = listOf("Opus", "PCM16", "Float32"),
                                    selectedIndex = codecIdx,
                                    onSelected = { codecIdx = it }
                                )
                                HigSettingRow(label = "Jitter Buffer") {}
                                HigSegmentedControl(
                                    items = listOf("Ultra", "Low", "Balanced", "Stable"),
                                    selectedIndex = latencyIdx,
                                    onSelected = { latencyIdx = it }
                                )
                                HigSettingRow(
                                    label = "Opus Bitrate",
                                    trailing = {
                                        Text(
                                            "${bitrateKbps.toInt()} kbps",
                                            fontFamily = FontFamily.Monospace,
                                            fontSize = 12.sp,
                                            color = ReSoundColors.TextSecondary
                                        )
                                    }
                                )
                                Slider(
                                    value = bitrateKbps,
                                    onValueChange = { bitrateKbps = it },
                                    valueRange = 32f..510f
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}
