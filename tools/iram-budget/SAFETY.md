# The C3's IRAM budget: what may leave IRAM, and why it is safe

On the single-core ESP32-C3 every flash erase or write (FlashGlyphStore installs and fills, OTA, NVS and settings)
runs with the flash cache disabled. While it is, only code in IRAM can run: the flash driver itself, and any
interrupt registered with `ESP_INTR_FLAG_IRAM`, with everything it calls. Every other interrupt is masked
(`esp_intr_noniram_disable`) and the scheduler is suspended (`vTaskSuspendAll`) before the cache goes off.

ESP-IDF 6 puts FreeRTOS and the ring buffers in flash itself, less what an interrupt, the tick or the context switch
calls. (ESP-IDF 5.5 had them in IRAM, and this directory moved them out with two options that no longer exist.) What is
left to do here:

- `keep_in_iram.lf`, a linker fragment of our own, puts back the FreeRTOS calls this firmware makes on every SD access,
  render and loop turn (queue send/receive/peek, semaphore and recursive mutex take/give, notifications, scheduler
  suspend/resume, `vTaskDelay`, `vPortYield`, and what they call): with all of FreeRTOS's non-ISR functions in flash,
  every X3 chapter build ran 2.4-4% slower (measured on ESP-IDF 5.5.5).
- `options.txt` flips the two options of the RMT interrupt handlers. They change ESP-IDF v6.1.1's linker fragments only
  (no compiled source reads the symbols).

| What | In flash | Kept in IRAM |
|---|---|---|
| FreeRTOS (ESP-IDF's own choice, plus `keep_in_iram.lf`) | 8,222 B (task create/delete, timers, event groups, queue create/delete, the scheduler's start) | FromISR functions, tick and context switch, critical sections, lists, `xTaskGetSchedulerState`, and the keep list (7,168 B in all; the keep list 4,164 B) |
| Ring buffers (ESP-IDF's own choice) | 1,818 B (create, send, receive, delete) | every FromISR function and its helpers (2,880 B) |
| `RMT_{TX,RX}_ISR_HANDLER_IN_IRAM` unset | the handlers | `rmt_encode_copy` and two resets (198 B; their attribute is compiled in) |

Sizes are those of the linked `default` ELF, 2026-12-31, ESP-IDF 6.1.1.

## The interrupts of this firmware

None of the firmware's is registered with `ESP_INTR_FLAG_IRAM`, so none runs while the cache is off (the SDK's are
`IRAM_ATTR` all the same, Arduino's HWCDC handler is in flash); every FreeRTOS or ring buffer function they call stays
in IRAM (checked in the linked ELF):

| ISR | Registered by | IRAM flag | Calls (placement after the change) |
|---|---|---|---|
| `epdBusyIsr` (display BUSY wait) | `attachInterrupt` (Arduino GPIO ISR service, `ARDUINO_ISR_FLAG` = 0: `CONFIG_ARDUINO_ISR_IRAM` unset) | no | `xQueueGiveFromISR` (IRAM), `vPortYieldFromISR` (IRAM) |
| `chsc6xTouchInterrupt`, `cstTouchInterrupt` (touch boards; not linked for the C3) | `attachInterrupt` | no | none: a volatile flag |
| `hw_cdc_isr_handler` (USB-CDC Serial; itself in flash) | `esp_intr_alloc(..., 0, ...)` in Arduino's HWCDC | no | `xRingbufferReceiveUpToFromISR`, `vRingbufferReturnItemFromISR`, `xRingbufferSendFromISR`, `xQueueGenericSendFromISR` (all IRAM) |
| `onUsbSerialJtagReset` (USB-OTG handoff; not linked for the C3) | `esp_intr_alloc(..., 0, ...)` | no | `xQueueGiveFromISR`, `vPortYieldFromISR` (IRAM) |

Buttons are polled, not interrupt driven. `esp_timer` callbacks (HapticManager) run in the esp_timer task; its alarm
ISR stays in IRAM and wakes the task with `vTaskGenericNotifyGiveFromISR` (IRAM). The interrupts that are
IRAM-flagged are IDF's own: the FreeRTOS tick (`SysTickIsrHandler`, `xPortSysTickHandler`, `xTaskIncrementTick`,
`vTaskSwitchContext`, all kept), the esp_timer alarm, the watchdogs, cache errors and panic.

## IRAM code that now calls into flash

A disassembly of `.iram0.text` lists every call from IRAM into flash. Those to FreeRTOS and to what ESP-IDF 6 added:

- `vTaskPriorityDisinheritAfterTimeout` from `xQueueSemaphoreTake`: a mutex take that timed out, task context.
- `vQueueDelete`, `xQueueGetMutexHolder`, `xQueueCreateMutex` from the C library's and esp_log's locks: task context.
- `vEventGroupSetBitsCallback` from `xEventGroupSetBitsFromISR`: its address only; the timer task calls it.
- `flash_mmap_lock_freeze` and `flash_mmap_lock_unfreeze` from the flash driver's `spi1_start` and `spi1_end` (new in
  ESP-IDF 6): the first runs before the cache goes off, the second after it is back on.
- `vApplicationStackOverflowHook` from `vTaskSwitchContext`: only for a task that has overflowed its stack, and not
  while the cache is off, because `vTaskSwitchContext` returns at once while the scheduler is suspended. (The run time
  counter it reads on every switch is on the keep list, for speed.)
- `esp_gpio_is_reserved`, `sleep_rtc_wdt_prepare` and others from the way into sleep: before the cache goes off.
- `xPortCheckValidTCBMem` from `vTaskGetSnapshot`: the panic and core dump paths. Residual risk: a panic raised while
  the cache is off loses its backtrace or core dump, not more.

Checked on the X3 with ESP-IDF 5.5.5 (2026-11-09): 70 page turns in three books and 8 glyph store installs (flash erases and writes)
with buttons, the display BUSY wait and USB serial active: no reset, panic or low-heap line. Boot heap 68,624 ->
79,744 B; chapter builds as fast as master's (the keep list); with the shaper's hottest 8.7 KB in IRAM
on top (perf/shaper-speed), 70,484 B.
