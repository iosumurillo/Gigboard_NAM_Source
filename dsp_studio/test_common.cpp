#include "dsp_common.hpp"
#include <cstdio>
using namespace sgdsp;
int main() {
    int fails = 0;
    // Hermite fractional read on a ramp must be exact (cubic reproduces linear).
    DelayLine dl; dl.allocate(64);
    for (int i = 0; i < 64; ++i) dl.push(i);
    double r = dl.readHermite(10.25);  // newest = 63 -> 63-10.25
    if (std::abs(r - 52.75) > 1e-12) { std::printf("hermite FAIL %f\n", r); ++fails; }
    // Biquad lowpass DC gain == 1, high shelf +6 dB at Nyquist-ish.
    Biquad b; b.setLowpass(48000, 1000, 0.7071);
    double y = 0; for (int i = 0; i < 48000; ++i) y = b.process(1.0);
    if (std::abs(y - 1.0) > 1e-9) { std::printf("LP DC FAIL %f\n", y); ++fails; }
    Biquad hs; hs.setHighShelf(48000, 1000, 0.7071, 6.0);
    y = 0; for (int i = 0; i < 48000; ++i) y = hs.process(1.0);
    if (std::abs(y - 1.0) > 1e-9) { std::printf("HS DC FAIL %f\n", y); ++fails; }
    Biquad ls; ls.setLowShelf(48000, 1000, 0.7071, 6.0);
    y = 0; for (int i = 0; i < 48000; ++i) y = ls.process(1.0);
    if (std::abs(y - 1.9952623) > 1e-6) { std::printf("LS DC FAIL %f\n", y); ++fails; }
    // Soft clip continuity.
    if (std::abs(softClip6dB(1.99526) - 1.99526) > 1e-9 || softClip6dB(100) > 3.9811) { std::puts("clip FAIL"); ++fails; }
    // LFO period.
    SineLFO l; l.prepare(48000); l.setRate(1.0);
    for (int i = 0; i < 12000; ++i) l.next();
    if (std::abs(l.next() - 1.0) > 1e-6) { std::puts("LFO FAIL"); ++fails; }
    { ScopedDenormalGuard g; }
    std::printf("%s (%d fails)\n", fails ? "FAIL" : "OK", fails);
    return fails;
}
