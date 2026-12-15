// SPDX-License-Identifier: GPL-3.0-or-later
#include "VoxAv1Job.h"

#ifdef ESP_PLATFORM

#include <Arduino.h>
#include <atomic>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#include "VoxMic.h"   // VoxAudioTask: the shared 16 KB worker
#include "VoxWire.h"

namespace VoxAv1Job {
namespace {

constexpr uint32_t kStackBytes = 24 * 1024;
// The shared worker's stack (VoxMic.cpp). The host measures ~11 KB of decode
// stack at worst; the worker is used when internal RAM has no 24 KB block.
constexpr uint32_t kWorkerStackBytes = 16 * 1024;
// Our own task only while this much is free in one block, so a decode never
// takes the last of what Wi-Fi and BLE need.
constexpr uint32_t kOwnTaskFreeBlock = kStackBytes + 8 * 1024;
// When neither fits nor the worker is free: our own task on a stack the size of
// the worker's (~11 KB used at worst), while one block holds it with a little to
// spare. A busy T-Deck after beta_108 had 22 KB and no free worker, and every
// photo failed with "Not enough internal RAM to start the decoder".
constexpr uint32_t kSmallStackBytes = kWorkerStackBytes;
constexpr uint32_t kSmallTaskFreeBlock = kSmallStackBytes + 4 * 1024;

std::atomic<uint8_t> g_state{kIdle};
uint8_t* g_payload = nullptr;
size_t g_len = 0;
int g_max_side = 1024;
VoxAv1Result g_result = kVoxAv1DecodeFailed;
VoxAv1Image g_img;
Stats g_stats;

uint32_t g_stack_bytes = kStackBytes;

void decodeBody() {
  const uint32_t mhz_before = getCpuFrequencyMhz();
  const bool boosted = mhz_before < 240 && setCpuFrequencyMhz(240);

  const int64_t t0 = esp_timer_get_time();
  voxAv1HeapResetPeak();
  const size_t heap_before = voxAv1HeapInUse();

  size_t obu_len = 0;
  const uint8_t* obus = VoxWire::imageObus(g_payload, g_len, &obu_len);
  g_result = obus ? voxAv1Decode(obus, obu_len, kVoxAv1Rgb565, g_max_side, &g_img) : kVoxAv1BadInput;

  g_stats.decode_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
  g_stats.heap_peak = (uint32_t)(voxAv1HeapPeak() - heap_before);
  g_stats.cpu_mhz = getCpuFrequencyMhz();
  // ESP-IDF reports the high-water mark in bytes.
  // On the worker this is the most its stack has ever held, decode or audio.
  g_stats.stack_used = g_stack_bytes - (uint32_t)uxTaskGetStackHighWaterMark(nullptr);

  // Only undo our own boost: if something else changed the clock meanwhile, leave it.
  if (boosted && getCpuFrequencyMhz() == 240) setCpuFrequencyMhz(mhz_before);

  voxAv1Free(g_payload);
  g_payload = nullptr;
  g_state.store(kDone);
}

void decodeTask(void*) {
  decodeBody();
  vTaskDelete(nullptr);
}

// On the shared worker: at idle priority like our own task (the worker runs
// audio at 3, which would starve the UI for the whole decode).
void decodeOnWorker(void*) {
  // Posted (waiting in the line): it doesn't give way mid-decode.
  VoxAudioTask::holdTurn();
  const UBaseType_t prio = uxTaskPriorityGet(nullptr);
  vTaskPrioritySet(nullptr, tskIDLE_PRIORITY);
  decodeBody();
  vTaskPrioritySet(nullptr, prio);
}

bool startOwnTask(uint32_t stack = kStackBytes) {
  g_stack_bytes = stack;
  return xTaskCreatePinnedToCore(decodeTask, "vox_av1", stack, nullptr, tskIDLE_PRIORITY, nullptr, 0) ==
         pdPASS;
}

bool startOnWorker() {
  g_stack_bytes = kWorkerStackBytes;
  return VoxAudioTask::available() && VoxAudioTask::run(decodeOnWorker, nullptr);
}

}  // namespace

bool start(const uint8_t* payload, size_t len, int max_side) {
  if (!payload || len < 2) return false;
  uint8_t expected = kIdle;
  if (!g_state.compare_exchange_strong(expected, kRunning)) return false;

  g_payload = (uint8_t*)voxAv1Alloc(len);
  if (!g_payload) { g_state.store(kIdle); return false; }
  memcpy(g_payload, payload, len);
  g_len = len;
  g_max_side = max_side;
  g_img = VoxAv1Image{};
  g_stats = Stats{};
  g_result = kVoxAv1DecodeFailed;
  g_stats.internal_largest =
      (uint32_t)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  g_stats.psram_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM);

  // Our own 24 KB task while internal RAM has room for it to spare; otherwise
  // the 16 KB worker made at boot (with Wi-Fi and BLE up, a Pager's largest
  // free block can be 1 KB: "Not enough internal RAM to start the decoder").
  // The worker may be playing a clip: then try our own task anyway.
  g_stats.how = 0;
  bool started = g_stats.internal_largest >= kOwnTaskFreeBlock && startOwnTask();
  if (!started && (started = startOnWorker())) g_stats.how = 1;
  if (!started) started = startOwnTask();
  // Short of a 24 KB block and the worker busy (a clip, an update, the Reader):
  // a 16 KB stack of our own, which is all the worker gives a decode anyway.
  if (!started && g_stats.internal_largest >= kSmallTaskFreeBlock) started = startOwnTask(kSmallStackBytes);
  // Still nothing: wait for the worker, first in line. The photo opens when what
  // it's doing ends, rather than failing now.
  if (!started && VoxAudioTask::exists()) {
    g_stack_bytes = kWorkerStackBytes;
    started = VoxAudioTask::runNext(decodeOnWorker, nullptr);
    // The first-in-line place is taken (a clip someone tapped): join the line
    // behind it. A T-Deck with a 15 KB largest block failed every photo here.
    if (!started) started = VoxAudioTask::post(decodeOnWorker, nullptr);
    g_stats.how = started ? 2 : 4;
  } else if (!started) {
    g_stats.how = 3;
  }
  g_stats.stack_size = g_stack_bytes;
  if (!started) {
    // Not enough internal RAM for the decode stack right now, and the worker is busy.
    voxAv1Free(g_payload);
    g_payload = nullptr;
    g_result = kVoxAv1NoStack;
    g_state.store(kDone);
  }
  return true;
}

State state() { return (State)g_state.load(); }

VoxAv1Result finish(VoxAv1Image* img, Stats* stats) {
  if (g_state.load() != kDone) return kVoxAv1DecodeFailed;
  if (img) *img = g_img;
  else voxAv1Free(g_img.pixels);
  if (stats) *stats = g_stats;
  const VoxAv1Result r = g_result;
  g_img = VoxAv1Image{};
  g_state.store(kIdle);
  return r;
}

}  // namespace VoxAv1Job

#endif  // ESP_PLATFORM
