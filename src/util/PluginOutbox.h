#pragma once

#include <string>

// The queue of one plugin's events on the card (docs/sd-plugins.md, "The queue"). PluginEvents.cpp holds the rest of
// the device side.
namespace plugin_events {

// Puts `line` (whole, with its '\n') at the end of the queue at `path`. A queue over kMaxOutboxBytes, one no network
// has drained for a long time, loses its oldest events for it, never the newest. False when the event is not queued:
// the card would not take it.
bool appendToOutbox(const std::string& path, const std::string& line);

}  // namespace plugin_events
