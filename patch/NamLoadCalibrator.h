#ifndef NAM_LOAD_CALIBRATOR_H
#define NAM_LOAD_CALIBRATOR_H

#include "ReactiveLoadSimulator.h"

#include <array>
#include <cstdint>
#include <functional>

namespace dsp
{

struct NamImpedanceProfile
{
  float deltaResDb = 0.0f;    // 20 * log10(E_res / E_dip)
  float deltaCompDb = 0.0f;   // G_low - G_high at burstFreqHz (dB)
  float detectedF0Hz = 95.0f; // Detected bass resonance peak frequency (Hz)
  float deltaHighDb = 0.0f;   // 20 * log10(E_high / E_dip)
};

/**
 * Offline NAM A2 impedance/compression footprint analyzer and auto-calibrator.
 * Intended to be invoked once when loading a .nam model outside the real-time audio thread;
 * uses fixed internal buffers with zero dynamic heap allocations.
 */
class NamLoadCalibrator
{
public:
  static constexpr int kAnalysisSamples = 4096;
  static constexpr int kMaxProbeSamples = 8192;

  struct Config
  {
    float smallSignalDbfs = -24.0f;
    float largeSignalDbfs = -6.0f;

    float resBandLowHz = 80.0f;
    float resBandHighHz = 110.0f;
    float f0ScanLowHz = 65.0f;
    float f0ScanHighHz = 140.0f;
    float dipBandLowHz = 200.0f;
    float dipBandHighHz = 300.0f;
    float highBandLowHz = 2200.0f;
    float highBandHighHz = 3500.0f;

    float burstFreqHz = 95.0f;
    int burstCycles = 8;

    float resistiveThresholdDb = 1.5f;   // Case 1 upper bound
    float aggressiveThresholdDb = 4.5f;  // Case 2 upper bound
    float compThresholdDb = 1.0f;        // Low-frequency dynamic compression threshold

    float case1Mix = 1.0f;
    float case1Damping = 0.35f;
    float case1ThumpLowComp = 0.40f;
    float case1ThumpHighComp = 0.15f;

    float case2MixStart = 0.65f;
    float case2MixEnd = 0.25f;
    float case2Damping = 0.65f;
    float case2Thump = 0.20f;

    float case3SweetenerMix = 0.0f;      // 0.0f full bypass of double peak; 0.15f for sweetener mode
    float case3Damping = 0.85f;
    float case3ThumpLowComp = 0.10f;
    float case3ThumpHighComp = 0.0f;

    int callbackBlockSize = 256;
    int warmupSamples = 1024;
    int dcMeasureTailSamples = 256;

    float probeSettleCycles = 3.0f;      // Pre-measurement cycles so resonant tank settles
    int probeMeasureCycles = 2;          // Minimum exact cycles inside Hann measurement window
    int minHighProbeSamples = 512;       // Minimum samples for high-frequency probes
    float fineScanStepHz = 5.0f;         // Fine f0 refinement step around coarse peak
    float minFlatPeakRatio = 1.03f;
  };

  NamLoadCalibrator() noexcept = default;
  explicit NamLoadCalibrator(const Config& config) noexcept;

  void setConfig(const Config& config) noexcept { config_ = config; }
  const Config& getConfig() const noexcept { return config_; }

  /// Offline steady-state low-level tone probes + 95 Hz dual-level tone-burst analysis.
  NamImpedanceProfile analyze(float sampleRate,
                              const std::function<void(float*, int)>& processNamCallback) noexcept;

  /// Applies auto-calibration rules when simulator.getParams().auto_calibrate is true.
  /// Returns true if simulator parameters were updated.
  static bool applyAutoCalibration(ReactiveLoadSimulator& simulator,
                                   const NamImpedanceProfile& profile,
                                   const Config& config,
                                   bool snapImmediately = true) noexcept;

  bool applyAutoCalibration(ReactiveLoadSimulator& simulator,
                            const NamImpedanceProfile& profile,
                            bool snapImmediately = true) const noexcept;

  /// Convenience helper: runs analyze() and applyAutoCalibration() in one call.
  NamImpedanceProfile calibrate(ReactiveLoadSimulator& simulator,
                                float sampleRate,
                                const std::function<void(float*, int)>& processNamCallback,
                                bool snapImmediately = true) noexcept;

private:
  void invokeInChunks(const std::function<void(float*, int)>& cb,
                      float* data,
                      int count) const noexcept;
  float measureDcOffset(const std::function<void(float*, int)>& cb) noexcept;
  bool measureToneGainLinear(float sampleRate,
                             double freqHz,
                             float levelDbfs,
                             int totalCyclesOverride,
                             const std::function<void(float*, int)>& cb,
                             float dcOffset,
                             double& outGainLinear) noexcept;

  Config config_{};
  std::array<float, kMaxProbeSamples> probeRef_{};
  std::array<float, kMaxProbeSamples> probeOut_{};
};

} // namespace dsp

#endif // NAM_LOAD_CALIBRATOR_H
