# Weather errors are shown in English

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** When the forecast cannot be fetched, the screen shows an English text ("Network error") or the server's own
words, whatever the language is. Found by reading the code (2026-12-27); not seen on a reader.

**Why it matters.** Every failed fetch in another language.

**Where.** `WeatherClient` (`lib/Weather/WeatherClient.cpp`) sets `errorMessage`; `WeatherActivity::fetchWeather()`
shows it. The translated `STR_WEATHER_FETCH_FAILED` is used only when that text is empty.

**Next step.** Let the client return an `enum class` (no network, no usable answer, refused), translate it on the
screen, and log the server's words.
