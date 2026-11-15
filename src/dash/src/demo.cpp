#include "demo.hpp"

#include <cmath>

#include "profile.generated.hpp"
#include "store.hpp"
#include "view.hpp"

namespace demo {
namespace {

// The preview's scenarios. Bars in percent of their length, as drawn there.
struct Scenario {
  const char* name;
  float rpm;
  int injection;  // 0 port, 1 direct
  float oil_kpa;
  float regen_pct, friction_pct, brake_pedal_pct, force_pct, accel_pedal_pct, steer_pct;
  float mg1[2], mg2[2], rear[2];  // rpm, Nm
  float wheel_mpa[4];             // FL FR RL RR
  uint8_t abs_mask, vsc_mask;     // bit 0 FL, 1 FR, 2 RL, 3 RR
};

constexpr Scenario kScenarios[] = {
    {"Accelerating", 2450, 1, 310, 0, 0, 0, 45, 42, -8, {-2100, -38}, {4200, 118}, {4300, 35}, {0, 0, 0, 0}, 0, 0},
    {"Radar cruise", 1800, 0, 260, 0, 0, 0, 22, 0, 1, {-1500, -20}, {5200, 60}, {5300, 0}, {0, 0, 0, 0}, 0, 0},
    {"Regen braking", 0, 1, 0, 26, 0, 24, 0, 0, 2, {0, 0}, {3800, -95}, {3900, -40}, {0, 0, 0, 0}, 0, 0},
    {"Blended stop", 0, 1, 0, 8, 22, 30, 0, 0, 0, {0, 0}, {600, -30}, {620, -10}, {2.4f, 2.4f, 1.6f, 1.6f}, 0, 0},
    {"Hard braking", 1150, 0, 180, 15, 70, 82, 0, 0, 12, {-800, -10}, {2100, -30}, {2150, -12}, {7.5f, 6.0f, 4.0f, 3.2f}, 0x0B, 0x04},
    {"Hold at engine start", 1000, 0, 150, 0, 25, 0, 0, 0, 0, {-1300, -45}, {0, 0}, {0, 0}, {2.3f, 2.3f, 2.3f, 2.3f}, 0, 0},
};
constexpr size_t kScenarioCount = sizeof(kScenarios) / sizeof(kScenarios[0]);
// After the scenarios: a sweep that moves every value, to load the renderer.
constexpr size_t kCount = kScenarioCount + 1;

void set(profile::SignalId id, float value, uint32_t now) {
  store::Sample sample;
  sample.value = value;
  sample.raw = value < 0 ? 0 : static_cast<uint32_t>(value);
  sample.time_ms = now;
  sample.quality = store::Quality::kValid;
  store::put(id, sample);
}

void write(const Scenario& s, uint32_t now) {
  set(profile::kEngineRpm, s.rpm, now);
  set(profile::kInjectionMode, s.injection, now);
  set(profile::kOilPressureKpa, s.oil_kpa, now);
  const float regen_nm = s.regen_pct / 100 * view::kRegenFullNm;
  set(profile::kRegenFrontNm, -0.7f * regen_nm, now);
  set(profile::kRegenRearNm, -0.3f * regen_nm, now);
  set(profile::kRegenFrontRequestNm, -0.7f * regen_nm, now);
  set(profile::kRegenRearRequestNm, -0.3f * regen_nm, now);
  set(profile::kMasterCylinderMpa, s.friction_pct / 100 * view::kFrictionFullMpa, now);
  set(profile::kBrakePedalMm, s.brake_pedal_pct / 100 * view::kBrakePedalFullMm, now);
  set(profile::kDrivingForceKn, s.force_pct / 100 * view::kDrivingForceFullKn, now);
  set(profile::kAcceleratorPct, s.accel_pedal_pct, now);
  // The car reports left as positive; the preview's percentages are right-positive.
  set(profile::kSteeringDeg, -s.steer_pct / 100 * view::kSteeringFullDeg, now);
  set(profile::kMg1Rpm, s.mg1[0], now);
  set(profile::kMg1Nm, s.mg1[1], now);
  set(profile::kMg2Rpm, s.mg2[0], now);
  set(profile::kMg2Nm, s.mg2[1], now);
  set(profile::kRearMotorRpm, s.rear[0], now);
  set(profile::kRearMotorNm, s.rear[1], now);
  set(profile::kWheelFlMpa, s.wheel_mpa[0], now);
  set(profile::kWheelFrMpa, s.wheel_mpa[1], now);
  set(profile::kWheelRlMpa, s.wheel_mpa[2], now);
  set(profile::kWheelRrMpa, s.wheel_mpa[3], now);
  set(profile::kRheostatPct, 100, now);
  constexpr profile::SignalId kAbs[] = {profile::kAbsFlActive, profile::kAbsFrActive,
                                        profile::kAbsRlActive, profile::kAbsRrActive};
  constexpr profile::SignalId kVsc[] = {profile::kVscFlActive, profile::kVscFrActive,
                                        profile::kVscRlActive, profile::kVscRrActive};
  for (int w = 0; w < 4; ++w) {
    set(kAbs[w], (s.abs_mask >> w) & 1, now);
    set(kVsc[w], (s.vsc_mask >> w) & 1, now);
  }
  set(profile::kTrcActive, 0, now);
  // Tires: slots 1-4 report positions 3 4 1 2 (RL RR FL FR), as on the car.
  constexpr float kPsi[] = {34.1f, 34.5f, 34.8f, 35.0f};  // RL RR FL FR
  constexpr profile::SignalId kPressure[] = {profile::kTire1Pressure, profile::kTire2Pressure,
                                             profile::kTire3Pressure, profile::kTire4Pressure};
  constexpr profile::SignalId kPosition[] = {profile::kTire1Position, profile::kTire2Position,
                                             profile::kTire3Position, profile::kTire4Position};
  constexpr float kCodes[] = {3, 4, 1, 2};
  for (int slot = 0; slot < 4; ++slot) {
    set(kPressure[slot], (kPsi[slot] - view::kTirePsiOffset) / view::kTirePsiPerCount, now);
    set(kPosition[slot], kCodes[slot], now);
  }
}

}  // namespace

size_t count() { return kCount; }

const char* name(size_t index) {
  return index < kScenarioCount ? kScenarios[index].name : "Sweep";
}

void apply(size_t index, uint32_t now) {
  if (index < kScenarioCount) {
    write(kScenarios[index], now);
  } else {
    // Every value moving at its own rate.
    const float t = now / 1000.0f;
    const float a = 0.5f + 0.5f * std::sin(t * 1.3f);
    const float b = 0.5f + 0.5f * std::sin(t * 0.9f + 1);
    const float c = std::sin(t * 0.7f);
    // RPM rests at 0 for part of each cycle, so OFF shows; the injection
    // mode steps through port, direct, either every 2 s.
    const float rpm = a < 0.15f ? 0 : 6000 * (a - 0.15f) / 0.85f;
    const int injection = static_cast<int>(t / 2) % 3;
    // ABS and VSC flags walk round the wheels.
    const int step = static_cast<int>(t * 2) % 8;
    const uint8_t abs_mask = step < 4 ? (1 << step) : 0;
    const uint8_t vsc_mask = step >= 4 ? (1 << (step - 4)) : 0;
    Scenario s = {"Sweep", rpm, injection, 400 * a, 30 * b, 60 * (1 - b), 90 * b, 100 * a, 100 * a,
                  100 * c, {-6000 * c, -90 * c}, {9000 * b, 202 * c}, {9000 * a, -121 * c},
                  {10 * b, 9 * b, 6 * a, 5 * a}, abs_mask, vsc_mask};
    write(s, now);
  }
  store::Health health = store::health();
  health.bus_ok = true;
  store::putHealth(health);
}

}  // namespace demo
