#pragma once

#include <WeatherData.h>

#include <string>

#include "../Activity.h"
#include "util/ButtonNavigator.h"

/**
 * Weather forecast display activity, in landscape: the current temperature large with its icon, the place and date,
 * a strip of forecast days, today's details, and a 24-hour graph of temperature and chance of rain (drawForecast()).
 *
 * On enter: loads cache -> if stale, connects WiFi -> fetches data -> displays.
 * A refresh that fails leaves the forecast up and says so in its last line; the error page is for when there is none.
 * Each successful fetch also saves the forecast to SLEEP_IMAGE_PATH for the sleep screen.
 * Keys: Back = return, Confirm = open settings, Left = refresh.
 * Without a location it shows LOCATION_REQUIRED instead: Back, or Confirm into the settings.
 */
class WeatherActivity final : public Activity {
 public:
  enum class State { LOADING_CACHE, LOCATION_REQUIRED, CHECK_WIFI, WIFI_SELECTION, FETCHING, WEATHER_DISPLAY, ERROR };

  // In the folder SleepActivity picks custom sleep images from.
  static constexpr char SLEEP_IMAGE_PATH[] = "/sleep/weather.bmp";

  explicit WeatherActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("Weather", renderer, mappedInput) {}

  void onEnter() override;
  bool usesWifi() const override { return true; }
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  // Not on the clock's minute (MinuteTick): the screen has no header, and the forecast shows when it was fetched, not
  // the time.
  bool shouldSkipPeriodicUpdate() const override { return true; }

 private:
  ButtonNavigator buttonNavigator;
  State state = State::LOADING_CACHE;
  WeatherData weatherData;
  std::string errorMessage;  // why the last refresh failed; empty after one that did not
  bool forceRefresh = false;
  bool showRefreshPopup = false;
  uint32_t wifiWaitStartedAtMs = 0;

  void loadAndDisplay();
  void checkAndConnectWifi();
  void launchWifiSelection();
  void onWifiSelectionComplete(bool connected);
  void fetchWeather();
  void showFailure(const char* reason);
  void openSettingsActivity();
  void triggerRefresh(bool showPopup);
  void saveSleepImage();

  // The forecast from `left` to the right edge: the screen passes the button hints' width, the sleep image a margin.
  void drawForecast(int left);
  int drawCurrentConditions(int left, int right);
  int drawPlaceAndDate(int left, int right, int placeFontId);
  int drawDays(int left, int right, int top);
  void drawDetails(int x, int y, int w, int h);
  void drawHourlyGraph(int x, int y, int w, int h);

  bool preventAutoSleep() override { return true; }
};
