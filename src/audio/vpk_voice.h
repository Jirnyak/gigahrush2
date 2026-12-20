#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct SDL_SharedObject;

namespace giga::audio {

inline constexpr std::uint16_t kVpkFlagVbr = 0x0001u;
inline constexpr std::uint16_t kVpkFlagGenderTagged = 0x0002u;
inline constexpr std::uint16_t kVpkFlagRawPcm16 = 0x0004u;

struct VpkClipInfo {
    std::uint64_t clipKey = 0;
    std::uint16_t durationMs = 0;
    std::uint8_t voiceIdx = 0;
    std::uint8_t genderTag = 0;
    std::uint8_t layerIdx = 0;
};

std::uint64_t vpk_fnv1a64(const char* utf8Text) noexcept;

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
    std::size_t layer_count() const noexcept { return layers_.size(); }
    std::size_t total_entries() const noexcept;
    std::size_t total_text_mappings() const noexcept;

    bool has_text(const char* utf8Text) const noexcept;
    bool has_key(std::uint64_t clipKey) const noexcept;

    bool decode_by_text(const char* utf8Text, std::vector<std::int16_t>& outPcm,
                        VpkClipInfo* outInfo = nullptr);
    bool decode_by_key(std::uint64_t clipKey, std::vector<std::int16_t>& outPcm,
                       VpkClipInfo* outInfo = nullptr);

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
        std::vector<std::int16_t> pcm;
    };

    struct OpusDecoderOpaque;
    using FnOpusCreate = OpusDecoderOpaque* (*)(std::int32_t fs, int channels, int* error);
    using FnOpusInit = int (*)(OpusDecoderOpaque* st, std::int32_t fs, int channels);
    using FnOpusDecodeFloat = int (*)(OpusDecoderOpaque* st, const unsigned char* data,
                                      std::int32_t len, float* pcm, int frameSize, int decodeFec);
    using FnOpusDestroy = void (*)(OpusDecoderOpaque* st);

    bool mount_file(const std::string& vpkPath, const char* label);
    void load_opus_runtime(const char* basePathUtf8, const char* vpkDirUtf8);
    bool find_entry_by_text(std::uint64_t textHash, std::size_t& outLayer,
                            std::size_t& outEntry) const noexcept;
    bool find_entry_by_key(std::uint64_t clipKey, std::size_t& outLayer,
                           std::size_t& outEntry) const noexcept;
    bool decode_entry(std::size_t layerIdx, std::size_t entryIdx,
                      std::vector<std::int16_t>& outPcm, VpkClipInfo* outInfo);

    std::vector<Layer> layers_;
    static constexpr std::size_t kCacheCap = 16u;
    CacheSlot cache_[kCacheCap]{};
    std::uint64_t cacheClock_ = 0;
    std::vector<std::uint8_t> readBuf_;

    SDL_SharedObject* opusLib_ = nullptr;
    OpusDecoderOpaque* opusDec_ = nullptr;
    FnOpusCreate fnOpusCreate_ = nullptr;
    FnOpusInit fnOpusInit_ = nullptr;
    FnOpusDecodeFloat fnOpusDecodeFloat_ = nullptr;
    FnOpusDestroy fnOpusDestroy_ = nullptr;
};

}
