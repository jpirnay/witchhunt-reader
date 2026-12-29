#include "CooperativeAbort.h"

namespace CooperativeAbort {
namespace {
bool (*gAbortPredicate)() = nullptr;
bool (*gTapPredicate)() = nullptr;
bool gTapStopsJob = false;
bool gAborted = false;
}  // namespace

bool shouldAbortLongTask() {
  if (gAbortPredicate != nullptr && gAbortPredicate()) return true;
  return gTapStopsJob && gTapPredicate != nullptr && gTapPredicate();
}

void setLongTaskAbortPredicate(bool (*predicate)()) { gAbortPredicate = predicate; }

void setTapAbortPredicate(bool (*predicate)()) { gTapPredicate = predicate; }

TapStopsJob::TapStopsJob() : outer_(gTapStopsJob) { gTapStopsJob = true; }
TapStopsJob::~TapStopsJob() { gTapStopsJob = outer_; }

void markAborted() { gAborted = true; }

bool wasAborted() { return gAborted; }

bool consumeAborted() {
  const bool was = gAborted;
  gAborted = false;
  return was;
}

void clearAborted() { gAborted = false; }

}  // namespace CooperativeAbort
