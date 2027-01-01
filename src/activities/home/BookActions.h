#pragma once

#include <string>

class Activity;
class GfxRenderer;
class MappedInputManager;
struct FinishedBookResult;

// What the Options menu does to a book itself, for every screen that offers the menu: each asks its question or opens
// its screen over `screen`, does the work, and calls back once the book has changed. What the screen then shows, and
// where a book opened from it comes back to, stay its own business.
//
// The callbacks are plain functions given `screen` and the book's path back, as launchFinishedBookFlow() has them: a
// std::function inside each result handler cost the C3 950 bytes of flash. Nothing is called back for a question
// answered with Cancel. Loop task only, as navigation is.
namespace BookActions {

using Done = void (*)(Activity& screen, const std::string& path);

// Fetch and open: the reader fetches the book's position from the KOReader server as it opens. Call it before opening
// the book; for a book or a device without KOReader sync it does nothing, and the book just opens.
void fetchOnOpen(const std::string& path);

// Mark as read, then the finished-book screen. `done` gets what was picked there and the book's path by then: the
// finished-book settings are applied, which may have moved it to /COMPLETED and taken it off the recents.
using Finished = void (*)(Activity& screen, const std::string& path, const std::string& nowAt,
                          const FinishedBookResult& picked);
void markAsRead(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& path,
                Finished done);

void showInfo(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& path);

// Asks whether the bookmarks and the reading position stay. `name` is what the question calls the book.
void deleteCache(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& path,
                 const std::string& name, Done done);

// Off the list, not off the card.
void removeFromRecents(Activity& screen, GfxRenderer& renderer, MappedInputManager& mappedInput,
                       const std::string& path, const std::string& name, Done done);

}  // namespace BookActions
