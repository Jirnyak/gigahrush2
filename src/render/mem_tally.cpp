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
VkDeviceSize g_memTallyOverflow = 0;
bool g_memTallyOverflowLogged = false;

void format_key(const char* label, char (&key)[48]) {
    std::snprintf(key, sizeof(key), "%s", label);
}

}

void mem_tally(const char* label, VkDeviceSize bytes) {
    if (label == nullptr || bytes == 0) return;
    char key[48];
    format_key(label, key);
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    g_memTallyTotal += bytes;
    for (std::size_t i = 0; i < g_memTallyN; ++i) {
        if (std::strcmp(g_memTally[i].label, key) == 0) {
            g_memTally[i].bytes += bytes;
            return;
        }
    }
    if (g_memTallyN < kMemTallyCap) {
        MemTallyEntry& e = g_memTally[g_memTallyN++];
        std::memcpy(e.label, key, sizeof(key));
        e.bytes = bytes;
    } else {
        g_memTallyOverflow += bytes;
        if (!g_memTallyOverflowLogged) {
            g_memTallyOverflowLogged = true;
            std::fprintf(stderr,
                         "[vk-mem] mem_tally cap (%zu) reached; tracking '%s' in overflow\n",
                         kMemTallyCap, key);
        }
    }
}

void mem_untally(const char* label, VkDeviceSize bytes) {
    if (label == nullptr || bytes == 0) return;
    char key[48];
    format_key(label, key);
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    for (std::size_t i = 0; i < g_memTallyN; ++i) {
        if (std::strcmp(g_memTally[i].label, key) == 0) {
            VkDeviceSize& b = g_memTally[i].bytes;
            const VkDeviceSize actual = bytes < b ? bytes : b;
            b -= actual;
            g_memTallyTotal -= actual < g_memTallyTotal ? actual : g_memTallyTotal;
            if (b == 0) {
                g_memTally[i] = g_memTally[--g_memTallyN];
            }
            return;
        }
    }
    if (g_memTallyOverflow > 0) {
        const VkDeviceSize actual =
            bytes < g_memTallyOverflow ? bytes : g_memTallyOverflow;
        g_memTallyOverflow -= actual;
        g_memTallyTotal -= actual < g_memTallyTotal ? actual : g_memTallyTotal;
    }
}

std::size_t mem_tally_snapshot(MemTallyEntry* out, std::size_t cap,
                               VkDeviceSize* totalOut) {
    std::lock_guard<std::mutex> lk(g_memTallyMx);
    if (totalOut) *totalOut = g_memTallyTotal;
    if (!out || cap == 0) return 0;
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
