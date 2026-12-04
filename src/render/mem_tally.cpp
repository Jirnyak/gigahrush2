#include "render/mem_tally.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

namespace giga::gpu {

namespace {

constexpr std::size_t kMemTallyCap = 64;
std::mutex g_memTallyMx;
MemTallyEntry g_memTally[kMemTallyCap];
std::size_t g_memTallyN = 0;
VkDeviceSize g_memTallyTotal = 0;

}

void mem_tally(const char* label, VkDeviceSize bytes) {
    if (label == nullptr) return;  // nullptr — временный staging, в отчёт не идёт
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    g_memTallyTotal += bytes;
    for (std::size_t i = 0; i < g_memTallyN; ++i) {
        if (std::strcmp(g_memTally[i].label, label) == 0) {
            g_memTally[i].bytes += bytes;
            return;
        }
    }
    if (g_memTallyN < kMemTallyCap) {
        MemTallyEntry& e = g_memTally[g_memTallyN++];
        std::snprintf(e.label, sizeof(e.label), "%s", label);
        e.bytes = bytes;
    }
}

void mem_untally(const char* label, VkDeviceSize bytes) {
    if (label == nullptr) return;
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    g_memTallyTotal -= bytes < g_memTallyTotal ? bytes : g_memTallyTotal;
    for (std::size_t i = 0; i < g_memTallyN; ++i)
        if (std::strcmp(g_memTally[i].label, label) == 0) {
            VkDeviceSize& b = g_memTally[i].bytes;
            b -= bytes < b ? bytes : b;
            return;
        }
}

std::size_t mem_tally_snapshot(MemTallyEntry* out, std::size_t cap,
                               VkDeviceSize* totalOut) {
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    if (totalOut) *totalOut = g_memTallyTotal;
    MemTallyEntry tmp[kMemTallyCap];
    for (std::size_t i = 0; i < g_memTallyN; ++i) tmp[i] = g_memTally[i];
    std::sort(tmp, tmp + g_memTallyN,
              [](const MemTallyEntry& a, const MemTallyEntry& b) {
                  return a.bytes > b.bytes;
              });
    const std::size_t n = g_memTallyN < cap ? g_memTallyN : cap;
    for (std::size_t i = 0; i < n; ++i) out[i] = tmp[i];
    return n;
}

}
