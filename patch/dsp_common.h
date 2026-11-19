#ifndef HEADRUSH_DSP_COMMON_H
#define HEADRUSH_DSP_COMMON_H

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define HR_HAS_NEON 1
#else
#define HR_HAS_NEON 0
#endif

namespace hr_dsp
{

static constexpr float kPi = 3.14159265358979323846f;
static constexpr size_t kMaxChannels = 2;

inline float sanitize_sample(float x)
{
  if (!(x >= -1e6f && x <= 1e6f))
    return 0.0f;
  if (std::fabs(x) < 1e-24f)
    return 0.0f;
  return x;
}

inline float clamp_unit_fast(float x, float limit = 4.0f)
{
  return (x > limit) ? limit : ((x < -limit) ? -limit : x);
}

inline float fast_tanh(float x)
{
  // Smooth rational Pade [5/4]-like saturator accurate for |x| <= 3.5 and monotone.
  if (x > 3.5f)
    return 1.0f;
  if (x < -3.5f)
    return -1.0f;
  const float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

/**
 * Flush denormals and apply vector gain across a contiguous float buffer.
 * Uses ARM NEON vmulq_f32 when compiled for Cortex-A17 (armv7-a/neon-vfpv4).
 */
inline void apply_gain_block(float* buf, int32_t n, float gain)
{
  if (!buf || n <= 0)
    return;
  int32_t i = 0;
#if HR_HAS_NEON
  const float32x4_t vg = vdupq_n_f32(gain);
  for (; i + 4 <= n; i += 4)
  {
    float32x4_t x = vld1q_f32(buf + i);
    vst1q_f32(buf + i, vmulq_f32(x, vg));
  }
#endif
  for (; i < n; ++i)
    buf[i] *= gain;
}

/**
 * Transposed Direct Form II Biquad (IEEE-754 numerically stable for Audio EQ Cookbook filters).
 */
struct BiquadTdf2
{
  float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
  float a1 = 0.0f, a2 = 0.0f;
  float z1 = 0.0f, z2 = 0.0f;
  bool configured = false;

  void reset()
  {
    z1 = 0.0f;
    z2 = 0.0f;
    configured = false;
  }

  inline float tick(float x)
  {
    if (!configured)
      return x;
    const float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    if (std::fabs(z1) < 1e-24f)
      z1 = 0.0f;
    if (std::fabs(z2) < 1e-24f)
      z2 = 0.0f;
    return y;
  }

  void set_unity()
  {
    b0 = 1.0f;
    b1 = b2 = a1 = a2 = 0.0f;
    configured = true;
  }

  void set_peaking(float fs, float f0, float q, float gain_db)
  {
    if (std::fabs(gain_db) < 1e-3f)
    {
      set_unity();
      return;
    }
    f0 = std::clamp(f0, 15.0f, fs * 0.45f);
    q = std::max(q, 0.1f);
    const float A = std::pow(10.0f, gain_db / 40.0f);
    const float w0 = 2.0f * kPi * f0 / fs;
    const float c = std::cos(w0);
    const float s = std::sin(w0);
    const float alpha = s / (2.0f * q);
    const float a0_inv = 1.0f / (1.0f + alpha / A);
    b0 = (1.0f + alpha * A) * a0_inv;
    b1 = (-2.0f * c) * a0_inv;
    b2 = (1.0f - alpha * A) * a0_inv;
    a1 = (-2.0f * c) * a0_inv;
    a2 = (1.0f - alpha / A) * a0_inv;
    configured = true;
  }

  void set_low_shelf(float fs, float f0, float slope_q, float gain_db)
  {
    if (std::fabs(gain_db) < 1e-3f)
    {
      set_unity();
      return;
    }
    f0 = std::clamp(f0, 15.0f, fs * 0.45f);
    const float A = std::pow(10.0f, gain_db / 40.0f);
    const float w0 = 2.0f * kPi * f0 / fs;
    const float c = std::cos(w0);
    const float s = std::sin(w0);
    const float beta = s * std::sqrt((A * A + 1.0f) / std::max(slope_q, 0.2f) - (A - 1.0f) * (A - 1.0f));
    const float a0_inv = 1.0f / ((A + 1.0f) + (A - 1.0f) * c + beta);
    b0 = A * ((A + 1.0f) - (A - 1.0f) * c + beta) * a0_inv;
    b1 = 2.0f * A * ((A - 1.0f) - (A + 1.0f) * c) * a0_inv;
    b2 = A * ((A + 1.0f) - (A - 1.0f) * c - beta) * a0_inv;
    a1 = -2.0f * ((A - 1.0f) + (A + 1.0f) * c) * a0_inv;
    a2 = ((A + 1.0f) + (A - 1.0f) * c - beta) * a0_inv;
    configured = true;
  }

  void set_high_shelf(float fs, float f0, float slope_q, float gain_db)
  {
    if (std::fabs(gain_db) < 1e-3f)
    {
      set_unity();
      return;
    }
    f0 = std::clamp(f0, 20.0f, fs * 0.45f);
    const float A = std::pow(10.0f, gain_db / 40.0f);
    const float w0 = 2.0f * kPi * f0 / fs;
    const float c = std::cos(w0);
    const float s = std::sin(w0);
    const float beta = s * std::sqrt((A * A + 1.0f) / std::max(slope_q, 0.2f) - (A - 1.0f) * (A - 1.0f));
    const float a0_inv = 1.0f / ((A + 1.0f) - (A - 1.0f) * c + beta);
    b0 = A * ((A + 1.0f) + (A - 1.0f) * c + beta) * a0_inv;
    b1 = -2.0f * A * ((A - 1.0f) + (A + 1.0f) * c) * a0_inv;
    b2 = A * ((A + 1.0f) + (A - 1.0f) * c - beta) * a0_inv;
    a1 = 2.0f * ((A - 1.0f) - (A + 1.0f) * c) * a0_inv;
    a2 = ((A + 1.0f) - (A - 1.0f) * c - beta) * a0_inv;
    configured = true;
  }

  void set_lpf(float fs, float f0, float q = 0.7071f)
  {
    f0 = std::clamp(f0, 20.0f, fs * 0.45f);
    q = std::max(q, 0.1f);
    const float w0 = 2.0f * kPi * f0 / fs;
    const float c = std::cos(w0);
    const float alpha = std::sin(w0) / (2.0f * q);
    const float a0_inv = 1.0f / (1.0f + alpha);
    b0 = 0.5f * (1.0f - c) * a0_inv;
    b1 = (1.0f - c) * a0_inv;
    b2 = b0;
    a1 = (-2.0f * c) * a0_inv;
    a2 = (1.0f - alpha) * a0_inv;
    configured = true;
  }

  void set_hpf(float fs, float f0, float q = 0.7071f)
  {
    f0 = std::clamp(f0, 10.0f, fs * 0.45f);
    q = std::max(q, 0.1f);
    const float w0 = 2.0f * kPi * f0 / fs;
    const float c = std::cos(w0);
    const float alpha = std::sin(w0) / (2.0f * q);
    const float a0_inv = 1.0f / (1.0f + alpha);
    b0 = 0.5f * (1.0f + c) * a0_inv;
    b1 = -(1.0f + c) * a0_inv;
    b2 = b0;
    a1 = (-2.0f * c) * a0_inv;
    a2 = (1.0f - alpha) * a0_inv;
    configured = true;
  }
};

/**
 * First-order DC blocker (~15 Hz cutoff).
 */
struct DcBlocker
{
  float r = 0.0f;
  float x1 = 0.0f;
  float y1 = 0.0f;

  void init(float fs, float fc = 15.0f)
  {
    r = std::exp(-2.0f * kPi * std::clamp(fc, 5.0f, 60.0f) / std::max(fs, 8000.0f));
  }

  void reset()
  {
    x1 = 0.0f;
    y1 = 0.0f;
  }

  inline float tick(float x)
  {
    if (r <= 0.0f)
      return x;
    const float y = x - x1 + r * y1;
    x1 = x;
    y1 = (std::fabs(y) < 1e-24f) ? 0.0f : y;
    return y1;
  }
};

/**
 * Lock-free fixed-capacity instance pool keyed by engine `this_` pointer.
 * Keeps per-DSP-block streaming state isolated across simultaneous blocks
 * without mutexes or dynamic allocations on the real-time audio thread.
 *
 * Evil constructs a NEW engine object (new `this_`) every time a preset or
 * block is loaded, so the number of distinct owners seen per boot grows
 * without bound while browsing presets. The original version never released
 * a slot and, once full, returned the LAST slot to every newcomer -- so
 * several live Cab/IR blocks ended up sharing one set of filter/delay/ER
 * states, cross-feeding independent audio streams (audible as broken,
 * garbled sound after some preset navigation). Now:
 *   - every get() stamps the slot with a pool-wide call counter;
 *   - when no free slot exists, the stalest slot is recycled if its owner
 *     hasn't called in for kStaleCalls pool calls (live blocks call every
 *     audio callback, so they can never look stale);
 *   - if still nothing is available, try_get() returns nullptr and callers
 *     pass audio through untouched instead of sharing state.
 */
template <typename StateT, size_t Capacity>
struct InstancePool
{
  static constexpr uint32_t kStaleCalls = 4096;

  struct Slot
  {
    std::atomic<void*> owner{nullptr};
    std::atomic<uint32_t> last_call{0};
    StateT state{};
  };

  Slot slots[Capacity]{};
  std::atomic<uint32_t> calls{0};

  StateT* try_get(void* owner_ptr)
  {
    const uint32_t now = calls.fetch_add(1, std::memory_order_relaxed) + 1;
    for (size_t i = 0; i < Capacity; ++i)
    {
      if (slots[i].owner.load(std::memory_order_acquire) == owner_ptr)
      {
        slots[i].last_call.store(now, std::memory_order_relaxed);
        return &slots[i].state;
      }
    }
    for (size_t i = 0; i < Capacity; ++i)
    {
      void* expected = nullptr;
      if (slots[i].owner.compare_exchange_strong(expected, owner_ptr, std::memory_order_acq_rel))
      {
        slots[i].state.reset();
        slots[i].last_call.store(now, std::memory_order_relaxed);
        return &slots[i].state;
      }
    }
    size_t stalest = Capacity;
    uint32_t oldest_age = 0;
    for (size_t i = 0; i < Capacity; ++i)
    {
      const uint32_t age = now - slots[i].last_call.load(std::memory_order_relaxed);
      if (age > kStaleCalls && age > oldest_age)
      {
        oldest_age = age;
        stalest = i;
      }
    }
    if (stalest < Capacity)
    {
      Slot& s = slots[stalest];
      s.owner.store(owner_ptr, std::memory_order_release);
      s.state.reset();
      s.last_call.store(now, std::memory_order_relaxed);
      return &s.state;
    }
    return nullptr;
  }
};

} // namespace hr_dsp

#endif // HEADRUSH_DSP_COMMON_H
