#pragma once

#include <string>

#include "KOReaderSyncClient.h"

// What the KOReader account and sync screens say about a failed request: the interface language's words for `error`,
// then the client's diagnostic of the last request, which stays English for a bug report. KOReaderSyncClient's own
// errorString() is for the log.
std::string koreaderFailureText(KOReaderSyncClient::Error error);
