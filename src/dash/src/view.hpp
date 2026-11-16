#pragma once

#include <cstdint>

// What the screen shows, computed from the store: values in display units
// and bar fractions, each with its validity. The renderer draws only this;
// it never reads the store or knows signal formulas.
namespace view {

struct Number {
  bool valid = false;  // false: show "--" (never read, stale, or error)
  float value = 0;
};

enum class Link : uint8_t {
  kOk,       // fast signals are current
  kNoData,   // nothing current (car off, modules silent)
  kBusError, // the controller cannot send
};

enum Wheel : uint8_t { kFl, kFr, kRl, kRr, kWheelCount };

// Power direction of a motor-generator: from the battery (motoring) or to
// it (generating: regen braking for MG2/MGR, engine-driven for MG1).
enum class Flow : uint8_t { kNone, kConsuming, kGenerating };

struct Motor {
  Number rpm;
  Number nm;
  float full_nm;   // torque half's end
  float full_rpm;  // RPM half's end
  Flow flow = Flow::kNone;  // kNone below kFlowMinKw or without both values
};

struct Model {
  Link link = Link::kNoData;
  Number rpm;
  Number oil_kpa;
  int8_t injection = -1;  // -1 unknown, 0 port, 1 direct, 2 either, 3 off
  // Bars as fractions 0..1 of their length (steering -1..1).
  Number brake_regen;     // what the car does: regen part
  Number brake_friction;  // friction part, stacked above regen
  Number brake_pedal;     // the driver's pedal (tick)
  Number accel_force;
  Number accel_pedal;
  Number steering;  // -1 full left .. 1 full right
  Motor motors[3];  // MG1, MG2, rear
  Number wheel_friction[kWheelCount];  // 0..1 of full scale
  Number wheel_regen[kWheelCount];     // the axle's regen, 0..1 of kRegenFullNm
  bool abs[kWheelCount] = {};
  bool vsc[kWheelCount] = {};
  Number tire_psi[kWheelCount];
  Number rheostat;  // meter dimmer knob, 0..1
};

Model build(uint32_t now_ms);

// Scales. Measured in the stationary test (2026-11-08) unless marked as a
// placeholder, which the drive is to replace.
constexpr float kRpmFull = 6000;
constexpr float kRedZoneRpm = 5700;
constexpr float kBrakePedalFullMm = 58;     // pedal floored
constexpr float kFrictionFullMpa = 9;       // pedal floored at a stop: ~8.8 MPa
constexpr float kRegenFullNm = 200;         // placeholder: front + rear execution torque
constexpr float kDrivingForceFullKn = 6;    // placeholder
constexpr float kSteeringFullDeg = 500;     // lock to lock +/-500 deg
constexpr float kMg1FullNm = 100;           // placeholder
constexpr float kMg2FullNm = 202;           // published rating
constexpr float kRearFullNm = 121;          // published rating
constexpr float kMotorFullRpm = 15000;      // placeholder, all three
// Below this power a motor counts as neither consuming nor generating.
constexpr float kFlowMinKw = 0.5f;
// Brake icon colours: friction above this pressure, regen above this torque.
constexpr float kFrictionOnMpa = 0.3f;
constexpr float kRegenOnNm = 5;
// TPMS: psi = raw / 4 - 7 (1.72 kPa per count). Matches the car's own
// cluster readings (whole psi, fraction dropped) at 9 of 10 points from
// 156 to 184 raw, 2026-11-15, and a published formula (raw * 0.0172 - 0.4829
// bar). A hand gauge read 5-20 kPa lower. Position codes: 1 FL and 2 FR
// confirmed by topping up each tyre; 3 RL and 4 RR likely (both rears
// reported at the same moment).
constexpr float kTirePsiPerCount = 0.25f;
constexpr float kTirePsiOffset = -7.0f;

}  // namespace view
