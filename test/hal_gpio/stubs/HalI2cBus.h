#pragma once
// Host stand-in for lib/hal/HalI2cBus.h: nothing shares a bus with the one thread of a test.
struct HalI2cBus {
  struct Lock {
    Lock() {}
    ~Lock() {}
  };
};
