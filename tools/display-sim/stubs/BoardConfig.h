#pragma once
// Host stand-in for libs/hardware/BoardConfig/include/BoardConfig.h: the members the display sources read, with the
// real header's enum names (BoardConfig.h:563-589, :614-624). The FREEINK_DRIVER_* set is the real header's
// derivation from FREEINK_DEVICE_* (BoardConfig.h:146-238), restated for the boards this firmware builds.
#include <cstdint>
#ifndef FREEINK_DEVICE_EEGO_A4
#define FREEINK_DEVICE_EEGO_A4 0
#endif
#ifndef FREEINK_DEVICE_LILYGO
#define FREEINK_DEVICE_LILYGO 0
#endif
#ifndef FREEINK_DEVICE_MURPHY
#define FREEINK_DEVICE_MURPHY 0
#endif
#ifndef FREEINK_DEVICE_PICCO
#define FREEINK_DEVICE_PICCO 0
#endif
#ifndef FREEINK_DEVICE_STICKY
#define FREEINK_DEVICE_STICKY 0
#endif
#ifndef FREEINK_DEVICE_X3
#define FREEINK_DEVICE_X3 0
#endif
#ifndef FREEINK_DEVICE_X4
#define FREEINK_DEVICE_X4 0
#endif
#ifndef FREEINK_DEVICE_X4CLASSIC
#define FREEINK_DEVICE_X4CLASSIC 0
#endif
#ifndef FREEINK_DEVICE_X4PRO
#define FREEINK_DEVICE_X4PRO 0
#endif
#ifndef FREEINK_DRIVER_SSD1677
#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_STICKY || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC || \
    FREEINK_DEVICE_PICCO
#define FREEINK_DRIVER_SSD1677 1
#else
#define FREEINK_DRIVER_SSD1677 0
#endif
#endif
#if FREEINK_DEVICE_X3
#define FREEINK_DRIVER_UC8253_X3 1
#define FREEINK_DRIVER_UC8279 1
#else
#define FREEINK_DRIVER_UC8253_X3 0
#define FREEINK_DRIVER_UC8279 0
#endif
#if FREEINK_DEVICE_X4 || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_X4CLASSIC
#define FREEINK_DRIVER_UC8179 1
#define FREEINK_DRIVER_UC8279_X4 1
#else
#define FREEINK_DRIVER_UC8179 0
#define FREEINK_DRIVER_UC8279_X4 0
#endif
#if FREEINK_DEVICE_MURPHY
#define FREEINK_DRIVER_UC8253_MURPHY 1
#else
#define FREEINK_DRIVER_UC8253_MURPHY 0
#endif
#if FREEINK_DEVICE_LILYGO
#define FREEINK_DRIVER_LGFX_EPD 1
#else
#define FREEINK_DRIVER_LGFX_EPD 0
#endif
#if FREEINK_DEVICE_EEGO_A4
#define FREEINK_DRIVER_UC8279C 1
#else
#define FREEINK_DRIVER_UC8279C 0
#endif
#define FREEINK_DRIVER_M5_OFFICIAL 0
#define FREEINK_DRIVER_ED2208 0
#define FREEINK_DRIVER_IT8951 0
#define FREEINK_DRIVER_PAPER_MONO 0
#define FREEINK_DRIVER_UC8179_E1001 0
#define FREEINK_DRIVER_EPDIY 0
// BoardConfig.h:507-512: the framebuffers go to PSRAM where the board has it.
#ifndef FREEINK_FB_PSRAM
#ifdef BOARD_HAS_PSRAM
#define FREEINK_FB_PSRAM 1
#else
#define FREEINK_FB_PSRAM 0
#endif
#endif
namespace BoardConfig {
enum class Board : uint8_t {
  XteinkX4,
  XteinkX3,
  XteinkX3Uc8279,
  XteinkX4Pro,
  XteinkX4Classic,
  M5StackPaperColor,
  MurphyM3,
  MurphyM4,
  Silkscreen,
  LilyGoT5S3,
  M5PaperV11,
  Sticky,
  PaperMono,
  M5PaperS3,
  EegoA4,
  OnePage,
  WsEpaper397,
  MetalioEInk4,
  Picco,
  MetalioEInk4Plus,
  SeeedE1001
};
enum class DisplayController : uint8_t {
  SSD1677 = 0,
  UC8253 = 2,
  ED2208 = 3,
  LgfxEpd = 4,
  IT8951 = 5,
  UC8279 = 6,
  UC8179 = 7,
  UC8279C = 8,
  Epdiy = 9
};
struct ActiveProfile {
  uint16_t displayWidth = 800, displayHeight = 480;
  uint32_t displaySpiHz = 10000000;
  struct {
    bool mirrorX = false, mirrorY = false;
  } orientation;
  struct {
    int8_t sclk = 12, mosi = 11, cs = 13, dc = 18, rst = 14, busy = 6, powerEnable = -1;
  } display;
  struct {
    int8_t miso = 40;
  } sd;
  Board board = Board::XteinkX4;
  DisplayController displayController = DisplayController::SSD1677;
  uint8_t displayControllerVariant = 0x68;
};
inline ActiveProfile ACTIVE;
constexpr uint32_t MAX_FRAMEBUFFER_BYTES = 960 * 540 / 8;
inline void selectDevice(Board) {}
inline bool isMetalioEInk4() { return ACTIVE.board == Board::MetalioEInk4; }
inline bool isX4Classic() { return ACTIVE.board == Board::XteinkX4Classic; }
inline bool isX4Pro() { return ACTIVE.board == Board::XteinkX4Pro; }
inline bool isPicco() { return ACTIVE.board == Board::Picco; }
inline bool isSticky() { return ACTIVE.board == Board::Sticky; }
inline bool isMurphyM3() { return ACTIVE.board == Board::MurphyM3; }
inline bool isEegoA4() { return ACTIVE.board == Board::EegoA4; }
inline bool isOnePage() { return ACTIVE.board == Board::OnePage; }
inline bool isWsEpaper397() { return ACTIVE.board == Board::WsEpaper397; }
}  // namespace BoardConfig
