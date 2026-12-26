#pragma once

#include <string>

// The queue of one plugin's events on the card (docs/sd-plugins.md, "The queue"). PluginEvents.cpp holds the rest of
// the device side.
namespace plugin_events {

// Whether there is a queue at `path`. One that a power cut left set aside, while it was being rewritten, comes back
// first.
bool outboxExists(const std::string& path);

// Puts `line` (whole, with its '\n') at the end of the queue at `path`. A queue over kMaxOutboxBytes, one no network
// has drained for a long time, loses its oldest events for it, never the newest. False when the event is not queued:
// the card would not take it, or does not say whether there is a queue.
bool appendToOutbox(const std::string& path, const std::string& line);

}  // namespace plugin_events
