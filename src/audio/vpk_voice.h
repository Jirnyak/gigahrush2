#pragma once

#include "core/math.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct SDL_IOStream;
struct SDL_SharedObject;

namespace giga::audio {

inline constexpr std::uint16_t kVpkFlagVbr = 0x0001u;
inline constexpr std::uint16_t kVpkFlagGenderTagged = 0x0002u;
inline constexpr std::uint16_t kVpkFlagRawPcm16 = 0x0004u;
inline constexpr std::size_t kVpkMaxSpeechSamples = 480000u;

struct VpkClipInfo {
    std::uint64_t clipKey = 0;
    std::uint16_t durationMs = 0;
    std::uint8_t voiceIdx = 0;
    std::uint8_t genderTag = 0;
    std::uint8_t layerIdx = 0;
};

struct VpkPlayMeta {
    vec3 pos{0.0f, 0.0f, 0.0f};
    float sourceDb = 60.0f;
    std::uint32_t actorId = 0u;
    std::uint8_t priority = 0u;
    bool muffled = false;
};

struct VpkReadyClip {
    std::shared_ptr<const std::vector<std::int16_t>> pcm;
    VpkClipInfo info{};
    VpkPlayMeta meta{};
};

std::uint64_t vpk_fnv1a64(const char* utf8Text) noexcept;
float vpk_actor_pitch(std::uint32_t actorId) noexcept;

class VpkVoiceBank {
public:
    VpkVoiceBank() = default;
    ~VpkVoiceBank();
    VpkVoiceBank(const VpkVoiceBank&) = delete;
    VpkVoiceBank& operator=(const VpkVoiceBank&) = delete;

    bool mount_auto(const char* explicitDir, const char* basePathUtf8,
                    const char* lang = "ru");
    int mount_dir(const char* dirUtf8, const char* lang = "ru");
    void shutdown();

    bool ready() const noexcept { return !layers_.empty(); }
    bool has_opus() const noexcept { return opusDec_ != nullptr; }
    bool can_decode() const noexcept { return hasAnyRawPcm_ || opusDec_ != nullptr; }
    std::size_t layer_count() const noexcept { return layers_.size(); }
    std::size_t total_entries() const noexcept;
    std::size_t total_text_mappings() const noexcept;

    bool has_text(const char* utf8Text) const noexcept;
    bool has_key(std::uint64_t clipKey) const noexcept;

    bool enqueue_by_text(const char* utf8Text, const VpkPlayMeta& meta) noexcept;
    bool enqueue_by_key(std::uint64_t clipKey, const VpkPlayMeta& meta) noexcept;

    std::size_t drain_ready(std::vector<VpkReadyClip>& out);
    std::size_t pending_count() const noexcept;
    bool wait_idle(int timeoutMs);

private:
    struct Entry {
        std::uint64_t clipKey = 0;
        std::uint32_t relDataOffset = 0;
        std::uint32_t byteSize = 0;
        std::uint16_t durationMs = 0;
        std::uint8_t voiceIdx = 0;
        std::uint8_t genderTag = 0;
    };

    struct TextMap {
        std::uint64_t textHash = 0;
        std::uint64_t clipKey = 0;
    };

    struct Layer {
        std::string path;
        std::string name;
        std::uint16_t flags = 0;
        std::uint32_t dataOffset = 0;
        std::vector<Entry> entries;
        std::vector<TextMap> textMap;
    };

    struct CacheSlot {
        std::uint64_t clipKey = 0;
        std::uint64_t stamp = 0;
        VpkClipInfo info{};
        std::shared_ptr<const std::vector<std::int16_t>> pcm;
    };

    struct DecodeRequest {
        std::size_t layerIdx = 0;
        std::size_t entryIdx = 0;
        std::uint64_t clipKey = 0;
        VpkPlayMeta meta{};
    };

    struct OpusDecoderOpaque;
    using FnOpusCreate = OpusDecoderOpaque* (*)(std::int32_t fs, int channels, int* error);
    using FnOpusInit = int (*)(OpusDecoderOpaque* st, std::int32_t fs, int channels);
    using FnOpusDecodeFloat = int (*)(OpusDecoderOpaque* st, const unsigned char* data,
                                      std::int32_t len, float* pcm, int frameSize, int decodeFec);
    using FnOpusDestroy = void (*)(OpusDecoderOpaque* st);

    bool mount_file(const std::string& vpkPath, const char* label);
    void load_opus_runtime(const char* basePathUtf8, const char* vpkDirUtf8);
    void start_worker();
    void stop_worker();
    void worker_loop();
    bool find_entry_by_text(std::uint64_t textHash, std::uint32_t actorId,
                            std::size_t& outLayer, std::size_t& outEntry) const noexcept;
    bool find_entry_by_key(std::uint64_t clipKey, std::size_t& outLayer,
                           std::size_t& outEntry) const noexcept;
    bool enqueue_entry(std::size_t layerIdx, std::size_t entryIdx,
                       const VpkPlayMeta& meta) noexcept;
    bool decode_entry_worker(std::size_t layerIdx, std::size_t entryIdx,
                             std::vector<SDL_IOStream*>& layerStreams,
                             std::vector<std::uint8_t>& readBuf,
                             std::vector<std::int16_t>& outPcm, VpkClipInfo& outInfo);
    void push_ready_locked(VpkReadyClip&& clip) noexcept;

    std::vector<Layer> layers_;
    bool hasAnyRawPcm_ = false;

    static constexpr std::size_t kCacheCap = 32u;
    static constexpr std::size_t kReqCap = 32u;
    static constexpr std::size_t kReadyCap = 16u;

    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::condition_variable idleCv_;
    std::thread worker_;
    bool stopFlag_ = false;
    bool workerActive_ = false;
    bool decodingNow_ = false;

    CacheSlot cache_[kCacheCap]{};
    std::uint64_t cacheClock_ = 0;

    DecodeRequest reqQueue_[kReqCap]{};
    std::size_t reqHead_ = 0;
    std::size_t reqCount_ = 0;

    VpkReadyClip readyQueue_[kReadyCap]{};
    std::size_t readyHead_ = 0;
    std::size_t readyCount_ = 0;

    SDL_SharedObject* opusLib_ = nullptr;
    OpusDecoderOpaque* opusDec_ = nullptr;
    FnOpusCreate fnOpusCreate_ = nullptr;
    FnOpusInit fnOpusInit_ = nullptr;
    FnOpusDecodeFloat fnOpusDecodeFloat_ = nullptr;
    FnOpusDestroy fnOpusDestroy_ = nullptr;
};

}
