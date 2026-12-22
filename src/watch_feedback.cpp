#include "watch_feedback.h"
#include "vibration.h"
#include <Arduino.h>
#include <M5Unified.h>
#include <atomic>
#include <esp_timer.h>

namespace feedback {
namespace {
using voice::Light;
std::atomic<Light> requested{Light::Off};
charm::Vibration motor;
TaskHandle_t worker = nullptr;

void wake(void* task) {
  xTaskNotifyGive(static_cast<TaskHandle_t>(task));
}

void run(void*) {
  // Share one worker and timer. Do not perform I2C in a timer callback
  // or tie either output to full-frame display transfers.
  esp_timer_create_args_t args{};
  args.callback = wake;
  args.arg = xTaskGetCurrentTaskHandle();
  args.name = "feedback";
  esp_timer_handle_t timer = nullptr;
  const bool canPulse = esp_timer_create(&args, &timer) == ESP_OK;
  Light previous = Light::Off;
  int64_t started = 0;
  bool known = false, on = false;
  for (;;) {
    const Light mode = requested.load();
    const int64_t now = esp_timer_get_time();
    if (mode != previous) {
      previous = mode;
      started = now;
    }
    voice::LightStep step{mode == Light::Steady, 0};
    if (mode == Light::Pulse && canPulse) step = voice::lightStep(now - started);
    if (!known || on != step.on) {
      // M5Unified masks just the LED bit, under the shared I2C bus lock.
      known = M5.Power.M5pm1.setLedEnLevel(step.on);
      on = step.on;
    }
    const uint32_t motorUs = motor.step(now, M5.Power);
    uint32_t nextUs = known ? step.nextUs : 100000;
    if (motorUs && (!nextUs || motorUs < nextUs)) nextUs = motorUs;
    TickType_t timeout = portMAX_DELAY;
    if (nextUs) {
      // Recompute from absolute time after a delayed edge. Never replay it.
      const int64_t remaining = now + nextUs - esp_timer_get_time();
      // Bound the wait even when the timer service is busy. The RTOS
      // timeout is a backup for the next edge, never an idle poll.
      const uint32_t waitUs = remaining > 200 ? remaining : 200;
      timeout = 1 + pdMS_TO_TICKS((waitUs + 999) / 1000);
      if (canPulse && esp_timer_start_once(timer, waitUs) != ESP_OK) timeout = 1;
    }
    ulTaskNotifyTake(pdTRUE, timeout);
    if (canPulse && nextUs) esp_timer_stop(timer);
  }
}
}  // namespace

void begin() {
  if (M5.getBoard() != m5::board_t::board_M5StopWatch) return;
  // Keep light timing on the application core, away from Wi-Fi startup.
  if (xTaskCreatePinnedToCore(run, "feedback", 3072, nullptr, 3, &worker,
                              ARDUINO_RUNNING_CORE) != pdPASS) {
    worker = nullptr;
    M5.Power.M5pm1.setLedEnLevel(false);
  }
}

void setLight(voice::Light mode) {
  if (worker && requested.load() != mode) {
    requested.store(mode);
    xTaskNotifyGive(worker);
  }
}

void vibration(bool on) {
  if (worker && motor.request(on)) xTaskNotifyGive(worker);
}
}  // namespace feedback
