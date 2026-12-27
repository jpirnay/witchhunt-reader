#pragma once

#include <I18nKeys.h>

#include <optional>

// What the KOReader Sync key says where it cannot start a sync: the action assigned to a button or a gesture, and the
// default of a long Confirm, which is the same action.
namespace SyncKey {

/// The text to show, or nothing where the sync starts. `bookHasPositions`: Epub::hasSyncPositions().
constexpr std::optional<StrId> refusal(const bool bookHasPositions, const bool hasAccount) {
  // First: an account would not help this book.
  if (!bookHasPositions) return StrId::STR_SYNC_NOT_FOR_TXT;
  if (!hasAccount) return StrId::STR_KOREADER_SETUP_HINT;
  return std::nullopt;
}

}  // namespace SyncKey
