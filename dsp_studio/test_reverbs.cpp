// Stability / tail / click / spillover / RTF test-suite for the 5 reverb blocks.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <random>
#include <string>
#include <vector>

#include "blackhole_reverb.hpp"
#include "dual_hybrid_reverb.hpp"
#include "dual_spillover_reverb.hpp"
#include "mercury_dynamic_reverb.hpp"
#include "vintage_triple_reverb.hpp"

using namespace sgdsp;
static constexpr double FS = 48000.0;
static constexpr int BS = 128;
static int g_fail = 0;

struct Stats {
    double peak = 0, maxStep = 0;
    bool finite = true;
    std::vector<double> rmsPerSec;  // RMS per 0.25 s window
    double rmsAt(double t0, double t1) const {
        double s = 0; int n = 0;
        for (int w = int(t0 * 4); w < int(t1 * 4) && w < (int)rmsPerSec.size(); ++w) { s += rmsPerSec[w] * rmsPerSec[w]; ++n; }
        return n ? std::sqrt(s / n) : 0.0;
    }
};

// in(k) -> input sample; ctl(k) called at block start (for param changes / swaps)
static Stats run(IDspEffect& fx, double seconds, const std::function<float(long)>& in,
                 const std::function<void(long)>& ctl = nullptr, double* secsOut = nullptr) {
    std::vector<float> iL(BS), iR(BS), oL(BS), oR(BS);
    const long total = long(seconds * FS), win = long(FS / 4);
    Stats st; double acc = 0; long accN = 0; double prevL = 0;
    auto t0 = std::chrono::steady_clock::now();
    double procSecs = 0;
    for (long k = 0; k < total; k += BS) {
        if (ctl) ctl(k);
        for (int i = 0; i < BS; ++i) { iL[i] = iR[i] = in(k + i); }
        auto a = std::chrono::steady_clock::now();
        fx.process(iL.data(), iR.data(), oL.data(), oR.data(), BS);
        procSecs += std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
        for (int i = 0; i < BS; ++i) {
            const double l = oL[i], r = oR[i];
            if (!std::isfinite(l) || !std::isfinite(r)) st.finite = false;
            st.peak = std::max({st.peak, std::abs(l), std::abs(r)});
            st.maxStep = std::max(st.maxStep, std::abs(l - prevL)); prevL = l;
            acc += 0.5 * (l * l + r * r);
            if (++accN == win) { st.rmsPerSec.push_back(std::sqrt(acc / accN)); acc = 0; accN = 0; }
        }
    }
    (void)t0;
    if (secsOut) *secsOut = procSecs;
    return st;
}

static void report(const std::string& name, bool ok, const Stats& s, const char* extra = "") {
    std::printf("%-28s %s peak=%.3f first=%.2e last=%.2e %s\n", name.c_str(), ok ? "PASS" : "FAIL",
                s.peak, s.rmsAt(0, 1), s.rmsPerSec.empty() ? 0.0 : s.rmsPerSec.back(), extra);
    if (!ok) ++g_fail;
}

static float impulse(long k) { return k == 0 ? 1.0f : 0.0f; }

struct Case { std::string name; std::function<IDspEffect*()> make; };

int main() {
    std::mt19937 rng(1);
    std::uniform_real_distribution<float> u(-1.f, 1.f);

    // Each factory: prepare -> setParameters (smoothing converges within ~0.1 s).
    auto mk = [](auto* fx, auto setter) -> IDspEffect* { fx->prepare(FS, BS); setter(*fx); return fx; };
    std::vector<Case> decayCases = {
        {"DualHybrid/parallel", [&] { return mk(new DualHybridReverbEffect, [](auto& f) { f.setParameters(20, 3, 3, 6000, 9000, 0.5f, 0.5f, 1, 0); }); }},
        {"DualHybrid/series", [&] { return mk(new DualHybridReverbEffect, [](auto& f) { f.setParameters(20, 3, 3, 6000, 9000, 0.5f, 0.5f, 1, 1); }); }},
        {"Mercury/pitch+12", [&] { return mk(new MercuryDynamicReverbEffect, [](auto& f) { f.setParameters(3, 0.7f, 0.5f, 0.5f, 12, 7000, 0, 1); }); }},
        {"Mercury/pitch-12", [&] { return mk(new MercuryDynamicReverbEffect, [](auto& f) { f.setParameters(3, 0.7f, 0.5f, 0.5f, -12, 7000, 0, 1); }); }},
        {"Mercury/duck", [&] { return mk(new MercuryDynamicReverbEffect, [](auto& f) { f.setParameters(3, 0.5f, 0.4f, 0, 12, 7000, -1, 1); }); }},
        {"Mercury/swell", [&] { return mk(new MercuryDynamicReverbEffect, [](auto& f) { f.setParameters(3, 0.5f, 0.4f, 0, 12, 7000, 1, 1); }); }},
        {"Vintage/Spring65", [&] { return mk(new VintageTripleReverbEffect, [](auto& f) { f.setParameters(0, 10, 3, 7000, 0.3f, 1); }); }},
        {"Vintage/Plate140", [&] { return mk(new VintageTripleReverbEffect, [](auto& f) { f.setParameters(1, 10, 3, 7000, 0.3f, 1); }); }},
        {"Vintage/Hall224", [&] { return mk(new VintageTripleReverbEffect, [](auto& f) { f.setParameters(2, 10, 3, 7000, 0.3f, 1); }); }},
        {"Spillover", [&] { return mk(new DualSpilloverReverbEffect, [](auto& f) { f.setParameters(15, 0.5f, 3, 6500, 0.4f, 1.0f, 1); }); }},
        {"Blackhole/g+0.3", [&] { return mk(new BlackholeReverbEffect, [](auto& f) { f.setParameters(0, 0.3f, 0.7f, 0.3f, 0.4f, 0, -2, 1); }); }},
        {"Blackhole/g-1(reverse)", [&] { return mk(new BlackholeReverbEffect, [](auto& f) { f.setParameters(0, -1.0f, 0.7f, 0.3f, 0.4f, 0, -2, 1); }); }},
        {"Blackhole/eq+12", [&] { return mk(new BlackholeReverbEffect, [](auto& f) { f.setParameters(0, 0.3f, 1.0f, 0.3f, 0.4f, 12, 12, 1); }); }},
    };
    std::puts("== 1. Impulse tail: finite, bounded, >=60 dB decay after 20 s ==");
    for (auto& c : decayCases) {
        IDspEffect* fx = c.make();
        Stats s = run(*fx, 20.0, impulse);
        const bool ok = s.finite && s.peak < 2.0 && s.rmsAt(0, 1) > 1e-5 && s.rmsPerSec.back() < s.rmsAt(0, 1) * 1e-3;
        report(c.name, ok, s);
        delete fx;
    }

    std::puts("== 2. Stress: +12 dBFS noise, max decay, 10 s ==");
    std::vector<Case> stress = {
        {"DualHybrid/max", [&] { return mk(new DualHybridReverbEffect, [](auto& f) { f.setParameters(0, 20, 30, 16000, 18000, 1, 0.5f, 1, 1); }); }},
        {"Mercury/max+pitch", [&] { return mk(new MercuryDynamicReverbEffect, [](auto& f) { f.setParameters(30, 1, 1, 1, 12, 18000, 0, 1); }); }},
        {"Vintage/Spring/max", [&] { return mk(new VintageTripleReverbEffect, [](auto& f) { f.setParameters(0, 0, 12, 16000, 1, 1); }); }},
        {"Vintage/Plate/max", [&] { return mk(new VintageTripleReverbEffect, [](auto& f) { f.setParameters(1, 0, 12, 16000, 1, 1); }); }},
        {"Vintage/Hall/max", [&] { return mk(new VintageTripleReverbEffect, [](auto& f) { f.setParameters(2, 0, 12, 16000, 1, 1); }); }},
        {"Spillover/max", [&] { return mk(new DualSpilloverReverbEffect, [](auto& f) { f.setParameters(0, 1, 30, 16000, 1, 1.5f, 1); }); }},
        {"Blackhole/freeze+eq", [&] { return mk(new BlackholeReverbEffect, [](auto& f) { f.setParameters(0, 1, 1, 1, 5, 12, 12, 1); }); }},
    };
    for (auto& c : stress) {
        IDspEffect* fx = c.make();
        Stats s = run(*fx, 10.0, [&](long) { return 4.0f * u(rng); });
        report(c.name, s.finite && s.peak < 8.0, s);
        delete fx;
    }

    std::puts("== 3. Blackhole freeze holds the cloud ==");
    {
        BlackholeReverbEffect fx; fx.prepare(FS, BS); fx.setParameters(0, 1.0f, 0.8f, 0.3f, 0.4f, 0, 0, 1);
        Stats s = run(fx, 21.0, [&](long k) { return k < long(FS) ? 0.5f * u(rng) : 0.0f; });
        const double held = s.rmsPerSec.back() / std::max(1e-12, s.rmsAt(2, 3));
        char b[64]; std::snprintf(b, sizeof b, "hold(20s/2s)=%.3f", held);
        report("Blackhole/freeze", s.finite && s.peak < 2.0 && held > 0.5, s, b);
    }

    std::puts("== 4. Vintage mode switching: no clicks ==");
    {
        VintageTripleReverbEffect fx; fx.prepare(FS, BS); fx.setParameters(0, 10, 3, 7000, 0.3f, 1);
        int mode = 0;
        Stats s = run(fx, 10.0, [&](long k) { return float(0.3 * std::sin(2 * 3.14159265 * 220 * k / FS)); },
                      [&](long k) { if (k % long(FS / 4) < BS && k > 0) { mode = (mode + 1) % 3; fx.setParameters(mode, 10, 3, 7000, 0.3f, 1); } });
        char b[64]; std::snprintf(b, sizeof b, "maxStep=%.3f", s.maxStep);
        report("Vintage/modeswitch", s.finite && s.maxStep < 0.15, s, b);
    }

    std::puts("== 5. True spillover ==");
    {
        DualSpilloverReverbEffect fx; fx.prepare(FS, BS); fx.setParameters(15, 0.5f, 4, 6500, 0.4f, 1, 1);
        Stats s = run(fx, 3.0, [&](long k) { return k < long(FS) ? 0.5f * u(rng) : 0.0f; },
                      [&](long k) { if (k == (long(FS) / BS) * BS) fx.triggerSpilloverSwap(); });
        const double before = s.rmsAt(0.5, 1.0), after = s.rmsAt(1.0, 1.5);
        char b[96]; std::snprintf(b, sizeof b, "tail ratio=%.3f maxStep=%.3f", after / before, s.maxStep);
        report("Spillover/swap", s.finite && after > 0.3 * before, s, b);
    }

    std::puts("== 6. Real-time factor (10 s noise, block 128) ==");
    std::vector<Case> all = {decayCases[0], decayCases[2], decayCases[6], decayCases[7], decayCases[8], decayCases[9], decayCases[10]};
    for (auto& c : all) {
        IDspEffect* fx = c.make();
        double secs = 0;
        run(*fx, 10.0, [&](long) { return 0.5f * u(rng); }, nullptr, &secs);
        const double rtf = secs / 10.0;
        std::printf("%-28s %s RTF=%.4f (%.1f%% of one core)\n", c.name.c_str(), rtf < 0.25 ? "PASS" : "FAIL", rtf, rtf * 100);
        if (rtf >= 0.25) ++g_fail;
        delete fx;
    }
    std::printf("\nTOTAL FAILURES: %d\n", g_fail);
    return g_fail;
}
