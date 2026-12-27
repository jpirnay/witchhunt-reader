#pragma once

#include <string>
#include <string_view>

// The queue of one plugin's events on the card (docs/sd-plugins.md, "The queue"). PluginEvents.cpp holds the rest of
// the device side.
namespace plugin_events {

// Whether there is a queue at `path`. One that a power cut left set aside, while it was being rewritten, comes back
// first.
bool outboxExists(const std::string& path);

// Removes the queue at `path`, all of it sent, and one set aside: outboxExists() would bring that back, and its events
// would be sent again.
void removeOutbox(const std::string& path);

// Puts `line` (whole, with its '\n') at the end of the queue at `path`. A queue over kMaxOutboxBytes, one no network
// has drained for a long time, loses its oldest events for it, never the newest. False when the event is not queued:
// the card would not take it, or does not say whether there is a queue.
bool appendToOutbox(const std::string& path, const std::string& line);

// Puts `kept`, lines read from the queue at `path`, in its place, and `added` behind them. Written from where they are:
// a String made for the write is empty when it gets no memory, and an empty file then took the queue's place. False
// when the card would not take it: the queue stays as it was, for sending an event again beats losing one.
bool rewriteOutbox(const std::string& path, std::string_view kept, std::string_view added = {});

}  // namespace plugin_events
