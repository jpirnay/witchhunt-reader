#pragma once

#include "TouchUi.h"

#if CP_TOUCH_UI

#include "activities/Activity.h"
#include "activities/util/LightDrawerLayout.h"
#include "components/UiAppHost.h"
#include "util/ButtonNavigator.h"

// Top-anchored frontlight drawer opened by a top-edge down-swipe: a sheet pulled over the page,
// only as tall as its contents, with the rest of the screen left standing.
//
// Ported from crosspoint-reader PR #2983 ("feat: Add support for x4pro & papermono devices",
// Justin Mitchell / @itsthisjustin), commit bbca4886.
//
// THEIRS: the screen's whole behaviour -- the controls it carries and the ones it deliberately
// leaves out, driving brightness and warmth live, seeding from the hardware rather than from
// SETTINGS, the lightOnChanged rule for what may be persisted on exit, and the arithmetic in
// percentFromPermille().
//
// OURS: the layout. Upstream hand-builds the band, the step buttons, the sun hit rect and the
// tap-outside test, because it predates the FreeInkUI control-panel kit (SDK 7133b45,
// 2026-08-22) that exists for exactly this screen. So it is built from that kit instead:
//
//   fui::sheet      the drawer chrome -- body, rule, grabber pill, rounded free edge, and the
//                   dismissAction over the page below that makes a tap outside close it.
//
// The bars, their step buttons and the two switches are LightDrawerLayout.h's own, after the
// frontlight panel of Kaft (credited there); they were the kit's fui::sliderRow before.
//
// The kit also removes upstream's draggingSlider guard: FUI's router has grab semantics (a drag
// stays bound to the element the finger landed on, and a contact that dragged commits as a drag
// rather than falling through to the tap path), so a slider drag ending below the sheet cannot
// be mistaken for a dismissing tap.
//
// Two divergences that are this fork's, not upstream's:
//
//  - Getting the displayed frame into the write buffer is work, and it is NOT all done here.
//    Upstream builds with EINK_DISPLAY_SINGLE_BUFFER_MODE, where the write buffer IS the
//    displayed frame and painting only part of it is correct for free. This fork is dual-buffer,
//    and two separate things can leave that buffer wrong, so dispatchLightPanelGesture() prepares
//    it before this activity is pushed -- see the comment there. render() only re-syncs on LATER
//    passes, where the stale frame is its own. Device-confirmed 2026-09-17 on a T5S3, after two
//    wrong diagnoses: the reader parks Background-A's pre-rendered NEXT page in the secondary
//    buffer, so a sync on the opening pass copies the wrong page over a correctly prepared one.
//  - Brightness floors at HalFrontlight::MIN_BRIGHTNESS (this fork's constant; upstream has no
//    floor). A 0% level with the light still "on" would leave the bulb icon lit over a dark
//    panel, which is a second and worse way of saying off when the switch is one tap away.
//
// Also this fork's: a Dark Mode switch beside the light's (DarkModeNow::flip), the one a reader reaches for in the same
// moment as the light. A tap closes the drawer, so the screen under it is drawn again in the new polarity. The last
// row's actions (sleep, turn the page, Touch Lock, a clean refresh) close it too and go to the ActivityManager as its
// result, because all of them are about the screen below: sleep saves the frame on the panel, which must not hold the
// drawer. Auto-Rotate among them is a switch and leaves the drawer open; the reader turns once it is closed. Where the
// two switches go, and how big the controls are on a compact panel, is LightDrawerLayout.h's, which the host test lays
// out on every lit board.
//
// Gated on CP_TOUCH_UI: nothing opens this without a digitiser, and this fork compiles the whole
// app-side touch layer out of a board that cannot have one.
class FrontlightPanelActivity final : public Activity, private UiAppHost {
  ButtonNavigator buttonNavigator;

  uint8_t brightness = 60;
  uint8_t warmth = 50;
  bool lightOn = false;
  // lightOn is seeded from the live hardware state (Frontlight.isOn()), which legitimately
  // diverges from the saved SETTINGS.frontlightOn preference -- e.g. after a wake with
  // frontlightRestoreOnWake off, the light stays off live while the saved "was on" preference is
  // deliberately kept. brightness/warmth have no such divergence (always restored
  // unconditionally on boot), so only lightOn needs a touched-by-the-user flag: onExit() must
  // not persist a mirror that never reflected user intent in the first place.
  bool lightOnChanged = false;
  const bool canRotate;
  // Auto-Rotate differs from what it was at onEnter(): saved with the levels in onExit(). The setting itself changes at
  // the tap, because the motion sensor follows it (HalTiltSensor::update()).
  bool autoRotateChanged = false;
  // False until no brightness key is down, so a key held from before the drawer opened does not step it (loop()).
  bool stepKeysReleased = false;
  // Sheet height and layout metrics for the pass being built. Set in render() before renderUi(), because the sheet
  // must be sized before anything lays out inside it.
  int16_t panelHeight = 0;
  LightDrawerLayout::Metrics layoutMetrics{};
  // What that pass left for render() to invert.
  LightDrawerLayout::FilledBars filledBars{};
  // The opening pass composites over a frame another activity drew; see render() for why that
  // one cannot be a FAST differential.
  bool firstRender = true;

  static void panelScreen(UiScreen& screen, void* user);
  static void onBrightnessEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onWarmthEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onToggleEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onBrightnessStepEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onWarmthStepEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onDismissEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onDarkModeEvent(const freeink::ui::ActionEvent& event, void* user);
  static void onTileEvent(const freeink::ui::ActionEvent& event, void* user);

  void buildPanelScreen(UiScreen& screen);
  LightDrawerLayout::Model layoutModel() const;
  void adjustBrightness(int delta);
  void adjustWarmth(int delta);
  void toggleLight();
  void toggleAutoRotate();
  void close();

 public:
  // `canRotate`: the screen it opens over turns its page (Activity::canRotatePage). Closes with a LightDrawerResult
  // when one of the last row's actions was tapped.
  FrontlightPanelActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool canRotate);
  void onEnter() override;
  // The drawer paints only its own sheet band and leaves the rest of the frame standing, which is
  // why dispatchLightPanelGesture() prepares the framebuffer for it. Nothing may repaint between
  // that preparation and this activity's first render.
  bool suppressesBusyIndicator() const override { return true; }
  // The sliders follow a finger: a drag along one is not the swipe a gesture is bound to.
  bool keepsTouchContacts() const override { return true; }
  // Pulled down over a book, the drawer belongs to the reading page: with Touch Navigation off it takes touch there as
  // the page does (TouchGate.h). Without this the top-edge swipe on the page opened a drawer whose sliders, and the
  // tap outside that closes it, no finger could reach. Over any other screen it follows that screen's gate. Under Touch
  // Lock it takes touch over every screen: its button lifts the lock.
  bool overlaysScreenBelow() const override { return true; }
  // The sliders follow a finger sideways from the left edge; Back, a tap outside or a swipe up closes the drawer.
  bool backsOutOnEdgeSwipe() const override { return false; }
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
};

#endif  // CP_TOUCH_UI
