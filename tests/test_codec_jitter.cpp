#include "resound/codec.hpp"
#include "resound/denoiser.hpp"
#include "resound/jitter_buffer.hpp"

#include <cmath>
#include <iostream>
#include <vector>

using namespace resound;

#define CHECK(cond, msg)                                                                           \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";        \
            return 1;                                                                              \
        }                                                                                          \
    } while (0)

namespace {

double compute_snr_db(const std::vector<float>& ref, const std::vector<float>& dec) {
    // Allow small constant codec delay by finding best lag in [0, 384] frames
    const size_t n = std::min(ref.size(), dec.size());
    double best_snr = -100.0;
    for (size_t lag = 0; lag <= std::min<size_t>(768, n / 2); lag += 2) {
        double sig = 0.0, err = 0.0;
        const size_t count = n - lag;
        for (size_t i = 0; i < count; ++i) {
            const double r = ref[i];
            const double d = dec[i + lag];
            sig += r * r;
            const double e = r - d;
            err += e * e;
        }
        if (sig > 1e-9) {
            const double snr = 10.0 * std::log10(sig / std::max(err, 1e-12));
            if (snr > best_snr) best_snr = snr;
        }
    }
    return best_snr;
}

std::vector<float> make_sine(size_t frames, uint8_t ch, double freq_hz = 440.0) {
    std::vector<float> out(frames * ch);
    constexpr double kTwoPi = 6.28318530717958647692;
    for (size_t i = 0; i < frames; ++i) {
        const float s = 0.5f * static_cast<float>(std::sin(kTwoPi * freq_hz * i / SAMPLE_RATE));
        for (uint8_t c = 0; c < ch; ++c) {
            out[i * ch + c] = s;
        }
    }
    return out;
}

} // namespace

int main() {
    // 1. Opus round-trip at all frame sizes (2.5, 5, 10, 20 ms)
    for (uint8_t fm : {uint8_t(25), uint8_t(50), uint8_t(100), uint8_t(200)}) {
        AudioEncoder enc;
        AudioDecoder dec;
        CHECK(enc.init(CodecType::Opus, SAMPLE_RATE, 2, fm, 192000, true), "Opus enc init");
        CHECK(dec.init(CodecType::Opus, SAMPLE_RATE, 2, fm), "Opus dec init");
        const size_t fs = enc.frame_samples_count();
        const size_t total_frames = fs * 30;
        const auto input = make_sine(total_frames, 2, 440.0);
        std::vector<float> output;
        std::vector<uint8_t> pkt;
        std::vector<float> frame_out;
        for (size_t f = 0; f < total_frames; f += fs) {
            CHECK(enc.encode(input.data() + f * 2, fs, pkt), "Opus encode");
            CHECK(pkt.size() <= MAX_UDP_PAYLOAD, "Opus packet within MTU");
            CHECK(dec.decode(pkt.data(), pkt.size(), frame_out), "Opus decode");
            output.insert(output.end(), frame_out.begin(), frame_out.end());
        }
        // Skip first 5 frames warm-up
        const size_t skip = fs * 5 * 2;
        std::vector<float> ref_tail(input.begin() + static_cast<ptrdiff_t>(skip), input.end());
        std::vector<float> out_tail(output.begin() + static_cast<ptrdiff_t>(skip), output.end());
        const double snr = compute_snr_db(ref_tail, out_tail);
        CHECK(snr > 20.0, "Opus SNR > 20 dB");

        // Opus PLC check
        CHECK(dec.decode(nullptr, 0, frame_out), "Opus PLC succeeds");
        for (float v : frame_out) CHECK(std::isfinite(v), "Opus PLC finite");
    }

    // 2. PCM16 lossless check (>75 dB SNR) & MTU clamping
    {
        CHECK(effective_frame_ms_x10(CodecType::Pcm16, 200, 2) == 50, "PCM16 stereo clamped to 5ms for MTU");
        CHECK(effective_frame_ms_x10(CodecType::Pcm32F, 100, 2) == 25, "PCM32F stereo clamped to 2.5ms for MTU");

        AudioEncoder enc;
        AudioDecoder dec;
        CHECK(enc.init(CodecType::Pcm16, SAMPLE_RATE, 2, 50, 0, false), "PCM16 enc init");
        CHECK(dec.init(CodecType::Pcm16, SAMPLE_RATE, 2, 50), "PCM16 dec init");
        const size_t fs = enc.frame_samples_count();
        const auto input = make_sine(fs * 4, 2, 440.0);
        std::vector<float> output, frame_out;
        std::vector<uint8_t> pkt;
        for (size_t f = 0; f < fs * 4; f += fs) {
            CHECK(enc.encode(input.data() + f * 2, fs, pkt), "PCM16 encode");
            CHECK(pkt.size() <= MAX_UDP_PAYLOAD, "PCM16 within MTU");
            CHECK(dec.decode(pkt.data(), pkt.size(), frame_out), "PCM16 decode");
            output.insert(output.end(), frame_out.begin(), frame_out.end());
        }
        CHECK(compute_snr_db(input, output) > 75.0, "PCM16 SNR > 75 dB");
    }

    // 3. PCM32F lossless check (>110 dB SNR)
    {
        AudioEncoder enc;
        AudioDecoder dec;
        CHECK(enc.init(CodecType::Pcm32F, SAMPLE_RATE, 2, 25, 0, false), "PCM32F enc init");
        CHECK(dec.init(CodecType::Pcm32F, SAMPLE_RATE, 2, 25), "PCM32F dec init");
        const size_t fs = enc.frame_samples_count();
        const auto input = make_sine(fs * 4, 2, 440.0);
        std::vector<float> output, frame_out;
        std::vector<uint8_t> pkt;
        for (size_t f = 0; f < fs * 4; f += fs) {
            CHECK(enc.encode(input.data() + f * 2, fs, pkt), "PCM32F encode");
            CHECK(pkt.size() <= MAX_UDP_PAYLOAD, "PCM32F within MTU");
            CHECK(dec.decode(pkt.data(), pkt.size(), frame_out), "PCM32F decode");
            output.insert(output.end(), frame_out.begin(), frame_out.end());
        }
        CHECK(compute_snr_db(input, output) > 110.0, "PCM32F SNR > 110 dB");
    }

    // 4. AdaptiveJitterBuffer reordering & late drop
    {
        AdaptiveJitterBuffer jb;
        jb.configure(LatencyPreset::UltraLow, 50, SAMPLE_RATE); // 5ms min = 1 frame
        jb.push(1, 0, {1});
        jb.push(3, 10000, {3});
        jb.push(2, 12000, {2});
        jb.push(5, 20000, {5});
        jb.push(4, 22000, {4});

        std::vector<uint8_t> p;
        bool is_plc = false;
        for (uint8_t expect = 1; expect <= 5; ++expect) {
            CHECK(jb.pop_next(p, is_plc), "JB pop returns frame");
            CHECK(!is_plc && p.size() == 1 && p[0] == expect, "JB reorders out-of-order packets");
        }
        // Late packet seq 1 dropped
        jb.push(1, 25000, {99});
        CHECK(jb.packets_dropped_late() == 1, "Late packet dropped");
    }

    // 5. DriftResampler continuity check
    {
        DriftResampler dr;
        dr.configure(2);
        dr.update_ratio(50.0, 20.0);
        const auto in = make_sine(240, 2, 440.0);
        std::vector<float> out;
        dr.process(in.data(), 240, out);
        CHECK(!out.empty(), "DriftResampler produced samples");
        for (float v : out) CHECK(std::isfinite(v), "DriftResampler finite");
    }

    // 6. RNNoise denoiser check (arbitrary frame sizes: 240 & 480)
    {
        RnnoiseDenoiser dn;
        dn.set_enabled(true);
        auto m240 = make_sine(240, 1, 300.0);
        dn.process_mono(m240.data(), m240.size());
        for (float v : m240) CHECK(std::isfinite(v), "RNNoise 240-sample output finite");
        auto m480 = make_sine(480, 1, 300.0);
        dn.process_mono(m480.data(), m480.size());
        for (float v : m480) CHECK(std::isfinite(v), "RNNoise 480-sample output finite");
    }

    std::cout << "[PASS] test_codec_jitter (Opus 2.5-20ms + PLC, PCM16/PCM32F MTU+SNR, JB, Drift, RNNoise="
              << (RnnoiseDenoiser::is_supported() ? "on" : "stub") << ")\n";
    return 0;
}
