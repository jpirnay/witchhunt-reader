#pragma once

#include "KOReaderAutoSync.h"

#if CROSSPOINT_KOREADER_AUTOSYNC

#include <cstdint>
#include <string>

#include "KOReaderSyncClient.h"

struct KOReaderSyncJob {
  enum Kind { FETCH_PROGRESS, SILENT_PUSH };
  Kind kind = FETCH_PROGRESS;

  std::string primaryHash;
  std::string altHash;
  bool smartProbe = false;

  KOReaderProgress progress;
  std::string path;
  int spine = -1;
  int page = -1;

  unsigned long connectTimeoutMs = 0;
  // Asked on the worker's task while the job waits, for Wi-Fi or for the server: true ends it early, as a failure.
  bool (*cancelled)() = nullptr;

  KOReaderSyncClient::Error result = KOReaderSyncClient::OK;
  KOReaderProgress remote;
  KOReaderSyncClient::Error altResult = KOReaderSyncClient::NOT_FOUND;
  KOReaderProgress altRemote;
};

namespace KOReaderSyncWorker {
// Internal DRAM. Peak use measured at 5628 bytes on an x4 pro
constexpr uint32_t WORKER_STACK_BYTES = 10240;

bool isBusy();

bool post(KOReaderSyncJob&& job, uint64_t* seqOut = nullptr);

bool isDone(uint64_t seq);

// False when the job still runs after timeoutMs, or as soon as `stop`, asked on the caller's task, says so.
bool waitFor(uint64_t seq, unsigned long timeoutMs, bool (*stop)() = nullptr);

KOReaderSyncJob consume(uint64_t seq);

bool drain(unsigned long timeoutMs, bool (*stop)() = nullptr);

}  // namespace KOReaderSyncWorker

#endif
