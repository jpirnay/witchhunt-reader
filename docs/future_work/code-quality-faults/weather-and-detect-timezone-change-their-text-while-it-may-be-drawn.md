# Weather and Detect Timezone change their text while it may be drawn

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** Both screens write their state and their text without the render lock, while the frame asked for just before
may still be drawn. Weather also sets the state to an error before it sets the text. Found by reading the code
(2026-12-27); not seen on a reader.

**Why it matters.** Very rare. The effect would be an empty or half-written text for one frame, at worst a crash while a
text is replaced.

**Where.** `WeatherActivity::fetchWeather()` and its neighbours; `DetectTimezoneActivity::performDetect()`
(`src/activities/settings/DetectTimezoneActivity.cpp`).

**Next step.** One function in each screen that sets state and text together under a `RenderLock`. Best together with
[Weather without Wi-Fi hides the forecast it had](weather-without-wi-fi-hides-the-forecast-it-had.md) or [Weather errors
are shown in English](weather-errors-are-shown-in-english.md), if those are still open.
