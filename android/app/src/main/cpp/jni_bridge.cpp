#include "aaudio_backend.hpp"
#include "resound/engine.hpp"
#include "resound/pairing.hpp"
#include "resound/transport.hpp"

#include <jni.h>

#include <memory>
#include <mutex>
#include <sstream>
#include <string>

namespace {

std::mutex g_mu;
std::shared_ptr<resound::AAudioBackend> g_backend;
std::unique_ptr<resound::ReSoundEngine> g_engine;

std::string jstring_to_std(JNIEnv* env, jstring s) {
    if (!s) return {};
    const char* utf = env->GetStringUTFChars(s, nullptr);
    if (!utf) return {};
    std::string out(utf);
    env->ReleaseStringUTFChars(s, utf);
    return out;
}

} // namespace

extern "C" JNIEXPORT jboolean JNICALL
Java_com_resound_app_ReSoundNative_nativeStartClient(
    JNIEnv* env, jobject,
    jstring jhost, jint port, jboolean useTcp,
    jstring jpsk, jstring jname,
    jint modeIdx, jint codecIdx, jint frameMsX10,
    jint bitrateKbps, jint latencyIdx) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_backend) {
        g_backend = std::make_shared<resound::AAudioBackend>();
    }
    if (!g_engine) {
        g_engine = std::make_unique<resound::ReSoundEngine>(g_backend);
    }

    resound::ClientConfig cfg;
    cfg.host = jstring_to_std(env, jhost);
    cfg.port = static_cast<uint16_t>(port);
    cfg.transport = useTcp ? resound::TransportType::Tcp : resound::TransportType::Udp;
    cfg.pairing_key = resound::PairingKey::from_secret_string(jstring_to_std(env, jpsk));
    cfg.client_name = jstring_to_std(env, jname);

    switch (modeIdx) {
        case 0: cfg.mode = resound::StreamMode::SpeakerOnly; break;
        case 1: cfg.mode = resound::StreamMode::MicOnly; break;
        default: cfg.mode = resound::StreamMode::FullDuplex; break;
    }
    switch (codecIdx) {
        case 1: cfg.audio.codec = resound::CodecType::Pcm16; break;
        case 2: cfg.audio.codec = resound::CodecType::Pcm32F; break;
        default: cfg.audio.codec = resound::CodecType::Opus; break;
    }
    cfg.audio.frame_ms_x10 = static_cast<uint8_t>(frameMsX10);
    cfg.audio.opus_bitrate = static_cast<uint32_t>(bitrateKbps) * 1000u;
    switch (latencyIdx) {
        case 0: cfg.audio.latency = resound::LatencyPreset::UltraLow; break;
        case 2: cfg.audio.latency = resound::LatencyPreset::Balanced; break;
        case 3: cfg.audio.latency = resound::LatencyPreset::Stable; break;
        default: cfg.audio.latency = resound::LatencyPreset::Low; break;
    }

    return g_engine->start_client(cfg) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_com_resound_app_ReSoundNative_nativeStop(JNIEnv*, jobject) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_engine) {
        g_engine->stop();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_com_resound_app_ReSoundNative_nativeSetVolume(JNIEnv*, jobject, jfloat vol) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_engine) g_engine->set_master_volume(vol);
}

extern "C" JNIEXPORT void JNICALL
Java_com_resound_app_ReSoundNative_nativeSetMuted(JNIEnv*, jobject, jboolean muted) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (g_engine) g_engine->set_muted(muted == JNI_TRUE);
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_resound_app_ReSoundNative_nativeGetStatsLine(JNIEnv* env, jobject) {
    std::lock_guard<std::mutex> lock(g_mu);
    if (!g_engine) {
        return env->NewStringUTF("0|0|Idle|—|0.0|0.0|0.0|0|0|0.0|0.0|0.0|0");
    }
    const auto st = g_engine->stats();
    std::ostringstream oss;
    oss << (st.running ? 1 : 0) << "|"
        << (st.connected ? 1 : 0) << "|"
        << st.status_message << "|";
    if (!st.peers.empty()) {
        const auto& p = st.peers.front();
        oss << p.sas_code << "|"
            << p.rtt_ms << "|"
            << p.jitter_ms << "|"
            << p.loss_percent << "|"
            << static_cast<int>(p.rx_kbps) << "|"
            << static_cast<int>(p.tx_kbps);
    } else {
        oss << "—|0.0|0.0|0.0|0|0";
    }
    oss << "|" << st.downlink_peak_l
        << "|" << st.downlink_peak_r
        << "|" << st.uplink_peak
        << "|" << st.blocked_non_lan_packets;
    return env->NewStringUTF(oss.str().c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_resound_app_ReSoundNative_nativeDiscoverServers(JNIEnv* env, jobject, jint timeoutMs) {
    const auto list = resound::DiscoveryClient::scan(resound::DISCOVERY_PORT, timeoutMs, false);
    std::ostringstream oss;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) oss << "\n";
        oss << list[i].name << "|" << list[i].host << "|" << list[i].port << "|"
            << list[i].backend << "|" << list[i].key_fingerprint;
    }
    return env->NewStringUTF(oss.str().c_str());
}
