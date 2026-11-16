#include "view.hpp"

#include <cmath>

#include "profile.generated.hpp"
#include "store.hpp"

namespace view {
namespace {

using profile::SignalId;

float clamp(float value, float low, float high) {
  return value < low ? low : (value > high ? high : value);
}

Number number(SignalId id, uint32_t now) {
  const store::Sample sample = store::get(id);
  Number result;
  result.valid = store::shown(sample, id, now) == store::Shown::kValid;
  result.value = sample.value;
  return result;
}

// value / full, clamped to 0..1 (or -1..1 when signed).
Number fraction(Number in, float full, bool is_signed = false) {
  in.value = clamp(in.value / full, is_signed ? -1.0f : 0.0f, 1.0f);
  return in;
}

Number both(Number a, Number b, float value) {
  Number result;
  result.valid = a.valid && b.valid;
  result.value = value;
  return result;
}

}  // namespace

Model build(uint32_t now) {
  Model m;
  m.rpm = number(profile::kEngineRpm, now);

  const store::Health health = store::health();
  bool any_fast = false;
  for (size_t s = 0; s < profile::kSignalCount; ++s) {
    const profile::Signal& signal = profile::kSignals[s];
    if (profile::kReads[signal.read].group != profile::Group::kFast) continue;
    const auto id = static_cast<SignalId>(s);
    if (store::shown(store::get(id), id, now) == store::Shown::kValid) {
      any_fast = true;
      break;
    }
  }
  m.link = !health.bus_ok && health.reads_ok + health.reads_failed > 0
               ? Link::kBusError
               : (any_fast ? Link::kOk : Link::kNoData);

  m.oil_kpa = number(profile::kOilPressureKpa, now);
  const Number injection = number(profile::kInjectionMode, now);
  if (m.rpm.valid && m.rpm.value < 1) {
    m.injection = 3;  // engine stopped: the mode reads Direct, show OFF
  } else if (injection.valid && injection.value >= 0 && injection.value <= 2) {
    m.injection = static_cast<int8_t>(injection.value);
  }

  // Brake bar: regen from the motors' execution torque, friction from the
  // master cylinder pressure, stacked; the tick is the pedal stroke.
  const Number regen_front = number(profile::kRegenFrontNm, now);
  const Number regen_rear = number(profile::kRegenRearNm, now);
  const float regen_nm = std::fabs(regen_front.value) + std::fabs(regen_rear.value);
  m.brake_regen = fraction(both(regen_front, regen_rear, regen_nm), kRegenFullNm);
  m.brake_friction = fraction(number(profile::kMasterCylinderMpa, now), kFrictionFullMpa);
  m.brake_pedal = fraction(number(profile::kBrakePedalMm, now), kBrakePedalFullMm);
  m.accel_force = fraction(number(profile::kDrivingForceKn, now), kDrivingForceFullKn);
  m.accel_pedal = fraction(number(profile::kAcceleratorPct, now), 100);
  // The steering angle is positive to the left (user, 2026-11-15); the bar
  // fills right for a right turn.
  Number steering = number(profile::kSteeringDeg, now);
  steering.value = -steering.value;
  m.steering = fraction(steering, kSteeringFullDeg, true);

  m.motors[0] = {number(profile::kMg1Rpm, now), number(profile::kMg1Nm, now), kMg1FullNm,
                 kMotorFullRpm};
  m.motors[1] = {number(profile::kMg2Rpm, now), number(profile::kMg2Nm, now), kMg2FullNm,
                 kMotorFullRpm};
  m.motors[2] = {number(profile::kRearMotorRpm, now), number(profile::kRearMotorNm, now),
                 kRearFullNm, kMotorFullRpm};
  // Power = torque x angular speed. Same signs: the motor drives (takes
  // battery power); opposite signs: it generates.
  for (Motor& motor : m.motors) {
    if (!motor.rpm.valid || !motor.nm.valid) continue;
    const float kw = motor.nm.value * motor.rpm.value * (2 * 3.14159265f / 60) / 1000;
    if (std::fabs(kw) >= kFlowMinKw) motor.flow = kw > 0 ? Flow::kConsuming : Flow::kGenerating;
  }

  // Regen acts per axle: the front motor on the front wheels, the rear
  // motor on the rear ones.
  const Number front_regen = fraction(
      Number{regen_front.valid, std::fabs(regen_front.value)}, kRegenFullNm);
  const Number rear_regen = fraction(
      Number{regen_rear.valid, std::fabs(regen_rear.value)}, kRegenFullNm);
  m.wheel_regen[kFl] = m.wheel_regen[kFr] = front_regen;
  m.wheel_regen[kRl] = m.wheel_regen[kRr] = rear_regen;
  m.wheel_friction[kFl] = fraction(number(profile::kWheelFlMpa, now), kFrictionFullMpa);
  m.wheel_friction[kFr] = fraction(number(profile::kWheelFrMpa, now), kFrictionFullMpa);
  m.wheel_friction[kRl] = fraction(number(profile::kWheelRlMpa, now), kFrictionFullMpa);
  m.wheel_friction[kRr] = fraction(number(profile::kWheelRrMpa, now), kFrictionFullMpa);

  // Per-wheel VSC and ABS control (unverified: confirm in a safe place).
  // A flag that is not current reads as off.
  const auto on = [&](SignalId id) {
    const Number flag = number(id, now);
    return flag.valid && flag.value >= 1;
  };
  m.vsc[kFl] = on(profile::kVscFlActive);
  m.vsc[kFr] = on(profile::kVscFrActive);
  m.vsc[kRl] = on(profile::kVscRlActive);
  m.vsc[kRr] = on(profile::kVscRrActive);
  m.abs[kFl] = on(profile::kAbsFlActive);
  m.abs[kFr] = on(profile::kAbsFrActive);
  m.abs[kRl] = on(profile::kAbsRlActive);
  m.abs[kRr] = on(profile::kAbsRrActive);

  m.rheostat = fraction(number(profile::kRheostatPct, now), 100);

  // Tires: each sensor slot reports a pressure and a position code.
  constexpr SignalId kPressure[] = {profile::kTire1Pressure, profile::kTire2Pressure,
                                    profile::kTire3Pressure, profile::kTire4Pressure};
  constexpr SignalId kPosition[] = {profile::kTire1Position, profile::kTire2Position,
                                    profile::kTire3Position, profile::kTire4Position};
  for (int slot = 0; slot < 4; ++slot) {
    const Number position = number(kPosition[slot], now);
    const Number raw = number(kPressure[slot], now);
    const int wheel = static_cast<int>(position.value) - 1;
    if (!position.valid || wheel < 0 || wheel >= kWheelCount) continue;
    // Raw 0 until the module has heard from its sensors after startup, and
    // 255 as the usual "no value" byte: both are unavailable, not a pressure.
    m.tire_psi[wheel].valid = raw.valid && raw.value >= 1 && raw.value <= 254;
    m.tire_psi[wheel].value = raw.value * kTirePsiPerCount + kTirePsiOffset;
  }
  return m;
}

}  // namespace view
