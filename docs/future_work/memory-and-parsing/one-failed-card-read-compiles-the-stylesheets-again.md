# One failed card read at the opening compiles the stylesheets again

Part of [Memory and parsing](../memory-and-parsing.md).

**Open.** `Epub::load` takes every `CssParser::loadFromCache()` that fails for a missing or stale rules cache, except a
load refused for memory (`rulesRefused()`). One read of `css_rules.cache` that the card fails is such a failure: the
cache is deleted, the stylesheets are compiled again and every chapter laid out so far goes with them.

**Why it matters.** Time, once: a first open's work for the stylesheets, and each chapter is laid out again when the
reader comes to it. No style and no position is lost. Read in the code, not seen on a reader.

**Where.** `Epub::load` (`lib/Epub/Epub.cpp`) and `CssParser::ensureCacheIndexLoaded`, which returns false alike for a
read that failed and for a header that adds up to nothing.

**Next step.** Load it a second time before giving it up, as a stylesheet and `content.opf` are read twice
(`CssReadFailureTest`). A cache that is damaged reads the same twice and is compiled again, as now.
