#include "NamLoadCalibrator.h"

#include <algorithm>
#include <cmath>

namespace dsp
{

namespace
{

constexpr double kPiD = 3.14159265358979323846;
constexpr float kMinSampleRateHz = 8000.0f;
constexpr float kMaxSampleRateHz = 384000.0f;
constexpr float kSampleGuardLimit = 1.0e6f;
constexpr double kEpsFloor = 1.0e-12;
constexpr int kCoarseScanCount = 7;

inline float sanitizeFinite(float x) noexcept
{
  return (x >= -kSampleGuardLimit && x <= kSampleGuardLimit) ? x : 0.0f;
}

inline double dbfsToLinear(float dbfs) noexcept
{
  return std::pow(10.0, static_cast<double>(dbfs) / 20.0);
}

template <typename ArrayT>
double computeHannGoertzelMag(const ArrayT& buf,
                              int startIdx,
                              int endIdx,
                              double freqHz,
                              double sampleRate,
                              float dcSubtract) noexcept
{
  const int winLen = endIdx - startIdx;
  if (winLen <= 4)
    return 0.0;

  const double omega = 2.0 * kPiD * freqHz / sampleRate;
  const double coeff = 2.0 * std::cos(omega);
  const double hannStep = 2.0 * kPiD / static_cast<double>(winLen);

  double s1 = 0.0;
  double s2 = 0.0;
  for (int i = 0; i < winLen; ++i)
  {
    const float raw = sanitizeFinite(buf[static_cast<std::uint32_t>(startIdx + i)]) - dcSubtract;
    const double w = 0.5 * (1.0 - std::cos(hannStep * static_cast<double>(i)));
    const double s0 = static_cast<double>(raw) * w + coeff * s1 - s2;
    s2 = s1;
    s1 = s0;
  }

  const double magSq = std::max(0.0, s1 * s1 + s2 * s2 - coeff * s1 * s2);
  return std::sqrt(magSq);
}

double interpolateLogParabolicPeak(double f0, double m0,
                                   double f1, double m1,
                                   double f2, double m2) noexcept
{
  const double u0 = f0 - f1;
  const double u2 = f2 - f1;
  if (!(u0 < -1.0e-6 && u2 > 1.0e-6))
    return f1;

  const double y0 = std::log(std::max(m0, kEpsFloor));
  const double y1 = std::log(std::max(m1, kEpsFloor));
  const double y2 = std::log(std::max(m2, kEpsFloor));

  const double d0 = y0 - y1;
  const double d2 = y2 - y1;
  const double denomDen = u0 * u2 * (u0 - u2);
  if (std::fabs(denomDen) <= 1.0e-12)
    return f1;

  const double a = (u2 * d0 - u0 * d2) / denomDen;
  const double b = (u0 * u0 * d2 - u2 * u2 * d0) / denomDen;
  if (a >= -1.0e-12)
    return f1;

  const double uStar = std::clamp(-b / (2.0 * a), u0, u2);
  return f1 + uStar;
}

} // namespace

NamLoadCalibrator::NamLoadCalibrator(const Config& config) noexcept
    : config_(config)
{
}

void NamLoadCalibrator::invokeInChunks(const std::function<void(float*, int)>& cb,
                                       float* data,
                                       int count) const noexcept
{
  const int blockSize = std::max(config_.callbackBlockSize, 16);
  int offset = 0;
  while (offset < count)
  {
    const int n = std::min(blockSize, count - offset);
    cb(data + offset, n);
    offset += n;
  }
}

float NamLoadCalibrator::measureDcOffset(const std::function<void(float*, int)>& cb) noexcept
{
  int remaining = std::max(config_.warmupSamples, 0);
  if (remaining == 0)
    return 0.0f;

  float lastDc = 0.0f;
  while (remaining > 0)
  {
    const int chunk = std::min(remaining, kMaxProbeSamples);
    std::fill(probeOut_.begin(), probeOut_.begin() + chunk, 0.0f);
    invokeInChunks(cb, probeOut_.data(), chunk);
    remaining -= chunk;

    if (remaining == 0)
    {
      const int tail = std::min(chunk, std::max(config_.dcMeasureTailSamples, 1));
      double sum = 0.0;
      for (int i = chunk - tail; i < chunk; ++i)
        sum += static_cast<double>(sanitizeFinite(probeOut_[static_cast<std::uint32_t>(i)]));
      lastDc = static_cast<float>(sum / static_cast<double>(tail));
    }
  }
  return lastDc;
}

bool NamLoadCalibrator::measureToneGainLinear(float sampleRate,
                                              double freqHz,
                                              float levelDbfs,
                                              int totalCyclesOverride,
                                              const std::function<void(float*, int)>& cb,
                                              float dcOffset,
                                              double& outGainLinear) noexcept
{
  const double fs = static_cast<double>(sampleRate);
  const double f = std::clamp(freqHz, 20.0, fs * 0.44);
  const double samplesPerCycle = fs / f;

  int totalSamples = 0;
  int rampIn = 0;
  int rampOut = 0;
  int evalStart = 0;
  int evalEnd = 0;

  if (totalCyclesOverride > 0)
  {
    const int cycles = std::max(totalCyclesOverride, 4);
    totalSamples = std::clamp(static_cast<int>(std::lround(static_cast<double>(cycles) * samplesPerCycle)),
                              64, kMaxProbeSamples);
    rampIn = std::clamp(static_cast<int>(std::lround(0.5 * samplesPerCycle)), 4, totalSamples / 4);
    rampOut = rampIn;
    evalStart = std::clamp(static_cast<int>(std::lround(2.0 * samplesPerCycle)), rampIn, totalSamples - 32);
    const int maxMeasCycles = std::max(1, static_cast<int>(std::floor(
        static_cast<double>(totalSamples - rampOut - evalStart) / samplesPerCycle)));
    const int measSamples = std::max(16, static_cast<int>(std::lround(
        static_cast<double>(maxMeasCycles) * samplesPerCycle)));
    evalEnd = std::clamp(evalStart + measSamples, evalStart + 16, totalSamples - rampOut);
  }
  else
  {
    const double minHalf = static_cast<double>(std::max(config_.minHighProbeSamples, 64)) * 0.5;
    const double settleCycles = std::max(static_cast<double>(config_.probeSettleCycles),
                                         std::max(2.0, std::ceil(minHalf / samplesPerCycle)));
    const int measCycles = std::max(std::max(config_.probeMeasureCycles, 2),
                                    static_cast<int>(std::ceil(minHalf / samplesPerCycle)));

    const int tailFade = std::clamp(static_cast<int>(std::lround(0.5 * samplesPerCycle)), 4, 128);
    evalStart = static_cast<int>(std::lround(settleCycles * samplesPerCycle));
    int measSamples = static_cast<int>(std::lround(static_cast<double>(measCycles) * samplesPerCycle));

    if (evalStart + measSamples + tailFade > kMaxProbeSamples)
    {
      const int maxEvalSpace = kMaxProbeSamples - tailFade;
      const int minMeas = std::max(32, static_cast<int>(std::lround(2.0 * samplesPerCycle)));
      measSamples = std::min(measSamples, minMeas);
      evalStart = std::max(16, maxEvalSpace - measSamples);
    }

    totalSamples = std::clamp(evalStart + measSamples + tailFade, 64, kMaxProbeSamples);
    rampIn = std::clamp(static_cast<int>(std::lround(0.5 * samplesPerCycle)), 4, std::max(4, evalStart));
    rampOut = std::min(tailFade, totalSamples - (evalStart + measSamples));
    evalEnd = evalStart + measSamples;
  }

  const double amp = dbfsToLinear(levelDbfs);
  const double w = 2.0 * kPiD * f / fs;

  for (int n = 0; n < totalSamples; ++n)
  {
    double env = 1.0;
    if (rampIn > 0 && n < rampIn)
    {
      env = 0.5 * (1.0 - std::cos(kPiD * static_cast<double>(n) / static_cast<double>(rampIn)));
    }
    else if (rampOut > 0 && n >= totalSamples - rampOut)
    {
      const int rem = totalSamples - 1 - n;
      env = 0.5 * (1.0 - std::cos(kPiD * static_cast<double>(rem) / static_cast<double>(rampOut)));
    }
    const float sample = static_cast<float>(amp * env * std::sin(w * static_cast<double>(n)));
    probeRef_[static_cast<std::uint32_t>(n)] = sample;
    probeOut_[static_cast<std::uint32_t>(n)] = sample;
  }

  invokeInChunks(cb, probeOut_.data(), totalSamples);

  const double inMag = computeHannGoertzelMag(probeRef_, evalStart, evalEnd, f, fs, 0.0f);
  const double outMag = computeHannGoertzelMag(probeOut_, evalStart, evalEnd, f, fs, dcOffset);
  if (inMag <= kEpsFloor || outMag <= kEpsFloor)
    return false;

  outGainLinear = outMag / inMag;
  return true;
}

NamImpedanceProfile NamLoadCalibrator::analyze(float sampleRate,
                                               const std::function<void(float*, int)>& processNamCallback) noexcept
{
  NamImpedanceProfile profile{};
  if (!processNamCallback || !(sampleRate >= kMinSampleRateHz && sampleRate <= kMaxSampleRateHz))
    return profile;

  const float dcOffset = measureDcOffset(processNamCallback);

  // 1. Coarse Bass & E_res scan across [f0ScanLowHz .. f0ScanHighHz] (includes 4 points in [resBandLowHz, resBandHighHz])
  const double scanLo = static_cast<double>(config_.f0ScanLowHz);
  const double scanHi = static_cast<double>(config_.f0ScanHighHz);
  const double resLo = static_cast<double>(config_.resBandLowHz);
  const double resHi = static_cast<double>(config_.resBandHighHz);

  const std::array<double, kCoarseScanCount> scanFreqs = {{
      scanLo,
      resLo,
      resLo + (resHi - resLo) / 3.0,
      resLo + 2.0 * (resHi - resLo) / 3.0,
      resHi,
      0.5 * (resHi + scanHi),
      scanHi,
  }};

  std::array<double, kCoarseScanCount> scanMags{};
  for (int i = 0; i < kCoarseScanCount; ++i)
  {
    double gain = 0.0;
    measureToneGainLinear(sampleRate, scanFreqs[static_cast<std::uint32_t>(i)],
                          config_.smallSignalDbfs, 0, processNamCallback, dcOffset, gain);
    scanMags[static_cast<std::uint32_t>(i)] = gain;
  }

  // E_res = RMS over the 4 resonance-band probes [resBandLowHz .. resBandHighHz] (indices 1..4)
  double resSumSq = 0.0;
  for (int i = 1; i <= 4; ++i)
  {
    const double m = scanMags[static_cast<std::uint32_t>(i)];
    resSumSq += m * m;
  }
  const double eRes = std::sqrt(resSumSq / 4.0);

  // 2. Dip band E_dip (3 log-spaced tones) & High inductive band E_high (3 log-spaced tones)
  auto measure3ToneRms = [&](double loHz, double hiHz) noexcept -> double
  {
    const std::array<double, 3> freqs = {{loHz, std::sqrt(loHz * hiHz), hiHz}};
    double sumSq = 0.0;
    for (double f : freqs)
    {
      double g = 0.0;
      measureToneGainLinear(sampleRate, f, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, g);
      sumSq += g * g;
    }
    return std::sqrt(sumSq / 3.0);
  };

  const double eDip = measure3ToneRms(static_cast<double>(config_.dipBandLowHz),
                                      static_cast<double>(config_.dipBandHighHz));
  const double eHigh = measure3ToneRms(static_cast<double>(config_.highBandLowHz),
                                       static_cast<double>(config_.highBandHighHz));

  if (eRes > kEpsFloor && eDip > kEpsFloor)
    profile.deltaResDb = static_cast<float>(20.0 * std::log10(eRes / eDip));
  if (eHigh > kEpsFloor && eDip > kEpsFloor)
    profile.deltaHighDb = static_cast<float>(20.0 * std::log10(eHigh / eDip));

  // 3. Refine detectedF0Hz around coarse peak using 2 fine neighbor probes + 3-point log-parabolic fit
  int peakIdx = 0;
  double maxMag = 0.0;
  double minMag = 1.0e12;
  for (int i = 0; i < kCoarseScanCount; ++i)
  {
    const double m = scanMags[static_cast<std::uint32_t>(i)];
    if (m > maxMag)
    {
      maxMag = m;
      peakIdx = i;
    }
    if (m > kEpsFloor && m < minMag)
      minMag = m;
  }

  if (maxMag > kEpsFloor && (maxMag / std::max(minMag, kEpsFloor)) >= static_cast<double>(config_.minFlatPeakRatio))
  {
    const double step = static_cast<double>(std::max(config_.fineScanStepHz, 1.0f));
    double f0Probe = 0.0, f1Probe = 0.0, f2Probe = 0.0;
    double m0Probe = 0.0, m1Probe = 0.0, m2Probe = 0.0;

    if (peakIdx == 0)
    {
      f0Probe = scanFreqs[0];
      f1Probe = std::min(scanHi - step, f0Probe + step);
      f2Probe = std::min(scanHi, f1Probe + step);
      m0Probe = scanMags[0];
      measureToneGainLinear(sampleRate, f1Probe, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, m1Probe);
      measureToneGainLinear(sampleRate, f2Probe, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, m2Probe);
    }
    else if (peakIdx == kCoarseScanCount - 1)
    {
      f2Probe = scanFreqs[kCoarseScanCount - 1];
      f1Probe = std::max(scanLo + step, f2Probe - step);
      f0Probe = std::max(scanLo, f1Probe - step);
      m2Probe = scanMags[kCoarseScanCount - 1];
      measureToneGainLinear(sampleRate, f0Probe, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, m0Probe);
      measureToneGainLinear(sampleRate, f1Probe, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, m1Probe);
    }
    else
    {
      f1Probe = scanFreqs[static_cast<std::uint32_t>(peakIdx)];
      f0Probe = std::max(scanLo, f1Probe - step);
      f2Probe = std::min(scanHi, f1Probe + step);
      m1Probe = scanMags[static_cast<std::uint32_t>(peakIdx)];
      measureToneGainLinear(sampleRate, f0Probe, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, m0Probe);
      measureToneGainLinear(sampleRate, f2Probe, config_.smallSignalDbfs, 0, processNamCallback, dcOffset, m2Probe);
    }

    const double refined = interpolateLogParabolicPeak(f0Probe, m0Probe, f1Probe, m1Probe, f2Probe, m2Probe);
    profile.detectedF0Hz = std::clamp(static_cast<float>(refined), config_.f0ScanLowHz, config_.f0ScanHighHz);
  }
  else
  {
    profile.detectedF0Hz = config_.burstFreqHz;
  }

  // 4. Dual-level 95 Hz 8-cycle tone-burst dynamic bass compression test (-24 dBFS vs -6 dBFS)
  const double burstFreq = static_cast<double>(config_.burstFreqHz);
  double gLowLin = 0.0;
  double gHighLin = 0.0;
  const float dcLow = measureDcOffset(processNamCallback);
  const bool lowOk = measureToneGainLinear(sampleRate, burstFreq, config_.smallSignalDbfs,
                                           config_.burstCycles, processNamCallback, dcLow, gLowLin);
  const float dcHigh = measureDcOffset(processNamCallback);
  const bool highOk = measureToneGainLinear(sampleRate, burstFreq, config_.largeSignalDbfs,
                                            config_.burstCycles, processNamCallback, dcHigh, gHighLin);

  if (lowOk && highOk)
  {
    const double gLowDb = 20.0 * std::log10(gLowLin);
    const double gHighDb = 20.0 * std::log10(gHighLin);
    profile.deltaCompDb = static_cast<float>(gLowDb - gHighDb);
  }

  return profile;
}

bool NamLoadCalibrator::applyAutoCalibration(ReactiveLoadSimulator& simulator,
                                             const NamImpedanceProfile& profile,
                                             const Config& config,
                                             bool snapImmediately) noexcept
{
  ReactiveLoadSimulator::Params p = simulator.getParams();
  if (!p.auto_calibrate)
    return false;

  const float deltaRes = profile.deltaResDb;
  const float deltaComp = profile.deltaCompDb;

  if (deltaRes < config.resistiveThresholdDb)
  {
    // Case 1: Resistive load or pure preamp capture (< 1.5 dB)
    p.mix = config.case1Mix;
    p.poweramp_damping = config.case1Damping;
    p.speaker_thump_dyn = (deltaComp < config.compThresholdDb)
                              ? config.case1ThumpLowComp
                              : config.case1ThumpHighComp;
  }
  else if (deltaRes <= config.aggressiveThresholdDb)
  {
    // Case 2: Hybrid / soft reactive footprint (1.5 .. 4.5 dB)
    const float span = std::max(config.aggressiveThresholdDb - config.resistiveThresholdDb, 1.0e-3f);
    const float t = std::clamp((deltaRes - config.resistiveThresholdDb) / span, 0.0f, 1.0f);
    p.mix = config.case2MixStart + t * (config.case2MixEnd - config.case2MixStart);
    p.poweramp_damping = config.case2Damping;
    p.speaker_thump_dyn = config.case2Thump;
    p.cab_resonance_freq = std::clamp(profile.detectedF0Hz, config.f0ScanLowHz, config.f0ScanHighHz);
  }
  else
  {
    // Case 3: Aggressive reactive cabinet load already imprinted (> 4.5 dB)
    p.mix = config.case3SweetenerMix;
    p.poweramp_damping = config.case3Damping;
    p.speaker_thump_dyn = (deltaComp < config.compThresholdDb)
                              ? config.case3ThumpLowComp
                              : config.case3ThumpHighComp;
    p.cab_resonance_freq = std::clamp(profile.detectedF0Hz, config.f0ScanLowHz, config.f0ScanHighHz);
  }

  simulator.setParams(p);
  if (snapImmediately)
    simulator.snapParameters();

  return true;
}

bool NamLoadCalibrator::applyAutoCalibration(ReactiveLoadSimulator& simulator,
                                             const NamImpedanceProfile& profile,
                                             bool snapImmediately) const noexcept
{
  return applyAutoCalibration(simulator, profile, config_, snapImmediately);
}

NamImpedanceProfile NamLoadCalibrator::calibrate(ReactiveLoadSimulator& simulator,
                                                 float sampleRate,
                                                 const std::function<void(float*, int)>& processNamCallback,
                                                 bool snapImmediately) noexcept
{
  const NamImpedanceProfile profile = analyze(sampleRate, processNamCallback);
  applyAutoCalibration(simulator, profile, snapImmediately);
  return profile;
}

} // namespace dsp
