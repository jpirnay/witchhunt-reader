# Weather without Wi-Fi hides the forecast it had

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: 2.60 or 2.61, not decided
yet.

**Open.** Weather shows the saved forecast first and then joins Wi-Fi for a new one. When the join is cancelled or
fails, an error page takes the place of the forecast. A failed fetch also writes its empty result over it. Found by
reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Away from Wi-Fi the screen is of no use, although the forecast is on the card. A saved forecast
counts as old after 30 minutes, and on the X4, which has no clock chip, after every sleep.

**Where.** `WeatherActivity` (`src/activities/weather/WeatherActivity.cpp`): `onWifiSelectionComplete()`,
`fetchWeather()`, the time limit in `loop()`, and `render()`, which draws only the text in `State::ERROR`.

**Next step.** With a valid forecast in hand, go back to it after a failed join or fetch and say so beside the time of
the last update. Take over `weatherData` only when the fetch is valid. Keep the error page for a start without any
forecast.
