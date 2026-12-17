#pragma once

#include "app/bloknet_proc.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace giga {

enum class BloknetBoard : std::uint8_t {
    All = 0,
    Bred,
    Samosbor,
    Liquidator,
    Trade,
    Zhek,
    Count
};

struct BloknetPost {
    std::uint32_t id = 0;
    std::uint32_t parentId = 0;
    BloknetBoard board = BloknetBoard::Bred;
    std::string floorTag;
    std::string authorTag;
    std::string title;
    std::string body;
    bool pinned = false;
    bool liveSynth = false;
    bool userAuthored = false;
};

struct BloknetLiveSnap {
    static constexpr std::size_t kMaxChronicleLines = 8;

    int floor = 0;
    std::uint64_t simTick = 0;
    bool samosborWarning = false;
    bool samosborActive = false;
    bool samosborAftermath = false;
    std::uint16_t samosborCount = 0;
    std::uint32_t powerOutages = 0;
    std::uint32_t waterBreaches = 0;
    std::string samosborAlarmText;
    std::array<std::string, kMaxChronicleLines> chronicleLines{};
    std::size_t chronicleCount = 0;
    float psi01 = 1.0f;
    bool safeNoFlicker = false;
    std::uint32_t runSeed = 0x51ed270bu;
    std::array<BloknetProcEvent, BloknetProcInput::kMaxEvents> procEvents{};
    std::size_t procEventCount = 0;
};

enum class BloknetScopeFilter : std::uint8_t {
    All = 0,
    CurrentFloor,
    CluesOnly,
};

struct BloknetUiState {
    bool loaded = false;
    bool loadedFromDisk = false;
    bool composeNewThread = false;
    BloknetScopeFilter scopeFilter = BloknetScopeFilter::All;
    BloknetBoard activeBoard = BloknetBoard::All;
    std::uint32_t selectedThreadId = 0;
    std::uint32_t nextLocalId = 9001;
    char titleInput[128] = {};
    char bodyInput[512] = {};
    std::string statusMsg;
    std::vector<BloknetPost> archivePosts;
    std::vector<BloknetPost> sessionPosts;
};

void bloknet_ensure_loaded(BloknetUiState& state);
void draw_bloknet_panel(BloknetUiState& state, const BloknetLiveSnap& snap);
void draw_bloknet_ui(bool* p_open, BloknetUiState& state,
                     const BloknetLiveSnap& snap);

}
