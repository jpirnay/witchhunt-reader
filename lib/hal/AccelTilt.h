#pragma once

#include "TiltRate.h"

// Signed rotation from the resting grip, projected perpendicular to the chosen tilt axis.
// A held tilt fires once. Returning to the resting grip arms the next turn.
class AccelTilt {
 public:
  void reset() { initialized = false; }

  int update(int32_t x, int32_t y, int32_t z, uint8_t orientation, TiltRate::Axis axis) {
    const int32_t u = TiltRate::rate(y, -x, orientation, axis);
    const int32_t v = z;
    const int32_t magnitude = x*x + y*y + z*z;
    // Reject strong linear acceleration and poses in which gravity lies along the rotation axis.
    if (magnitude < 750*750 || magnitude > 1250*1250 || u*u + v*v < 300*300) return 0;
    if (!initialized || orientation != lastOrientation || axis != lastAxis) {
      restU = u;
      restV = v;
      lastOrientation = orientation;
      lastAxis = axis;
      initialized = true;
      armed = true;
      return 0;
    }
    const int32_t dot = u*restU + v*restV;
    const int32_t cross = u*restV - v*restU;
    const int32_t distance = cross < 0 ? -cross : cross;
    if (dot <= 0) return 0;
    if (distance * 7 < dot) armed = true;  // Within 8 degrees of the resting grip.
    if (!armed || distance * 3 < dot) return 0;  // About 18 degrees.
    armed = false;
    return cross > 0 ? 1 : -1;
  }

 private:
  bool initialized = false;
  bool armed = false;
  uint8_t lastOrientation = 0;
  TiltRate::Axis lastAxis = TiltRate::Axis::Sideways;
  int32_t restU = 0, restV = 0;
};
