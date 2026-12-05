#include "PowerWatch.h"

#include <Arduino.h>
#include <Logging.h>
#include <esp_timer.h>

#include <atomic>
#include <optional>

#include "HalGPIO.h"

namespace PowerWatch {
namespace {

enum class Mode : uint8_t { Off, Timer, Polled };

// The watch is stepped by one task only: the esp_timer task while the timer runs, the asking task when Polled. The
// atomics are what the other tasks read.
std::optional<WakeWatch> watch;
esp_timer_handle_t timer = nullptr;
uint16_t watchedRequiredMs = 0;
std::atomic<Mode> mode{Mode::Off};
std::atomic<bool> judgingFlag{false};
std::atomic<bool> acceptedFlag{false};
std::atomic<uint8_t> acceptedVerdict{static_cast<uint8_t>(WakeGate::Verdict::NotPressed)};
std::atomic<unsigned> refusalCount{0};
std::atomic<uint8_t> refusedVerdict{static_cast<uint8_t>(WakeGate::Verdict::NotPressed)};

void sampleOnce() {
  if (!watch || acceptedFlag.load(std::memory_order_relaxed)) return;
  const bool nowAccepted = watch->sample(HalGPIO::powerPinPressed(), millis());
  judgingFlag.store(watch->judging(), std::memory_order_release);
  refusedVerdict.store(static_cast<uint8_t>(watch->lastRefusal()), std::memory_order_relaxed);
  refusalCount.store(watch->refusals(), std::memory_order_release);
  if (nowAccepted) {
    acceptedVerdict.store(static_cast<uint8_t>(watch->verdict()), std::memory_order_relaxed);
    acceptedFlag.store(true, std::memory_order_release);
  }
}

void onTimer(void*) { sampleOnce(); }

}  // namespace

bool start(const WakeGate::Gestures gestures, const uint16_t requiredMs, const bool releasedAtStart) {
  stop();
  watch.emplace(gestures, requiredMs, releasedAtStart);
  watchedRequiredMs = requiredMs;
  judgingFlag.store(false);
  acceptedFlag.store(false);
  acceptedVerdict.store(static_cast<uint8_t>(WakeGate::Verdict::NotPressed));
  refusalCount.store(0);
  refusedVerdict.store(static_cast<uint8_t>(WakeGate::Verdict::NotPressed));
  esp_timer_create_args_t args{};
  args.callback = &onTimer;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name = "pwrwatch";
  args.skip_unhandled_events = true;
  if (esp_timer_create(&args, &timer) != ESP_OK) {
    timer = nullptr;
  } else if (esp_timer_start_periodic(timer, WakeGate::POLL_INTERVAL_MS * 1000ULL) != ESP_OK) {
    esp_timer_delete(timer);
    timer = nullptr;
  }
  if (timer == nullptr) {
    LOG_ERR("BTN", "power watch: no timer, the pin is read when asked");
    mode.store(Mode::Polled);
    return false;
  }
  mode.store(Mode::Timer);
  return true;
}

void stop() {
  mode.store(Mode::Off);
  if (timer == nullptr) return;
  esp_timer_stop(timer);
  esp_timer_delete(timer);
  timer = nullptr;
}

bool accepted() {
  if (mode.load(std::memory_order_relaxed) == Mode::Polled) sampleOnce();
  return acceptedFlag.load(std::memory_order_acquire);
}

bool awaitVerdict() {
  // The longest a verdict takes from a press's first reading: a hold up to the required time, then a release judged
  // for the double-click window or the bounce tolerance. A cap only: every press reaches a verdict before it.
  const unsigned long longestMs = watchedRequiredMs + WakeGate::DOUBLE_WINDOW_MS + WakeGate::BOUNCE_TOLERANCE_MS;
  for (unsigned long waited = 0; mode.load(std::memory_order_relaxed) != Mode::Off && !accepted() &&
                                 judgingFlag.load(std::memory_order_acquire) && waited < longestMs;
       waited += WakeGate::POLL_INTERVAL_MS) {
    delay(WakeGate::POLL_INTERVAL_MS);
  }
  return accepted();
}

WakeGate::Verdict verdict() { return static_cast<WakeGate::Verdict>(acceptedVerdict.load(std::memory_order_acquire)); }

unsigned refusals() { return refusalCount.load(std::memory_order_acquire); }

WakeGate::Verdict lastRefusal() {
  return static_cast<WakeGate::Verdict>(refusedVerdict.load(std::memory_order_acquire));
}

}  // namespace PowerWatch
