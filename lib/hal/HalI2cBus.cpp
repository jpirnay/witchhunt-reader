#include "HalI2cBus.h"

#include <HalCapabilities.h>
#include <Logging.h>
#include <Wire.h>
#include <soc/soc_caps.h>

#if FREEINK_CAP_TOUCH

HalI2cBus::HalI2cBus() {
  mutex = xSemaphoreCreateRecursiveMutex();
  if (mutex == nullptr) {
    LOG_ERR("I2C", "Failed to create I2C bus mutex - touch/RTC/gauge access is unserialized");
  }
}

HalI2cBus& HalI2cBus::getInstance() {
  static HalI2cBus i2cBus;
  return i2cBus;
}

void HalI2cBus::begin() { (void)getInstance(); }

void HalI2cBus::adoptMutex(SemaphoreHandle_t external) {
  if (external == nullptr) return;
  auto& bus = getInstance();
  if (bus.mutex == external) return;
  // Safe because this runs during setup, before the input sampler and the
  // display exist: nothing can be holding the mutex we are about to drop.
  if (bus.mutex != nullptr && bus.ownsMutex) {
    vSemaphoreDelete(bus.mutex);
  }
  bus.mutex = external;
  bus.ownsMutex = false;
  LOG_INF("I2C", "Adopted the board-support layer's bus mutex (one lock for touch/RTC/gauge and the EPD rails)");
}

HalI2cBus::Lock::Lock() {
  auto& bus = HalI2cBus::getInstance();
  if (bus.mutex == nullptr) {
    LOG_ERR("I2C", "I2C bus mutex not initialized");
    assert(false && "I2C bus mutex not initialized");
    return;
  }
  xSemaphoreTakeRecursive(bus.mutex, portMAX_DELAY);
  acquired = true;
}

HalI2cBus::Lock::~Lock() {
  if (!acquired) return;
  xSemaphoreGiveRecursive(HalI2cBus::getInstance().mutex);
}

#endif  // FREEINK_CAP_TOUCH

// --- Bus start-up ------------------------------------------------------------
// Deliberately OUTSIDE the FREEINK_CAP_TOUCH guard: a board with no touch
// controller still needs its bus brought up (the X3's BQ27220 gauge and DS3231
// RTC), and there it is nobody else's job.

void HalI2cBus::ensureBusStarted() {
  static bool started = false;
  if (started) return;
  started = true;

  // Which bus and pins do our own (non-touch) peripherals need? The gauge and
  // the sensor block each carry their own copy; take whichever is populated.
  // Boards that split touch and gauge/RTC across two I2C controllers (e.g.
  // Seeed reTerminal Sticky: touch on Wire SDA3/SCL2, gauge+RTC on Wire1
  // SDA1/SCL0) must start the peripheral's own bus rather than re-initing Wire.
  const BoardConfig::BatteryGaugeConfig& gauge = BoardConfig::ACTIVE.batteryGauge;
  const BoardConfig::SensorsConfig& sensors = BoardConfig::ACTIVE.sensors;
  int8_t sda = BoardConfig::PIN_UNASSIGNED;
  int8_t scl = BoardConfig::PIN_UNASSIGNED;
  uint32_t hz = 400000;
  uint8_t bus = 0;
  if (gauge.gaugeAddr != 0 && gauge.i2cSda != BoardConfig::PIN_UNASSIGNED) {
    sda = gauge.i2cSda;
    scl = gauge.i2cScl;
    hz = gauge.i2cHz;
    bus = gauge.i2cBus;
  } else if (sensors.rtcAddr != 0 && sensors.i2cSda != BoardConfig::PIN_UNASSIGNED) {
    sda = sensors.i2cSda;
    scl = sensors.i2cScl;
    hz = sensors.i2cHz;
    bus = sensors.i2cBus;
  }
  if (sda == BoardConfig::PIN_UNASSIGNED) {
    // Nothing of ours lives on I2C (X4). Leave the bus alone entirely.
    return;
  }

#if BOARD_SUPPORT_OWNS_BUSES
  LOG_INF("I2C", "Bus owned by the board-support layer; not re-initialising");
  return;
#endif

  // The SDK's InputManager already started Wire (bus 0) for the touch
  // controller. Starting it again would break it -- see the header.
  const BoardConfig::TouchConfig& touch = BoardConfig::ACTIVE.touch;
  if (bus == 0 && BoardConfig::hasTouch() && touch.sda == sda && touch.scl == scl) {
    LOG_INF("I2C", "Bus already started by the touch driver (SDA%d/SCL%d); not re-initialising", sda, scl);
    return;
  }

  TwoWire& wire =
#if SOC_I2C_NUM > 1
      (bus == 1) ? Wire1 :
#endif
                 Wire;
  wire.begin(sda, scl, hz);
  // Short timeout: a wedged peripheral must not stall the loop task. Matches
  // what the gauge path has always used.
  wire.setTimeOut(4);
  LOG_INF("I2C", "Bus %u started SDA%d/SCL%d @%luHz", static_cast<unsigned>(bus), sda, scl,
          static_cast<unsigned long>(hz));
}
