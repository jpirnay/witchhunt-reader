#pragma once

/// The log on the card, for a reader whose USB port gives none (a locked X4). Only in a build with LOG_TO_CARD
/// (env:gh_release_cardlog); everything here is empty otherwise.
///
/// One file per boot, /logs/log-00001.txt and up, and the last kSessions of them stay. On the C3s a Wi-Fi session ends
/// in a restart, so it is two files. The lines of the last second or two before a crash are missing here: those are in
/// /crash_report.txt.
///
/// The files name networks, accounts and books as the serial log does. Passwords are never logged.
namespace card_log {

constexpr unsigned kSessions = 20;

/// Once per pass of loop(): writes what waits, every two seconds or when a good part of the buffer is full. Loop task
/// only, and never while a USB host has the card.
void service();

/// Writes everything that waits, now: before a planned restart and before the card is put to sleep.
void flush();

}  // namespace card_log
