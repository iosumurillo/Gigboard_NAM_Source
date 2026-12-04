#include "ReactiveLoadSimulator.h"

#include <algorithm>
#include <cmath>

namespace dsp
{

namespace
{

constexpr double kPiD = 3.14159265358979323846;
constexpr float kPiF = 3.14159265358979323846f;
constexpr float kMinSampleRateHz = 8000.0f;
constexpr float kMaxSampleRateHz = 384000.0f;
constexpr float kSampleGuardLimit = 1.0e6f;
constexpr float kSettledEps = 1.0e-5f;
constexpr std::uint32_t kSlewCoeffUpdateMask = 7u;

inline float clampFinite(float v, float lo, float hi, float fallback) noexcept
{
  if (v >= lo && v <= hi)
    return v;
  if (v < lo)
    return lo;
  if (v > hi)
    return hi;
  return fallback;
}

inline float fastTanhC1(float u) noexcept
{
  if (u >= 3.0f)
    return 1.0f;
  if (u <= -3.0f)
    return -1.0f;
  const float u2 = u * u;
  return u * (27.0f + u2) / (27.0f + 9.0f * u2);
}

inline double computeSvfMagAtOmega(double wRef, double g, double k0, double m10) noexcept
{
  const double u = std::tan(0.5 * wRef) / std::max(g, 1.0e-12);
  const double re = 1.0 - u * u;
  const double imNum = (k0 + m10) * u;
  const double imDen = k0 * u;
  const double numSq = re * re + imNum * imNum;
  const double denSq = std::max(re * re + imDen * imDen, 1.0e-24);
  return std::sqrt(numSq / denSq);
}

inline double computeBiquadMagAtOmega(double wRef, double b0, double b1, double b2,
                                      double a1, double a2) noexcept
{
  const double c1 = std::cos(wRef);
  const double s1 = std::sin(wRef);
  const double c2 = std::cos(2.0 * wRef);
  const double s2 = std::sin(2.0 * wRef);

  const double numR = b0 + b1 * c1 + b2 * c2;
  const double numI = -(b1 * s1 + b2 * s2);
  const double denR = 1.0 + a1 * c1 + a2 * c2;
  const double denI = -(a1 * s1 + a2 * s2);

  const double numSq = numR * numR + numI * numI;
  const double denSq = std::max(denR * denR + denI * denI, 1.0e-24);
  return std::sqrt(numSq / denSq);
}

} // namespace

void ReactiveLoadSimulator::Smoother::setTimeConstant(float ms, float fs) noexcept
{
  if (ms <= 0.0f || fs <= 0.0f)
  {
    alpha = 1.0f;
    return;
  }
  const float tauSamples = ms * 0.001f * fs;
  alpha = 1.0f - std::exp(-1.0f / std::max(tauSamples, 1.0f));
}

void ReactiveLoadSimulator::Smoother::snap(float value) noexcept
{
  current = value;
  target = value;
}

bool ReactiveLoadSimulator::Smoother::isSettled() const noexcept
{
  return std::fabs(target - current) <= kSettledEps * (1.0f + std::fabs(target));
}

float ReactiveLoadSimulator::Smoother::tick() noexcept
{
  if (isSettled())
  {
    current = target;
    return current;
  }
  current += alpha * (target - current);
  return current;
}

void ReactiveLoadSimulator::ChannelState::reset(float nominalRe, float nominalRms) noexcept
{
  fluxLpState = 0.0f;
  dcX1 = 0.0f;
  dcY1 = 0.0f;
  svfIc1 = 0.0f;
  svfIc2 = 0.0f;
  bqZ1 = 0.0f;
  bqZ2 = 0.0f;
  envThermalSq = 0.0f;
  envExcursionSq = 0.0f;
  lastReEff = nominalRe;
  lastRmsEff = nominalRms;
}

ReactiveLoadSimulator::ReactiveLoadSimulator() noexcept
{
  setPreset(CabinetPresetId::Cab4x12ClosedV30, true);
  prepare(48000.0f);
}

void ReactiveLoadSimulator::prepare(float sampleRate) noexcept
{
  sampleRate_ = clampFinite(sampleRate, kMinSampleRateHz, kMaxSampleRateHz, 48000.0f);
  prepared_ = true;
  updateTimeConstants();
  reset();
  snapParameters();
}

void ReactiveLoadSimulator::reset() noexcept
{
  for (auto& ch : channels_)
    ch.reset(cachedRe0_, cachedRms0_);
  coeffDecimCounter_ = 0u;
}

void ReactiveLoadSimulator::setPreset(CabinetPresetId presetId, bool applyPresetDefaults) noexcept
{
  const auto idx = static_cast<std::uint32_t>(presetId);
  const auto maxCount = static_cast<std::uint32_t>(CabinetPresetId::Count);
  const CabinetPresetId resolvedId = (idx < maxCount) ? presetId : CabinetPresetId::Cab4x12ClosedV30;

  if (!applyPresetDefaults && resolvedId == presetId_)
    return;

  presetId_ = resolvedId;

  if (applyPresetDefaults)
  {
    const auto& preset = getPreset();
    setCabResonanceFreq(preset.nominalF0Hz);
    setCabResonancePeak(preset.defaultPeak);
    setVoiceCoilInductance(preset.defaultInduct);
    setPowerampDamping(preset.defaultDamping);
  }
  coeffsDirty_ = true;
  if (prepared_)
    updateCoefficientsFromSmoothed();
}

const CabinetPreset& ReactiveLoadSimulator::getPreset() const noexcept
{
  const auto idx = static_cast<std::uint32_t>(presetId_);
  return kCabinetPresets[(idx < kCabinetPresets.size()) ? idx : 0u];
}

void ReactiveLoadSimulator::setParams(const Params& params) noexcept
{
  targetParams_.auto_calibrate = params.auto_calibrate;
  setCabResonanceFreq(params.cab_resonance_freq);
  setCabResonancePeak(params.cab_resonance_peak);
  setVoiceCoilInductance(params.voice_coil_inductance);
  setPowerampDamping(params.poweramp_damping);
  setSpeakerThumpDyn(params.speaker_thump_dyn);
  setMix(params.mix);
  setBypass(params.bypass);
  setNfbPresence(params.nfb_presence);
  setNfbDepth(params.nfb_depth);
  setTransformerSat(params.transformer_sat);
}

void ReactiveLoadSimulator::setCabResonanceFreq(float hz) noexcept
{
  targetParams_.cab_resonance_freq = clampFinite(hz, 65.0f, 140.0f, targetParams_.cab_resonance_freq);
  smFreq_.setTarget(targetParams_.cab_resonance_freq);
}

void ReactiveLoadSimulator::setCabResonancePeak(float peak01) noexcept
{
  targetParams_.cab_resonance_peak = clampFinite(peak01, 0.0f, 1.0f, targetParams_.cab_resonance_peak);
  smPeak_.setTarget(targetParams_.cab_resonance_peak);
}

void ReactiveLoadSimulator::setVoiceCoilInductance(float induct01) noexcept
{
  targetParams_.voice_coil_inductance = clampFinite(induct01, 0.0f, 1.0f, targetParams_.voice_coil_inductance);
  smInduct_.setTarget(targetParams_.voice_coil_inductance);
}

void ReactiveLoadSimulator::setPowerampDamping(float damping01) noexcept
{
  targetParams_.poweramp_damping = clampFinite(damping01, 0.0f, 1.0f, targetParams_.poweramp_damping);
  smDamping_.setTarget(targetParams_.poweramp_damping);
}

void ReactiveLoadSimulator::setSpeakerThumpDyn(float thump01) noexcept
{
  targetParams_.speaker_thump_dyn = clampFinite(thump01, 0.0f, 1.0f, targetParams_.speaker_thump_dyn);
  smThump_.setTarget(targetParams_.speaker_thump_dyn);
}

void ReactiveLoadSimulator::setMix(float mix01) noexcept
{
  targetParams_.mix = clampFinite(mix01, 0.0f, 1.0f, targetParams_.mix);
  smMix_.setTarget(targetParams_.mix);
}

void ReactiveLoadSimulator::setBypass(bool bypass) noexcept
{
  targetParams_.bypass = bypass;
  smActive_.setTarget(bypass ? 0.0f : 1.0f);
}

void ReactiveLoadSimulator::setNfbPresence(float presence01) noexcept
{
  targetParams_.nfb_presence = clampFinite(presence01, 0.0f, 1.0f, targetParams_.nfb_presence);
  smPresence_.setTarget(targetParams_.nfb_presence);
}

void ReactiveLoadSimulator::setNfbDepth(float depth01) noexcept
{
  targetParams_.nfb_depth = clampFinite(depth01, 0.0f, 1.0f, targetParams_.nfb_depth);
  smDepth_.setTarget(targetParams_.nfb_depth);
}

void ReactiveLoadSimulator::setTransformerSat(float sat01) noexcept
{
  targetParams_.transformer_sat = clampFinite(sat01, 0.0f, 1.0f, targetParams_.transformer_sat);
  smOtSat_.setTarget(targetParams_.transformer_sat);
}

void ReactiveLoadSimulator::setPhysicalConfig(const PhysicalConfig& config) noexcept
{
  config_ = config;
  config_.calibrationRefHz = clampFinite(config_.calibrationRefHz, 80.0f, 2000.0f, 400.0f);
  config_.zOutOpenLoopOhms = clampFinite(config_.zOutOpenLoopOhms, 1.0f, 100.0f, 24.0f);
  config_.zOutSolidStateOhms = clampFinite(config_.zOutSolidStateOhms, 0.02f, 10.0f, 0.25f);
  config_.paramSmoothMs = clampFinite(config_.paramSmoothMs, 0.5f, 100.0f, 5.0f);
  config_.excursionTimeMs = clampFinite(config_.excursionTimeMs, 1.0f, 200.0f, 15.0f);
  config_.thermalAttackMs = clampFinite(config_.thermalAttackMs, 10.0f, 5000.0f, 350.0f);
  config_.thermalReleaseMs = clampFinite(config_.thermalReleaseMs, 10.0f, 10000.0f, 800.0f);
  config_.maxThermalReRise = clampFinite(config_.maxThermalReRise, 0.0f, 0.50f, 0.15f);
  config_.maxExcursionRmsDrop = clampFinite(config_.maxExcursionRmsDrop, 0.0f, 0.85f, 0.45f);
  config_.otFluxCornerHz = clampFinite(config_.otFluxCornerHz, 30.0f, 500.0f, 110.0f);
  config_.otAsymmetry = clampFinite(config_.otAsymmetry, 0.0f, 0.50f, 0.16f);
  config_.otMaxDrive = clampFinite(config_.otMaxDrive, 0.0f, 3.0f, 1.35f);
  config_.presenceCornerHz = clampFinite(config_.presenceCornerHz, 800.0f, 8000.0f, 2500.0f);
  config_.maxPresenceGainRatio = clampFinite(config_.maxPresenceGainRatio, 1.0f, 6.0f, 3.0f);
  config_.depthZOutFraction = clampFinite(config_.depthZOutFraction, 0.0f, 1.0f, 0.65f);
  config_.excursionVelocityScale = clampFinite(config_.excursionVelocityScale, 0.1f, 5.0f, 1.6f);
  config_.dcBlockerHz = clampFinite(config_.dcBlockerHz, 2.0f, 40.0f, 12.0f);
  config_.minRmsOhms = clampFinite(config_.minRmsOhms, 0.01f, 5.0f, 0.05f);
  config_.denormalFloor = clampFinite(config_.denormalFloor, 1.0e-30f, 1.0e-12f, 1.0e-18f);
  config_.maxExcursionF0Shift = clampFinite(config_.maxExcursionF0Shift, 0.0f, 0.30f, 0.18f);
  config_.backEmfCoupling = clampFinite(config_.backEmfCoupling, 0.0f, 0.22f, 0.16f);
  config_.otHysteresis = clampFinite(config_.otHysteresis, 0.0f, 0.25f, 0.14f);
  config_.sagDampingCoupling = clampFinite(config_.sagDampingCoupling, 0.0f, 0.40f, 0.22f);
  config_.coneBlNonlinearity = clampFinite(config_.coneBlNonlinearity, 0.0f, 0.35f, 0.18f);
  config_.otHystCornerHz = clampFinite(config_.otHystCornerHz, 40.0f, 800.0f, 180.0f);
  config_.bemfLpCornerHz = clampFinite(config_.bemfLpCornerHz, 120.0f, 1500.0f, 600.0f);
  config_.sagAttackMs = clampFinite(config_.sagAttackMs, 1.0f, 100.0f, 8.0f);
  config_.sagReleaseMs = clampFinite(config_.sagReleaseMs, 15.0f, 1000.0f, 120.0f);

  if (prepared_)
  {
    updateTimeConstants();
    coeffsDirty_ = true;
    updateCoefficientsFromSmoothed();
  }
}

void ReactiveLoadSimulator::snapParameters() noexcept
{
  smFreq_.snap(targetParams_.cab_resonance_freq);
  smPeak_.snap(targetParams_.cab_resonance_peak);
  smInduct_.snap(targetParams_.voice_coil_inductance);
  smDamping_.snap(targetParams_.poweramp_damping);
  smThump_.snap(targetParams_.speaker_thump_dyn);
  smMix_.snap(targetParams_.mix);
  smActive_.snap(targetParams_.bypass ? 0.0f : 1.0f);
  smPresence_.snap(targetParams_.nfb_presence);
  smDepth_.snap(targetParams_.nfb_depth);
  smOtSat_.snap(targetParams_.transformer_sat);
  coeffsDirty_ = true;
  updateCoefficientsFromSmoothed();
}

void ReactiveLoadSimulator::updateTimeConstants() noexcept
{
  const float fs = sampleRate_;
  smFreq_.setTimeConstant(config_.paramSmoothMs, fs);
  smPeak_.setTimeConstant(config_.paramSmoothMs, fs);
  smInduct_.setTimeConstant(config_.paramSmoothMs, fs);
  smDamping_.setTimeConstant(config_.paramSmoothMs, fs);
  smThump_.setTimeConstant(config_.paramSmoothMs, fs);
  smMix_.setTimeConstant(config_.paramSmoothMs, fs);
  smActive_.setTimeConstant(config_.paramSmoothMs, fs);
  smPresence_.setTimeConstant(config_.paramSmoothMs, fs);
  smDepth_.setTimeConstant(config_.paramSmoothMs, fs);
  smOtSat_.setTimeConstant(config_.paramSmoothMs, fs);

  thermalAtkAlpha_ = 1.0f - std::exp(-1.0f / std::max(config_.thermalAttackMs * 0.001f * fs, 1.0f));
  thermalRelAlpha_ = 1.0f - std::exp(-1.0f / std::max(config_.thermalReleaseMs * 0.001f * fs, 1.0f));
  excursionAlpha_ = 1.0f - std::exp(-1.0f / std::max(config_.excursionTimeMs * 0.001f * fs, 1.0f));

  const double wcFlux = std::tan(kPiD * static_cast<double>(std::min(config_.otFluxCornerHz, fs * 0.40f)) /
                                 static_cast<double>(fs));
  fluxG_ = static_cast<float>(wcFlux / (1.0 + wcFlux));

  dcR_ = std::exp(-2.0f * kPiF * std::min(config_.dcBlockerHz, fs * 0.1f) / fs);

  // v2.8 coupled electro-mechanical time constants (OT hysteresis, Back-EMF LPF, coupled sag)
  otHystAlpha_ = 1.0f - std::exp(-2.0f * kPiF * std::min(config_.otHystCornerHz, fs * 0.25f) / fs);
  bemfLpAlpha_ = 1.0f - std::exp(-2.0f * kPiF * std::min(config_.bemfLpCornerHz, fs * 0.30f) / fs);
  sagAtkAlpha_ = 1.0f - std::exp(-1.0f / std::max(config_.sagAttackMs * 0.001f * fs, 1.0f));
  sagRelAlpha_ = 1.0f - std::exp(-1.0f / std::max(config_.sagReleaseMs * 0.001f * fs, 1.0f));
}

float ReactiveLoadSimulator::flushDenormal(float v) const noexcept
{
  return (std::fabs(v) < config_.denormalFloor) ? 0.0f : v;
}

float ReactiveLoadSimulator::sanitizeSample(float x) const noexcept
{
  if (!(x >= -kSampleGuardLimit && x <= kSampleGuardLimit))
    return 0.0f;
  return flushDenormal(x);
}

float ReactiveLoadSimulator::computeZOut(float damping01) const noexcept
{
  const float d = std::clamp(damping01, 0.0f, 1.0f);
  const float ratio = config_.zOutSolidStateOhms / std::max(config_.zOutOpenLoopOhms, 0.05f);
  return config_.zOutOpenLoopOhms * std::pow(ratio, d);
}

void ReactiveLoadSimulator::updateCoefficientsFromSmoothed() noexcept
{
  const auto& preset = getPreset();
  const double fs = static_cast<double>(sampleRate_);

  // 1. Thiele-Small circuit components mapped from smoothed UI controls
  const double re0 = static_cast<double>(preset.reOhms);
  const double rEddy = static_cast<double>(preset.rEddyOhms);
  const double z0 = std::sqrt(static_cast<double>(preset.lcesHenry) /
                              std::max(static_cast<double>(preset.cmesFarad), 1.0e-9));
  const double f0 = std::clamp(static_cast<double>(smFreq_.current), 65.0,
                               std::min(140.0, fs * 0.40));

  const double peakScale = static_cast<double>(smPeak_.current) /
                           std::max(static_cast<double>(preset.defaultPeak), 0.01);
  const double rms0 = std::max(static_cast<double>(config_.minRmsOhms),
                               static_cast<double>(preset.rmsOhms) * peakScale);

  const double indScale = static_cast<double>(smInduct_.current) /
                          std::max(static_cast<double>(preset.defaultInduct), 0.01);
  const double le = std::max(0.0, static_cast<double>(preset.leHenry) * indScale);

  const double rOut = static_cast<double>(computeZOut(smDamping_.current));
  const double rOutRes = rOut + static_cast<double>(smDepth_.current) *
                                    std::max(static_cast<double>(config_.zOutOpenLoopOhms) - rOut, 0.0) *
                                    static_cast<double>(config_.depthZOutFraction);

  cachedZ0_ = static_cast<float>(z0);
  cachedRe0_ = static_cast<float>(re0);
  cachedRms0_ = static_cast<float>(rms0);
  cachedRout_ = static_cast<float>(rOut);
  cachedRoutRes_ = static_cast<float>(rOutRes);
  cachedCoilCurrentScale_ = static_cast<float>(re0 + static_cast<double>(computeZOut(preset.defaultDamping)));

  // 2. Pre-warped SVF frequency factor g at f0
  const double g = std::tan(kPiD * f0 / fs);
  svfG_ = static_cast<float>(g);

  // 3. Stage 1 OT saturation drive & exact unity small-signal slope normalization
  const float otAmount = std::clamp(smOtSat_.current, 0.0f, 1.0f);
  const float openLoopWeight = 0.25f + 0.75f * (1.0f - std::clamp(smDamping_.current, 0.0f, 1.0f));
  otDrive_ = config_.otMaxDrive * otAmount * openLoopWeight;
  if (otDrive_ > 1.0e-4f)
  {
    const float a = std::clamp(config_.otAsymmetry * otAmount * (0.30f + 0.70f * (1.0f - smDamping_.current)),
                               0.0f, 0.45f);
    otBias_ = a;
    otBiasSat_ = fastTanhC1(a);
    const float num = 27.0f - 3.0f * a * a;
    const float den = 27.0f + 9.0f * a * a;
    const float deriv = (num * num) / (den * den);
    otSlopeInv_ = 1.0f / std::max(otDrive_ * deriv, 1.0e-6f);
  }
  else
  {
    otDrive_ = 0.0f;
    otBias_ = 0.0f;
    otBiasSat_ = 0.0f;
    otSlopeInv_ = 1.0f;
  }

  // 4. Stage 3 Bilinear transform for H_voice(s) = (gamma_pres(s) * Z_voice(s)) / (Z_voice(s) + gamma_pres(s) * R_out)
  const double tauL = (rEddy > 1.0e-6) ? (le / rEddy) : 0.0;
  const double rPar = re0 + rEddy;

  const double presCtrl = static_cast<double>(std::clamp(smPresence_.current, 0.0f, 1.0f));
  double tauZ = 0.0;
  double tauP = 0.0;
  if (presCtrl > 1.0e-4 && rOut > 1.0e-4)
  {
    const double maxGamma = std::min(static_cast<double>(config_.zOutOpenLoopOhms) / std::max(rOut, 0.05),
                                     static_cast<double>(config_.maxPresenceGainRatio));
    const double presRatio = 1.0 + presCtrl * std::max(maxGamma - 1.0, 0.0);
    if (presRatio > 1.0001)
    {
      const double fPres = std::clamp(static_cast<double>(config_.presenceCornerHz), 200.0, fs * 0.42);
      tauZ = 1.0 / (2.0 * kPiD * fPres);
      tauP = tauZ / presRatio;
    }
  }

  // Continuous-time polynomials N(s) = B0 + B1*s + B2*s^2, D(s) = A0 + A1*s + A2*s^2
  const double B0 = re0;
  const double B1 = tauZ * re0 + tauL * rPar;
  const double B2 = tauZ * tauL * rPar;

  const double A0 = re0 + rOut;
  const double A1 = tauP * re0 + tauL * rPar + rOut * (tauZ + tauL);
  const double A2 = tauP * tauL * rPar + rOut * tauZ * tauL;

  double b0d = 1.0, b1d = 0.0, b2d = 0.0, a1d = 0.0, a2d = 0.0;

  if (A1 <= 1.0e-12 && A2 <= 1.0e-18)
  {
    // Pure resistive limit (Le == 0 and presence == 0)
    b0d = B0 / A0;
  }
  else
  {
    // Pre-warp at the geometric center of voice-coil & presence transitions
    double fWarp = 1200.0;
    if (tauL > 1.0e-9)
    {
      const double fz = re0 / (2.0 * kPiD * tauL * rPar);
      const double fp = (re0 + rOut) / (2.0 * kPiD * tauL * (rPar + rOut));
      fWarp = std::sqrt(std::max(fz * fp, 1.0));
      if (tauZ > 1.0e-9)
      {
        const double fPres = 1.0 / (2.0 * kPiD * tauZ);
        fWarp = std::sqrt(fWarp * fPres);
      }
    }
    else if (tauZ > 1.0e-9)
    {
      fWarp = 1.0 / (2.0 * kPiD * std::sqrt(tauZ * std::max(tauP, 1.0e-9)));
    }
    fWarp = std::clamp(fWarp, 250.0, fs * 0.40);
    const double K = (2.0 * kPiD * fWarp) / std::tan(kPiD * fWarp / fs);

    if (A2 <= 1.0e-18 && B2 <= 1.0e-18)
    {
      // Exact 1st-order bilinear transform (avoids spurious cancelling pole/zero at z = -1)
      const double a0Inv = 1.0 / (A0 + A1 * K);
      b0d = (B0 + B1 * K) * a0Inv;
      b1d = (B0 - B1 * K) * a0Inv;
      a1d = (A0 - A1 * K) * a0Inv;
    }
    else
    {
      // Exact 2nd-order bilinear transform
      const double K2 = K * K;
      const double a0Inv = 1.0 / (A0 + A1 * K + A2 * K2);
      b0d = (B0 + B1 * K + B2 * K2) * a0Inv;
      b1d = 2.0 * (B0 - B2 * K2) * a0Inv;
      b2d = (B0 - B1 * K + B2 * K2) * a0Inv;
      a1d = 2.0 * (A0 - A2 * K2) * a0Inv;
      a2d = (A0 - A1 * K + A2 * K2) * a0Inv;
    }
  }

  b0_ = static_cast<float>(b0d);
  b1_ = static_cast<float>(b1d);
  b2_ = static_cast<float>(b2d);
  a1_ = static_cast<float>(a1d);
  a2_ = static_cast<float>(a2d);

  // 5. Exact digital 0 dB gain calibration at calibrationRefHz (400 Hz)
  const double wRef = 2.0 * kPiD * std::clamp(static_cast<double>(config_.calibrationRefHz), 40.0, fs * 0.40) / fs;
  const double k0 = z0 * (1.0 / rms0 + 1.0 / (re0 + rOutRes));
  const double m10 = z0 * (1.0 / re0 - 1.0 / (re0 + rOutRes));

  const double magRes = computeSvfMagAtOmega(wRef, g, k0, m10);
  const double magVoice = computeBiquadMagAtOmega(wRef, b0d, b1d, b2d, a1d, a2d);
  normGain_ = static_cast<float>(1.0 / std::max(magRes * magVoice, 1.0e-12));

  coeffsDirty_ = false;
}

void ReactiveLoadSimulator::advanceSmoothers() noexcept
{
  smFreq_.tick();
  smPeak_.tick();
  smInduct_.tick();
  smDamping_.tick();
  smThump_.tick();
  smMix_.tick();
  smActive_.tick();
  smPresence_.tick();
  smDepth_.tick();
  smOtSat_.tick();

  const bool slewing = !smFreq_.isSettled() || !smPeak_.isSettled() || !smInduct_.isSettled() ||
                       !smDamping_.isSettled() || !smPresence_.isSettled() ||
                       !smDepth_.isSettled() || !smOtSat_.isSettled();

  if (coeffsDirty_ || (slewing && (coeffDecimCounter_ & kSlewCoeffUpdateMask) == 0u))
    updateCoefficientsFromSmoothed();
  ++coeffDecimCounter_;
}

float ReactiveLoadSimulator::processChannelSample(float rawX, int chIndex) noexcept
{
  const float dry = sanitizeSample(rawX);
  const float effectiveMix = smMix_.current * smActive_.current;
  if ((targetParams_.bypass && smActive_.current <= 1.0e-6f) || effectiveMix <= 1.0e-7f)
    return dry;

  ChannelState& ch = channels_[static_cast<std::uint32_t>(chIndex)];
  const float sagNorm = std::min(ch.sagCoupledEnv, 1.0f);

  // --- Stage 1: 1/f-weighted Output Transformer core soft saturation (slope-normalized for 0 dB unity) ---
  const float vFlux = fluxG_ * (dry - ch.fluxLpState);
  const float xFlux = ch.fluxLpState + vFlux;
  ch.fluxLpState = flushDenormal(xFlux + vFlux);

  float xOt = dry;
  if (otDrive_ > 0.0f)
  {
    const float sagScale = 1.0f + 0.15f * sagNorm;
    const float otDriveEff = otDrive_ * sagScale;
    const float hyst = config_.otHysteresis * ch.otHystState;
    const float hDrive = otDriveEff * (xFlux + hyst);
    // Divide by sagScale so small-signal unity slope is preserved even under heavy sag (zero bass boom!)
    const float yFlux = (fastTanhC1(hDrive + otBias_) - otBiasSat_) * (otSlopeInv_ / sagScale) - hyst;
    ch.otHystState = flushDenormal(ch.otHystState + otHystAlpha_ * (yFlux - ch.otHystState));
    const float deltaNl = yFlux - xFlux;
    const float deltaDcFree = deltaNl - ch.dcX1 + dcR_ * ch.dcY1;
    ch.dcX1 = deltaNl;
    ch.dcY1 = flushDenormal(deltaDcFree);
    xOt = dry + ch.dcY1;
  }

  // Keep full-band signal phase-pure (no comb-filtering subtraction); Back-EMF couples via sag/damping envelopes
  const float xCoupled = xOt;

  // --- Stage 2: Dynamically modulated mechanical resonance tank Z_res(s) via TPT ZDF-SVF ---
  const float envThermal = std::sqrt(std::max(ch.envThermalSq, 0.0f));
  const float envExcursion = std::sqrt(std::max(ch.envExcursionSq, 0.0f));

  const float reEff = cachedRe0_ * (1.0f + config_.maxThermalReRise * std::min(envThermal, 1.0f));
  const float dropRatio = config_.maxExcursionRmsDrop / std::max(1.0f - config_.maxExcursionRmsDrop, 0.05f);
  const float rmsEff = cachedRms0_ / (1.0f + dropRatio * smThump_.current * std::min(envExcursion, 1.0f));
  ch.lastReEff = reEff;
  ch.lastRmsEff = rmsEff;

  // Coupled power-supply sag relaxes effective damping factor (speaker blooms on attack, then tightens)
  const float rOutEff = cachedRoutRes_ * (1.0f + config_.sagDampingCoupling * sagNorm);
  const float denomR = reEff + rOutEff;
  const float invDenomR = 1.0f / denomR;
  const float k = cachedZ0_ * (1.0f / rmsEff + invDenomR);
  const float m1 = cachedZ0_ * (1.0f / reEff - invDenomR);

  // Dynamic suspension stiffening Kms(x) -> upward resonant frequency f0 shift on heavy cone excursion
  const float f0Shift = 1.0f + config_.maxExcursionF0Shift * smThump_.current * std::min(envExcursion, 1.0f);
  ch.lastF0ShiftRatio = f0Shift;
  const float g = std::clamp(svfG_ * f0Shift, 1.0e-4f, 0.85f);
  const float a1 = 1.0f / (1.0f + g * (g + k));
  const float a2 = g * a1;
  const float a3 = g * a2;

  const float v3 = xCoupled - ch.svfIc2;
  const float v1 = a1 * ch.svfIc1 + a2 * v3;
  const float v2 = ch.svfIc2 + a2 * ch.svfIc1 + a3 * v3;
  ch.svfIc1 = flushDenormal(2.0f * v1 - ch.svfIc1);
  ch.svfIc2 = flushDenormal(2.0f * v2 - ch.svfIc2);

  // Asymmetric BL(x) elastic cone excursion compression using SVF displacement state v2
  const float v1Eff = v1 / (1.0f + config_.coneBlNonlinearity * smThump_.current * v2 * v2);
  const float yRes = xCoupled + m1 * v1Eff;

  // Update cabinet coil current, cone excursion, Back-EMF & coupled power-supply sag states
  const float vRes = (cachedZ0_ * invDenomR) * v1Eff;
  const float iCab = (xCoupled - vRes) * invDenomR;
  const float iScaled = iCab * cachedCoilCurrentScale_;
  const float iSq = iScaled * iScaled;
  const float excDrive = config_.excursionVelocityScale * vRes;
  const float excSq = iSq + excDrive * excDrive;

  const float thAlpha = (iSq > ch.envThermalSq) ? thermalAtkAlpha_ : thermalRelAlpha_;
  ch.envThermalSq = flushDenormal(ch.envThermalSq + thAlpha * (iSq - ch.envThermalSq));
  ch.envExcursionSq = flushDenormal(ch.envExcursionSq + excursionAlpha_ * (excSq - ch.envExcursionSq));

  ch.backEmfState = flushDenormal(ch.backEmfState + bemfLpAlpha_ * (fastTanhC1(vRes) - ch.backEmfState));
  const float sagTarget = std::min(std::sqrt(std::max(iSq + 0.5f * excDrive * excDrive, 0.0f)), 1.5f);
  const float sagAlpha = (sagTarget > ch.sagCoupledEnv) ? sagAtkAlpha_ : sagRelAlpha_;
  ch.sagCoupledEnv = flushDenormal(ch.sagCoupledEnv + sagAlpha * (sagTarget - ch.sagCoupledEnv));

  // Thermal DC compression factor (0 dB when cold, gentle ~0.5-1.1 dB drop when coil heats)
  const float thermalGain = (cachedRe0_ + rOutEff) * invDenomR;

  // --- Stage 3: Voice-coil inductance & NFB presence via TDF-II Biquad ---
  const float yVoice = b0_ * yRes + ch.bqZ1;
  ch.bqZ1 = flushDenormal(b1_ * yRes - a1_ * yVoice + ch.bqZ2);
  ch.bqZ2 = flushDenormal(b2_ * yRes - a2_ * yVoice);

  // --- Stage 4: 400 Hz 0 dB calibration + click-free wet/dry mix ---
  const float wet = yVoice * normGain_ * thermalGain;
  return dry + effectiveMix * (wet - dry);
}

float ReactiveLoadSimulator::processSample(float x, int channel) noexcept
{
  advanceSmoothers();
  const int chIndex = (channel == 1) ? 1 : 0;
  return processChannelSample(x, chIndex);
}

void ReactiveLoadSimulator::processBlock(float* buffer, int numSamples) noexcept
{
  if (!buffer || numSamples <= 0)
    return;

  for (int i = 0; i < numSamples; ++i)
  {
    advanceSmoothers();
    buffer[i] = processChannelSample(buffer[i], 0);
  }
}

void ReactiveLoadSimulator::processBlockStereo(float* left, float* right, int numSamples) noexcept
{
  if (numSamples <= 0)
    return;
  if (!left && !right)
    return;
  if (!right)
  {
    processBlock(left, numSamples);
    return;
  }
  if (!left)
  {
    for (int i = 0; i < numSamples; ++i)
    {
      advanceSmoothers();
      right[i] = processChannelSample(right[i], 1);
    }
    return;
  }

  for (int i = 0; i < numSamples; ++i)
  {
    advanceSmoothers();
    left[i] = processChannelSample(left[i], 0);
    right[i] = processChannelSample(right[i], 1);
  }
}

float ReactiveLoadSimulator::getLastReEffective(int channel) const noexcept
{
  const int chIndex = (channel == 1) ? 1 : 0;
  return channels_[static_cast<std::uint32_t>(chIndex)].lastReEff;
}

float ReactiveLoadSimulator::getLastRmsEffective(int channel) const noexcept
{
  const int chIndex = (channel == 1) ? 1 : 0;
  return channels_[static_cast<std::uint32_t>(chIndex)].lastRmsEff;
}

float ReactiveLoadSimulator::getLastF0ShiftRatio(int channel) const noexcept
{
  const int chIndex = (channel == 1) ? 1 : 0;
  return channels_[static_cast<std::uint32_t>(chIndex)].lastF0ShiftRatio;
}

} // namespace dsp
