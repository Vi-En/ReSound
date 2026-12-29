package com.resound.app

data class DiscoveredHost(
    val name: String,
    val host: String,
    val port: Int,
    val backend: String,
    val fingerprint: String,
)

data class TelemetrySnapshot(
    val running: Boolean = false,
    val connected: Boolean = false,
    val status: String = "Idle",
    val sasCode: String = "—",
    val rttMs: Double = 0.0,
    val jitterMs: Double = 0.0,
    val lossPct: Double = 0.0,
    val rxKbps: Int = 0,
    val txKbps: Int = 0,
    val peakL: Float = 0f,
    val peakR: Float = 0f,
    val peakMic: Float = 0f,
    val blockedNonLan: Long = 0L,
)

object ReSoundNative {
    init {
        System.loadLibrary("resound_android")
    }

    external fun nativeStartClient(
        host: String,
        port: Int,
        useTcp: Boolean,
        psk: String,
        name: String,
        modeIdx: Int,
        codecIdx: Int,
        frameMsX10: Int,
        bitrateKbps: Int,
        latencyIdx: Int,
    ): Boolean

    external fun nativeStop()
    external fun nativeSetVolume(volume: Float)
    external fun nativeSetMuted(muted: Boolean)
    external fun nativeGetStatsLine(): String
    external fun nativeDiscoverServers(timeoutMs: Int): String

    fun getTelemetry(): TelemetrySnapshot {
        val parts = nativeGetStatsLine().split("|")
        if (parts.size < 9) return TelemetrySnapshot()
        return TelemetrySnapshot(
            running = parts[0] == "1",
            connected = parts[1] == "1",
            status = parts[2],
            sasCode = parts[3],
            rttMs = parts[4].toDoubleOrNull() ?: 0.0,
            jitterMs = parts[5].toDoubleOrNull() ?: 0.0,
            lossPct = parts[6].toDoubleOrNull() ?: 0.0,
            rxKbps = parts[7].toIntOrNull() ?: 0,
            txKbps = parts[8].toIntOrNull() ?: 0,
            peakL = parts.getOrNull(9)?.toFloatOrNull() ?: 0f,
            peakR = parts.getOrNull(10)?.toFloatOrNull() ?: 0f,
            peakMic = parts.getOrNull(11)?.toFloatOrNull() ?: 0f,
            blockedNonLan = parts.getOrNull(12)?.toLongOrNull() ?: 0L,
        )
    }

    fun discover(timeoutMs: Int = 700): List<DiscoveredHost> {
        val raw = nativeDiscoverServers(timeoutMs).trim()
        if (raw.isEmpty()) return emptyList()
        return raw.lines().mapNotNull { line ->
            val p = line.split("|")
            if (p.size < 5) null else DiscoveredHost(
                name = p[0],
                host = p[1],
                port = p[2].toIntOrNull() ?: 59100,
                backend = p[3],
                fingerprint = p[4],
            )
        }
    }
}
