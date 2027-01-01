#pragma once
// Host stand-in for the SDK's BoardConfig.h: one made-up touch board, with the fields HalGPIO.cpp reads.
#include <cstdint>

#define FREEINK_CAP_TOUCH 1

namespace BoardConfig {
enum class Board : uint8_t { TouchBoard, XteinkX4, XteinkX3, XteinkX3Uc8279 };
enum class InputStyle : uint8_t { DigitalButtons, XteinkAdcLadder, OnePageAdcLadder };
enum class DisplayController : uint8_t { Other, UC8279 };
enum class TouchController : uint8_t { Other, Gslx680 };
constexpr int8_t PIN_UNASSIGNED = -1;

struct BatteryGaugeConfig {
  uint8_t gaugeAddr = 0;
  uint8_t i2cBus = 0;
  int8_t i2cSda = PIN_UNASSIGNED;
  int8_t i2cScl = PIN_UNASSIGNED;
};
struct InputPins {
  int8_t back = PIN_UNASSIGNED;
  int8_t confirm = PIN_UNASSIGNED;
  bool powerActiveHigh = false;
};
struct TouchConfig {
  TouchController controller = TouchController::Other;
};
struct Profile {
  Board board = Board::TouchBoard;
  InputStyle inputStyle = InputStyle::DigitalButtons;
  DisplayController displayController = DisplayController::Other;
  InputPins input;
  TouchConfig touch;
  BatteryGaugeConfig batteryGauge;
  int8_t batteryAdc = PIN_UNASSIGNED;
  int8_t usbDetect = PIN_UNASSIGNED;
};
constexpr Profile DEFAULT_DEVICE{};
inline Profile ACTIVE{};
inline bool selectDevice(Board) { return false; }
inline bool hasHomeKey() { return false; }
inline bool hasTouch() { return true; }
}  // namespace BoardConfig
