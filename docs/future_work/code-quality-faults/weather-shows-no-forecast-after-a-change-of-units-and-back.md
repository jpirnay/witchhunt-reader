# Weather shows no forecast after a change of units and back

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.61.

**Open.** Change the units or the place in Weather without Wi-Fi, and the forecast goes, because it no longer fits.
Change them back, and it does not return, although the card still has it. It is there again when Weather is opened anew.
Found by reading #1454 (2026-12-27); not seen on a reader.

**Why it matters.** Rare, and nothing is lost.

**Where.** `WeatherActivity::openSettingsActivity()` (`src/activities/weather/WeatherActivity.cpp`) asks for a new
forecast after every visit to the settings (`forceRefresh`), and `loadAndDisplay()` then does not look at the card.

**Next step.** Look at the card first and ask for a new forecast behind it. Mind that `WeatherClient::getWeather()`
(`lib/Weather/WeatherClient.cpp`) deletes the forecast on the card when it is of another place or other units: then the
way back finds nothing either.
