#ifndef REACTIVE_LOAD_SIMULATOR_H
#define REACTIVE_LOAD_SIMULATOR_H

#include <array>
#include <cstdint>

namespace dsp
{

enum class CabinetPresetId : std::uint8_t
{
  Cab4x12ClosedV30 = 0,
  Cab4x12Greenback = 1,
  Cab2x12OpenBackCombo = 2,
  Cab1x12ThielePorted = 3,
  Count = 4
};

/**
 * Thiele-Small complex cabinet impedance parameters for Z_cab(s) = Z_voice(s) + Z_res(s).
 *
 * Physical note: Real 12" Celestion guitar drivers have moving mass Mms ~ 35 g and
 * force factor Bl ~ 13 T*m, giving electrical motional capacitance Cmes = Mms/Bl^2 ~ 180-265 uF
 * and suspension compliance inductance Lces = 1/((2*pi*f0)^2 * Cmes) ~ 10-16 mH so that
 * f0 = 1/(2*pi*sqrt(Lces*Cmes)) lands accurately in the 78-102 Hz guitar cab resonance range
 * and forms the characteristic impedance dip near 300-400 Hz.
 */
struct CabinetPreset
{
  const char* name;
  float reOhms;       // Voice-coil DC resistance Re (Ohm)
  float leHenry;      // Voice-coil inductance Le (H)
  float rEddyOhms;    // Eddy-current damping resistor in parallel with Le (Ohm)
  float rmsOhms;      // Mechanical damping reflected at f0 (Ohm)
  float lcesHenry;    // Motional compliance inductance Lces (H)
  float cmesFarad;    // Motional mass capacitance Cmes (F)
  float nominalF0Hz;  // Nominal fundamental cone+enclosure resonance f0 (Hz)
  float defaultPeak;  // Default cab_resonance_peak (0..1) corresponding to rmsOhms
  float defaultInduct;// Default voice_coil_inductance (0..1) corresponding to leHenry
  float defaultDamping;// Default poweramp_damping (0..1)
};

inline constexpr std::array<CabinetPreset, static_cast<std::uint32_t>(CabinetPresetId::Count)> kCabinetPresets = {{
    {"4x12 Closed V30", 6.2f, 0.00085f, 32.0f, 42.0f, 0.0133655f, 0.000210f, 95.0f, 0.65f, 0.50f, 0.40f},
    {"4x12 Greenback", 6.4f, 0.00095f, 29.0f, 35.0f, 0.0108178f, 0.000225f, 102.0f, 0.65f, 0.50f, 0.40f},
    {"2x12 Open Back Combo", 6.3f, 0.00075f, 34.0f, 32.0f, 0.0150692f, 0.000250f, 82.0f, 0.65f, 0.50f, 0.40f},
    {"1x12 Thiele Ported", 5.8f, 0.00082f, 36.0f, 38.0f, 0.0157099f, 0.000265f, 78.0f, 0.65f, 0.50f, 0.40f},
}};

/**
 * Real-time DSP simulator modeling the nonlinear, frequency-dependent electrical interaction
 * between a tube/solid-state power amplifier stage (Z_out + NFB + OT saturation) and a complex
 * reactive speaker cabinet impedance Z_cab(s), calibrated to exact 0 dB at 400 Hz.
 */
class ReactiveLoadSimulator
{
public:
  static constexpr int kMaxChannels = 2;

  struct Params
  {
    bool auto_calibrate = true;
    float cab_resonance_freq = 95.0f;   // 65..140 Hz
    float cab_resonance_peak = 0.65f;   // 0..1
    float voice_coil_inductance = 0.50f;// 0..1
    float poweramp_damping = 0.40f;     // 0..1 (0 = open-loop Class A, 1 = solid-state)
    float speaker_thump_dyn = 0.35f;    // 0..1 dynamic suspension & thermal compression
    float mix = 1.0f;                   // 0..1 wet/dry crossfade
    bool bypass = false;

    // Optional frequency-dependent NFB and output transformer controls
    float nfb_presence = 0.0f;          // 0..1 reduces NFB above presenceCornerHz
    float nfb_depth = 0.0f;             // 0..1 reduces NFB at cab_resonance_freq
    float transformer_sat = 0.35f;      // 0..1 1/f-weighted OT core soft saturation
  };

  struct PhysicalConfig
  {
    float calibrationRefHz = 400.0f;
    float zOutOpenLoopOhms = 24.0f;     // Effective Z_out when poweramp_damping = 0.0
    float zOutSolidStateOhms = 0.25f;   // Effective Z_out when poweramp_damping = 1.0
    float paramSmoothMs = 5.0f;         // 5 ms control/bypass smoother time constant
    float excursionTimeMs = 15.0f;      // Fast suspension excursion RMS time constant
    float thermalAttackMs = 350.0f;     // Voice-coil thermal heating attack
    float thermalReleaseMs = 800.0f;    // Voice-coil cooling release
    float maxThermalReRise = 0.15f;     // Up to +15% Re rise at sustained peak current
    float maxExcursionRmsDrop = 0.45f;  // Up to -45% Rms drop at peak cone excursion
    float otFluxCornerHz = 110.0f;      // 1/f magnetic flux weighting corner
    float otAsymmetry = 0.16f;          // Subtle push-pull OT asymmetry
    float otMaxDrive = 1.35f;           // Maximum OT flux saturator drive
    float presenceCornerHz = 2500.0f;   // Presence NFB roll-off corner frequency
    float maxPresenceGainRatio = 3.0f;  // Max NFB impedance/gain ratio at Presence corner
    float depthZOutFraction = 0.65f;    // Fraction of open-loop Z_out headroom added by Depth at f0
    float excursionVelocityScale = 1.6f;// Weights cone velocity V_res relative to coil current for thump
    float dcBlockerHz = 12.0f;          // OT asymmetric nonlinear DC blocker cutoff
    float minRmsOhms = 0.05f;           // Floor preventing singular Q when peak -> 0
    float denormalFloor = 1e-18f;       // Explicit subnormal flush threshold

    // v2.8 Coupled electro-mechanical physics fields
    float maxExcursionF0Shift = 0.18f;   // Dynamic suspension stiffening Kms(x) -> up to +18% f0 lift on heavy excursion
    float backEmfCoupling = 0.16f;       // Bidirectional Back-EMF -> NFB pushback gain (clamped <= 0.22 for strict passivity)
    float otHysteresis = 0.14f;          // OT core B-H magnetic lag feedback (clamped <= 0.25)
    float sagDampingCoupling = 0.22f;    // Power supply sag -> dynamic Rout increase (damping relaxation on heavy attack)
    float coneBlNonlinearity = 0.18f;    // Asymmetric BL(x) cone displacement elastic compression
    float otHystCornerHz = 180.0f;       // OT core magnetic relaxation frequency
    float bemfLpCornerHz = 600.0f;       // Back-EMF mechanical bandwidth limit
    float sagAttackMs = 8.0f;            // Coupled power-supply sag attack time
    float sagReleaseMs = 120.0f;         // Coupled power-supply sag recovery time
  };

  ReactiveLoadSimulator() noexcept;

  void prepare(float sampleRate) noexcept;
  void reset() noexcept;

  void setPreset(CabinetPresetId presetId, bool applyPresetDefaults = true) noexcept;
  CabinetPresetId getPresetId() const noexcept { return presetId_; }
  const CabinetPreset& getPreset() const noexcept;

  void setParams(const Params& params) noexcept;
  const Params& getParams() const noexcept { return targetParams_; }

  void setAutoCalibrate(bool enabled) noexcept { targetParams_.auto_calibrate = enabled; }
  void setCabResonanceFreq(float hz) noexcept;
  void setCabResonancePeak(float peak01) noexcept;
  void setVoiceCoilInductance(float induct01) noexcept;
  void setPowerampDamping(float damping01) noexcept;
  void setSpeakerThumpDyn(float thump01) noexcept;
  void setMix(float mix01) noexcept;
  void setBypass(bool bypass) noexcept;
  void setNfbPresence(float presence01) noexcept;
  void setNfbDepth(float depth01) noexcept;
  void setTransformerSat(float sat01) noexcept;

  void setPhysicalConfig(const PhysicalConfig& config) noexcept;
  const PhysicalConfig& getPhysicalConfig() const noexcept { return config_; }

  /// Immediately snaps all smoothed parameters and refreshes DSP coefficients (for init/offline use).
  void snapParameters() noexcept;

  /// Real-time audio-thread processing (zero allocations, zero exceptions, zero locks).
  float processSample(float x, int channel = 0) noexcept;
  void processBlock(float* buffer, int numSamples) noexcept;
  void processBlockStereo(float* left, float* right, int numSamples) noexcept;

  /// Diagnostic readouts for telemetry and verification.
  float getCalibrationGain() const noexcept { return normGain_; }
  float getLastReEffective(int channel = 0) const noexcept;
  float getLastRmsEffective(int channel = 0) const noexcept;
  float getLastF0ShiftRatio(int channel = 0) const noexcept;

private:
  struct Smoother
  {
    float current = 0.0f;
    float target = 0.0f;
    float alpha = 1.0f;

    void setTimeConstant(float ms, float fs) noexcept;
    void snap(float value) noexcept;
    void setTarget(float value) noexcept { target = value; }
    bool isSettled() const noexcept;
    float tick() noexcept;
  };

  struct ChannelState
  {
    // Stage 1: 1/f OT flux saturator + DC blocker on nonlinear delta
    float fluxLpState = 0.0f;
    float dcX1 = 0.0f;
    float dcY1 = 0.0f;

    // Stage 2: TPT ZDF-SVF integrators for dynamic Z_res(s)
    float svfIc1 = 0.0f;
    float svfIc2 = 0.0f;

    // Stage 3: TDF-II Biquad states for static inductive/NFB branch H_voice(s)
    float bqZ1 = 0.0f;
    float bqZ2 = 0.0f;

    // Nonlinear thermal + excursion RMS-squared envelopes
    float envThermalSq = 0.0f;
    float envExcursionSq = 0.0f;
    float lastReEff = 6.2f;
    float lastRmsEff = 42.0f;

    // v2.8 Coupled electro-mechanical state variables
    float otHystState = 0.0f;
    float backEmfState = 0.0f;
    float sagCoupledEnv = 0.0f;
    float lastF0ShiftRatio = 1.0f;

    void reset(float nominalRe, float nominalRms) noexcept;
  };

  void updateTimeConstants() noexcept;
  void updateCoefficientsFromSmoothed() noexcept;
  float flushDenormal(float v) const noexcept;
  float sanitizeSample(float x) const noexcept;
  float computeZOut(float damping01) const noexcept;
  void advanceSmoothers() noexcept;
  float processChannelSample(float x, int chIndex) noexcept;

  CabinetPresetId presetId_ = CabinetPresetId::Cab4x12ClosedV30;
  Params targetParams_{};
  PhysicalConfig config_{};
  float sampleRate_ = 48000.0f;
  bool prepared_ = false;

  // Parameter smoothers (5 ms one-pole)
  Smoother smFreq_{};
  Smoother smPeak_{};
  Smoother smInduct_{};
  Smoother smDamping_{};
  Smoother smThump_{};
  Smoother smMix_{};
  Smoother smActive_{};
  Smoother smPresence_{};
  Smoother smDepth_{};
  Smoother smOtSat_{};

  // Cached circuit and filter coefficients
  float cachedZ0_ = 7.9778f;
  float cachedRe0_ = 6.2f;
  float cachedRms0_ = 42.0f;
  float cachedRout_ = 3.77f;
  float cachedRoutRes_ = 3.77f;
  float cachedCoilCurrentScale_ = 9.97f;
  float svfG_ = 0.006217f;
  float normGain_ = 1.0f;

  // Stage 1 OT saturation coefficients
  float fluxG_ = 0.007f;
  float dcR_ = 0.998f;
  float otDrive_ = 0.0f;
  float otBias_ = 0.0f;
  float otBiasSat_ = 0.0f;
  float otSlopeInv_ = 1.0f;

  // Stage 3 TDF-II Biquad coefficients for H_voice(z)
  float b0_ = 1.0f;
  float b1_ = 0.0f;
  float b2_ = 0.0f;
  float a1_ = 0.0f;
  float a2_ = 0.0f;

  // Envelope filter coefficients
  float thermalAtkAlpha_ = 0.0001f;
  float thermalRelAlpha_ = 0.00005f;
  float excursionAlpha_ = 0.0014f;

  // v2.8 Coupled electro-mechanical cached coefficients
  float otHystAlpha_ = 0.02f;
  float bemfLpAlpha_ = 0.07f;
  float sagAtkAlpha_ = 0.002f;
  float sagRelAlpha_ = 0.0002f;

  std::uint32_t coeffDecimCounter_ = 0u;
  bool coeffsDirty_ = true;

  std::array<ChannelState, kMaxChannels> channels_{};
};

} // namespace dsp

#endif // REACTIVE_LOAD_SIMULATOR_H
