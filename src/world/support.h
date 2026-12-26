#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace giga {

struct SupportScratch {
    std::vector<std::uint32_t> slots;
    std::vector<std::uint32_t> runs;
    std::vector<std::uint32_t> used;
    std::vector<std::uint32_t> cellSlotKey;
    std::vector<std::uint32_t> cellSlotVal;
    std::vector<std::uint32_t> cellSlotUsed;
    std::vector<std::uint32_t> partFirst;
    std::vector<std::uint16_t> partCount;
    std::vector<std::uint64_t> compWords;
    std::vector<std::uint32_t> nodeQueue;
};

struct SupportCourt {
    struct StoredNode {
        std::uint32_t ci;
        std::uint64_t wv[8];
    };

    std::uint64_t gen = 0;
    std::vector<std::uint32_t> touched;
    SupportScratch small;

    std::vector<std::uint32_t> pending;
    std::size_t pendingHead = 0;
    std::vector<std::uint64_t> pendingBits;
    std::vector<std::uint64_t> acqBits;
    std::uint64_t acqEpoch = ~0ull;
    int phase = 0;
    std::uint32_t seedCell = 0;
    std::uint64_t genAtStart = 0;
    bool retried = false;
    SupportScratch big;
    std::vector<std::uint32_t> vKey;
    std::vector<std::uint32_t> vVal;
    std::vector<std::uint32_t> vUsed;
    std::vector<std::uint32_t> queue;
    std::vector<std::int32_t> qOff;
    std::size_t head = 0;
    std::vector<StoredNode> convert;
    std::size_t convertHead = 0;

    // ключ места атома, у которого твёрдое появилось или ушло: суд смотрит его и шесть соседей
    void touch(std::uint32_t key) {
        ++gen;
        touched.push_back(key);
    }

    void clear() {
        touched.clear();
        pending.clear();
        pendingHead = 0;
        pendingBits.clear();
        acqBits.clear();
        acqEpoch = ~0ull;
        phase = 0;
        queue.clear();
        qOff.clear();
        head = 0;
        convert.clear();
        convertHead = 0;
    }
};

}
