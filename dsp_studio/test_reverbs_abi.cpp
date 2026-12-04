#include "dsp_reverbs_studio.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>

namespace {

constexpr float kPi = 3.14159265358979323846f;

float generate_sine_wave(int sample, int total_samples, float frequency, float amplitude) {
    return amplitude * std::sin(2.0f * kPi * frequency * sample / total_samples);
}

float rms(const std::vector<float>& data) {
    float sum = 0.0f;
    for (float v : data) {
        sum += v * v;
    }
    return std::sqrt(sum / data.size());
}

template <typename InstT, typename ParamT>
int test_instance(const char* name, InstT& inst, ParamT params) {
    const double fs = 48000.0;
    const int N = 256;
    const int total_samples = 20 * N;
    const float frequency = 1000.0f; // 1kHz sine wave
    const float amplitude = 1.0f;

    std::vector<float> inL(total_samples, 0.0f);
    std::vector<float> inR(total_samples, 0.0f);
    std::vector<float> outL(total_samples, 0.0f);
    std::vector<float> outR(total_samples, 0.0f);

    // Generate sine wave for input
    for (int i = 0; i < total_samples; ++i) {
        inL[i] = generate_sine_wave(i, total_samples, frequency, amplitude);
        inR[i] = generate_sine_wave(i, total_samples, frequency, amplitude);
    }

    // Bypass passthrough (bypassed=true, trails=false)
    inst.process_block(inL.data(), inR.data(), outL.data(), outR.data(), total_samples, fs, true, params);
    bool bypass_pass = true;
    for (int i = 0; i < total_samples; ++i) {
        if (std::abs(outL[i] - inL[i]) > 1e-6f || std::abs(outR[i] - inR[i]) > 1e-6f) {
            bypass_pass = false;
            break;
        }
    }
    printf("%s: Bypass passthrough %s\n", name, bypass_pass ? "PASS" : "FAIL");

    // Mono-in -> Stereo-out (in_r = nullptr, bypassed=false)
    std::fill(outL.begin(), outL.end(), 0.0f);
    std::fill(outR.begin(), outR.end(), 0.0f);
    params.mix = 0.8f;
    inL[0] = 1.0f;
    inst.process_block(inL.data(), nullptr, outL.data(), outR.data(), total_samples, fs, false, params);
    bool mono_to_stereo_pass = true;
    for (int i = 0; i < total_samples; ++i) {
        if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) {
            mono_to_stereo_pass = false;
            break;
        }
    }
    if (mono_to_stereo_pass) {
        float energy_diff = std::abs(rms(outL) - rms(outR));
        if (energy_diff <= 1e-5) {
            mono_to_stereo_pass = false;
        }
    }
    printf("%s: Mono-in -> Stereo-out %s\n", name, mono_to_stereo_pass ? "PASS" : "FAIL");

    // Trails when bypassed (bypassed=true, trails=true)
    std::fill(outL.begin(), outL.end(), 0.0f);
    std::fill(outR.begin(), outR.end(), 0.0f);
    params.trails = true;
    inst.process_block(inL.data(), nullptr, outL.data(), outR.data(), 4 * N, fs, false, params);
    inst.process_block(nullptr, nullptr, outL.data(), outR.data(), 4 * N, fs, true, params);
    bool trails_pass = true;
    for (int i = 0; i < 4 * N; ++i) {
        if (!std::isfinite(outL[i]) || !std::isfinite(outR[i])) {
            trails_pass = false;
            break;
        }
    }
    if (trails_pass) {
        float energy = rms(outL);
        if (energy <= 1e-6) {
            trails_pass = false;
        }
    }
    printf("%s: Trails when bypassed %s\n", name, trails_pass ? "PASS" : "FAIL");

    // In-place equivalence (out_l == in_l, out_r == in_r)
    std::fill(outL.begin(), outL.end(), 0.0f);
    std::fill(outR.begin(), outR.end(), 0.0f);
    InstT a, b;
    a.prewarm(fs);
    b.prewarm(fs);
    a.process_block(inL.data(), inR.data(), outL.data(), outR.data(), N, fs, false, params);
    b.process_block(inL.data(), inR.data(), inL.data(), inR.data(), N, fs, false, params);
    bool inplace_pass = true;
    for (int i = 0; i < N; ++i) {
        if (std::abs(outL[i] - inL[i]) > 1e-6f || std::abs(outR[i] - inR[i]) > 1e-6f) {
            inplace_pass = false;
            break;
        }
    }
    printf("%s: In-place equivalence %s\n", name, inplace_pass ? "PASS" : "FAIL");

    return !(bypass_pass && mono_to_stereo_pass && trails_pass && inplace_pass);
}

} // namespace

int main() {
    hr_dsp::prewarm_reverb_pools(48000.0);

    hr_dsp::BigSkyMxInstance bigsky_mx;
    hr_dsp::MercuryXInstance mercuryx;
    hr_dsp::GoldenVerbInstance golden_verb;
    hr_dsp::VentrisDualInstance ventris_dual;
    hr_dsp::BlackholeInstance blackhole;

    int total_failures = 0;

    total_failures += test_instance("BigSkyMxInstance", bigsky_mx, hr_dsp::BigSkyMxParams{});
    total_failures += test_instance("MercuryXInstance", mercuryx, hr_dsp::MercuryXParams{});
    total_failures += test_instance("GoldenVerbInstance", golden_verb, hr_dsp::GoldenVerbParams{});
    total_failures += test_instance("VentrisDualInstance", ventris_dual, hr_dsp::VentrisDualParams{});
    total_failures += test_instance("BlackholeInstance", blackhole, hr_dsp::BlackholeParams{});

    printf("TOTAL FAILURES: %d\n", total_failures);

    return total_failures;
}
