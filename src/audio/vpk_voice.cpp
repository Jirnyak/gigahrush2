#include "audio/vpk_voice.h"
#include "audio/audio_types.h"
#include "audio/dsp_math.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>

namespace giga::audio {

namespace {

constexpr std::uint64_t kFnvOffset = 0xCBF29CE484222325ull;
constexpr std::uint64_t kFnvPrime = 0x100000001B3ull;
constexpr std::size_t kVpkHeaderBytes = 32u;
constexpr std::size_t kVpkEntryBytes = 24u;
constexpr int kOpusMaxFrameSamples = 5760;
constexpr std::uint32_t kMaxClipBytes = 4u * 1024u * 1024u;
constexpr std::int64_t kMaxManifestBytes = 64 * 1024 * 1024;
constexpr std::uint32_t kActorPitchSalt = 0x9E3779B9u;
constexpr float kActorPitchHalfRange = 0.04f;

bool is_ascii_ws(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::uint16_t read_u16_le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) |
                                      (static_cast<std::uint16_t>(p[1]) << 8u));
}

std::uint32_t read_u32_le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

std::uint64_t read_u64_le(const std::uint8_t* p) noexcept {
    return static_cast<std::uint64_t>(read_u32_le(p)) |
           (static_cast<std::uint64_t>(read_u32_le(p + 4u)) << 32u);
}

std::uint32_t crc32_ieee(const std::uint8_t* data, std::size_t len,
                         std::uint32_t init = 0u) noexcept {
    std::uint32_t c = init ^ 0xFFFFFFFFu;
    for (std::size_t i = 0; i < len; ++i) {
        c ^= static_cast<std::uint32_t>(data[i]);
        for (int b = 0; b < 8; ++b) {
            const std::uint32_t mask =
                static_cast<std::uint32_t>(-(static_cast<std::int32_t>(c & 1u)));
            c = (c >> 1u) ^ (0xEDB88320u & mask);
        }
    }
    return c ^ 0xFFFFFFFFu;
}

template <class Fn>
Fn load_sdl_sym(SDL_SharedObject* obj, const char* name) noexcept {
    SDL_FunctionPointer fp = SDL_LoadFunction(obj, name);
    Fn out = nullptr;
    if (fp) std::memcpy(&out, &fp, sizeof(out));
    return out;
}

bool parse_hex_u64(const char* s, std::size_t len, std::uint64_t& out) noexcept {
    if (len < 3u || s[0] != '0' || (s[1] != 'x' && s[1] != 'X')) return false;
    std::uint64_t v = 0;
    for (std::size_t i = 2u; i < len; ++i) {
        const char ch = s[i];
        std::uint64_t d = 0;
        if (ch >= '0' && ch <= '9') d = static_cast<std::uint64_t>(ch - '0');
        else if (ch >= 'a' && ch <= 'f') d = static_cast<std::uint64_t>(10 + (ch - 'a'));
        else if (ch >= 'A' && ch <= 'F') d = static_cast<std::uint64_t>(10 + (ch - 'A'));
        else return false;
        v = (v << 4u) | d;
    }
    out = v;
    return true;
}

bool read_io_exact(SDL_IOStream* io, void* dst, std::size_t bytes) noexcept {
    std::uint8_t* p = static_cast<std::uint8_t*>(dst);
    std::size_t got = 0;
    while (got < bytes) {
        const std::size_t n = SDL_ReadIO(io, p + got, bytes - got);
        if (n == 0u) return false;
        got += n;
    }
    return true;
}

bool parse_json_text_map(const std::string& jsonPath,
                         std::vector<std::pair<std::uint64_t, std::uint64_t>>& outPairs) {
    SDL_IOStream* io = SDL_IOFromFile(jsonPath.c_str(), "rb");
    if (!io) return false;
    const Sint64 fsz = SDL_GetIOSize(io);
    if (fsz <= 0 || fsz > kMaxManifestBytes) {
        SDL_CloseIO(io);
        return false;
    }
    std::string buf(static_cast<std::size_t>(fsz), '\0');
    const bool ok = read_io_exact(io, buf.data(), buf.size());
    SDL_CloseIO(io);
    if (!ok) return false;

    const std::size_t sec = buf.find("\"by_text_hash\"");
    if (sec == std::string::npos) return false;
    std::size_t pos = buf.find('{', sec + 14u);
    if (pos == std::string::npos) return false;
    ++pos;

    const std::size_t n = buf.size();
    while (pos < n) {
        while (pos < n &&
               (is_ascii_ws(static_cast<unsigned char>(buf[pos])) || buf[pos] == ','))
            ++pos;
        if (pos >= n || buf[pos] == '}') break;
        if (buf[pos] != '"') break;
        const std::size_t kStart = pos + 1u;
        const std::size_t kEnd = buf.find('"', kStart);
        if (kEnd == std::string::npos) break;
        std::uint64_t textHash = 0;
        const bool keyOk = parse_hex_u64(buf.data() + kStart, kEnd - kStart, textHash);
        const std::size_t objOpen = buf.find('{', kEnd + 1u);
        if (objOpen == std::string::npos) break;
        const std::size_t objClose = buf.find('}', objOpen + 1u);
        if (objClose == std::string::npos) break;
        if (keyOk) {
            const std::size_t ck = buf.find("\"clip_key\"", objOpen + 1u);
            if (ck != std::string::npos && ck < objClose) {
                const std::size_t q1 = buf.find('"', ck + 10u);
                if (q1 != std::string::npos && q1 < objClose) {
                    const std::size_t q2 = buf.find('"', q1 + 1u);
                    if (q2 != std::string::npos && q2 < objClose) {
                        std::uint64_t clipKey = 0;
                        if (parse_hex_u64(buf.data() + q1 + 1u, q2 - q1 - 1u, clipKey)) {
                            outPairs.emplace_back(textHash, clipKey);
                        }
                    }
                }
            }
        }
        pos = objClose + 1u;
    }
    return !outPairs.empty();
}

std::string join_path(const std::string& dir, const std::string& rel) {
    if (dir.empty()) return rel;
    const char back = dir.back();
    if (back == '/' || back == '\\') return dir + rel;
    return dir + "/" + rel;
}

}

std::uint64_t vpk_fnv1a64(const char* utf8Text) noexcept {
    if (!utf8Text) return 0u;
    const std::uint8_t* p = reinterpret_cast<const std::uint8_t*>(utf8Text);
    std::size_t len = std::strlen(utf8Text);
    while (len > 0u && is_ascii_ws(*p)) {
        ++p;
        --len;
    }
    while (len > 0u && is_ascii_ws(p[len - 1u])) --len;
    std::uint64_t h = kFnvOffset;
    for (std::size_t i = 0; i < len; ++i) {
        h ^= static_cast<std::uint64_t>(static_cast<std::uint8_t>(p[i]));
        h *= kFnvPrime;
    }
    return h;
}

float vpk_actor_pitch(std::uint32_t actorId) noexcept {
    if (actorId == 0u) return 1.0f;
    std::uint32_t state = actorId ^ kActorPitchSalt;
    const float u = splitmix32_fsym(state);
    return 1.0f + u * kActorPitchHalfRange;
}

VpkVoiceBank::~VpkVoiceBank() {
    shutdown();
}

void VpkVoiceBank::start_worker() {
    if (workerActive_) return;
    stopFlag_ = false;
    workerActive_ = true;
    worker_ = std::thread([this]() { worker_loop(); });
}

void VpkVoiceBank::stop_worker() {
    if (workerActive_) {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            stopFlag_ = true;
        }
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
        workerActive_ = false;
    }
}

void VpkVoiceBank::shutdown() {
    stop_worker();
    {
        std::lock_guard<std::mutex> lock(mtx_);
        for (CacheSlot& s : cache_) {
            s.clipKey = 0;
            s.stamp = 0;
            s.pcm.reset();
        }
        cacheClock_ = 0;
        reqHead_ = 0;
        reqCount_ = 0;
        for (VpkReadyClip& r : readyQueue_) r.pcm.reset();
        readyHead_ = 0;
        readyCount_ = 0;
        decodingNow_ = false;
    }
    layers_.clear();
    hasAnyRawPcm_ = false;
    if (opusDec_ && fnOpusDestroy_) {
        fnOpusDestroy_(opusDec_);
        opusDec_ = nullptr;
    }
    if (opusLib_) {
        SDL_UnloadObject(opusLib_);
        opusLib_ = nullptr;
    }
    fnOpusCreate_ = nullptr;
    fnOpusInit_ = nullptr;
    fnOpusDecodeFloat_ = nullptr;
    fnOpusDestroy_ = nullptr;
}

void VpkVoiceBank::load_opus_runtime(const char* basePathUtf8, const char* vpkDirUtf8) {
    if (opusDec_) return;
    std::vector<std::string> candidates;
    if (const char* envLib = SDL_getenv("GIGA_OPUS_LIB"); envLib && *envLib)
        candidates.emplace_back(envLib);
    const char* libNames[] = {
#if defined(_WIN32)
        "opus.dll", "libopus-0.dll", "libopus.dll"
#elif defined(__APPLE__)
        "libopus.0.dylib", "libopus.dylib"
#else
        "libopus.so.0", "libopus.so"
#endif
    };
    if (basePathUtf8 && *basePathUtf8) {
        for (const char* n : libNames) candidates.push_back(join_path(basePathUtf8, n));
    }
    if (vpkDirUtf8 && *vpkDirUtf8) {
        for (const char* n : libNames) candidates.push_back(join_path(vpkDirUtf8, n));
    }
    for (const char* n : libNames) candidates.emplace_back(n);
#if defined(__APPLE__)
    candidates.emplace_back("/opt/homebrew/lib/libopus.dylib");
    candidates.emplace_back("/usr/local/lib/libopus.dylib");
#endif
    for (const std::string& cand : candidates) {
        SDL_SharedObject* obj = SDL_LoadObject(cand.c_str());
        if (!obj) continue;
        FnOpusCreate fCreate = load_sdl_sym<FnOpusCreate>(obj, "opus_decoder_create");
        FnOpusInit fInit = load_sdl_sym<FnOpusInit>(obj, "opus_decoder_init");
        FnOpusDecodeFloat fDec = load_sdl_sym<FnOpusDecodeFloat>(obj, "opus_decode_float");
        FnOpusDestroy fDes = load_sdl_sym<FnOpusDestroy>(obj, "opus_decoder_destroy");
        if (!fCreate || !fDec || !fDes) {
            SDL_UnloadObject(obj);
            continue;
        }
        int err = 0;
        OpusDecoderOpaque* dec =
            fCreate(static_cast<std::int32_t>(kAudioSampleRate), 1, &err);
        if (!dec || err != 0) {
            if (dec) fDes(dec);
            SDL_UnloadObject(obj);
            continue;
        }
        opusLib_ = obj;
        opusDec_ = dec;
        fnOpusCreate_ = fCreate;
        fnOpusInit_ = fInit;
        fnOpusDecodeFloat_ = fDec;
        fnOpusDestroy_ = fDes;
        std::fprintf(stderr, "[voice] libopus loaded: %s\n", cand.c_str());
        return;
    }
}

bool VpkVoiceBank::mount_file(const std::string& vpkPath, const char* label) {
    SDL_IOStream* io = SDL_IOFromFile(vpkPath.c_str(), "rb");
    if (!io) return false;
    const Sint64 fileSize = SDL_GetIOSize(io);
    if (fileSize < static_cast<Sint64>(kVpkHeaderBytes)) {
        SDL_CloseIO(io);
        return false;
    }
    std::uint8_t hdr[kVpkHeaderBytes]{};
    if (!read_io_exact(io, hdr, kVpkHeaderBytes)) {
        SDL_CloseIO(io);
        return false;
    }
    if (std::memcmp(hdr, "GH2VPK1\0", 8u) != 0) {
        SDL_CloseIO(io);
        return false;
    }
    const std::uint16_t version = read_u16_le(hdr + 8u);
    const std::uint16_t flags = read_u16_le(hdr + 10u);
    const std::uint32_t entryCount = read_u32_le(hdr + 16u);
    const std::uint32_t indexOffset = read_u32_le(hdr + 20u);
    const std::uint32_t dataOffset = read_u32_le(hdr + 24u);
    const std::uint32_t wantCrc = read_u32_le(hdr + 28u);
    const std::uint64_t indexBytes = static_cast<std::uint64_t>(entryCount) * kVpkEntryBytes;
    if (version != 1u || indexOffset < kVpkHeaderBytes ||
        static_cast<std::uint64_t>(indexOffset) + indexBytes > dataOffset ||
        static_cast<Sint64>(dataOffset) > fileSize) {
        SDL_CloseIO(io);
        return false;
    }

    if (SDL_SeekIO(io, static_cast<Sint64>(indexOffset), SDL_IO_SEEK_SET) < 0) {
        SDL_CloseIO(io);
        return false;
    }
    std::vector<std::uint8_t> rawIndex(static_cast<std::size_t>(indexBytes));
    if (indexBytes > 0u && !read_io_exact(io, rawIndex.data(), rawIndex.size())) {
        SDL_CloseIO(io);
        return false;
    }
    SDL_CloseIO(io);

    std::uint8_t hdrNoCrc[kVpkHeaderBytes]{};
    std::memcpy(hdrNoCrc, hdr, kVpkHeaderBytes);
    hdrNoCrc[28] = hdrNoCrc[29] = hdrNoCrc[30] = hdrNoCrc[31] = 0u;
    std::uint32_t crc = crc32_ieee(hdrNoCrc, kVpkHeaderBytes, 0u);
    if (!rawIndex.empty()) crc = crc32_ieee(rawIndex.data(), rawIndex.size(), crc);
    if (crc != wantCrc) {
        std::fprintf(stderr, "[voice] %s: CRC32 mismatch (%08X != %08X), skipped\n",
                     vpkPath.c_str(), crc, wantCrc);
        return false;
    }

    Layer layer;
    layer.path = vpkPath;
    layer.name = label ? label : vpkPath;
    layer.flags = flags;
    layer.dataOffset = dataOffset;
    layer.entries.resize(entryCount);
    for (std::uint32_t i = 0; i < entryCount; ++i) {
        const std::uint8_t* e = rawIndex.data() + static_cast<std::size_t>(i) * kVpkEntryBytes;
        Entry& dst = layer.entries[i];
        dst.clipKey = read_u64_le(e + 0u);
        dst.relDataOffset = read_u32_le(e + 8u);
        dst.byteSize = read_u32_le(e + 12u);
        dst.durationMs = read_u16_le(e + 16u);
        dst.voiceIdx = e[18];
        dst.genderTag = e[19];
    }
    if (!std::is_sorted(layer.entries.begin(), layer.entries.end(),
                        [](const Entry& a, const Entry& b) { return a.clipKey < b.clipKey; })) {
        std::sort(layer.entries.begin(), layer.entries.end(),
                  [](const Entry& a, const Entry& b) { return a.clipKey < b.clipKey; });
    }

    std::vector<std::pair<std::uint64_t, std::uint64_t>> pairs;
    if (parse_json_text_map(vpkPath + ".json", pairs)) {
        layer.textMap.reserve(pairs.size());
        for (const auto& kv : pairs) layer.textMap.push_back(TextMap{kv.first, kv.second});
        std::sort(layer.textMap.begin(), layer.textMap.end(),
                  [](const TextMap& a, const TextMap& b) { return a.textHash < b.textHash; });
    }

    if ((flags & kVpkFlagRawPcm16) != 0u) hasAnyRawPcm_ = true;
    std::fprintf(stderr, "[voice] mounted %s (%zu clips, %zu text keys)\n",
                 layer.name.c_str(), layer.entries.size(), layer.textMap.size());
    layers_.push_back(std::move(layer));
    return true;
}

int VpkVoiceBank::mount_dir(const char* dirUtf8, const char* lang) {
    if (!dirUtf8 || !*dirUtf8) return 0;
    const std::string l = (lang && *lang) ? std::string(lang) : std::string("ru");
    const std::string dir(dirUtf8);
    const std::string names[4] = {
        "voice_reactive_v5_" + l + ".vpk",
        "voice_unique_v3_" + l + ".vpk",
        "voice_" + l + "_v2.vpk",
        "voice_" + l + ".vpk",
    };
    int mounted = 0;
    for (int i = 0; i < 4; ++i) {
        if (i == 3 && mounted > 0) break;
        if (mount_file(join_path(dir, names[i]), names[i].c_str())) ++mounted;
    }
    return mounted;
}

bool VpkVoiceBank::mount_auto(const char* explicitDir, const char* basePathUtf8,
                              const char* lang) {
    shutdown();
    std::vector<std::string> dirs;
    if (const char* envDir = SDL_getenv("GIGA_VOICEPACK_DIR"); envDir && *envDir)
        dirs.emplace_back(envDir);
    if (explicitDir && *explicitDir) dirs.emplace_back(explicitDir);
    if (basePathUtf8 && *basePathUtf8) {
        dirs.push_back(join_path(basePathUtf8, "data/voicepacks"));
        dirs.push_back(join_path(basePathUtf8, "voicepacks"));
    }
    dirs.emplace_back("data/voicepacks");
    dirs.emplace_back("voicepacks");

    std::string chosenDir;
    for (const std::string& d : dirs) {
        if (mount_dir(d.c_str(), lang) > 0) {
            chosenDir = d;
            break;
        }
    }
    if (layers_.empty()) {
        std::fprintf(stderr, "[voice] GH2VPK1 voicepacks not found — speech silent\n");
        return false;
    }
    load_opus_runtime(basePathUtf8, chosenDir.c_str());
    if (!can_decode()) {
        std::fprintf(stderr,
                     "[voice] %zu packs (%zu clips) mounted, libopus missing (set GIGA_OPUS_LIB "
                     "or place opus.dll beside exe)\n",
                     layers_.size(), total_entries());
        return false;
    }
    start_worker();
    return true;
}

std::size_t VpkVoiceBank::total_entries() const noexcept {
    std::size_t n = 0;
    for (const Layer& l : layers_) n += l.entries.size();
    return n;
}

std::size_t VpkVoiceBank::total_text_mappings() const noexcept {
    std::size_t n = 0;
    for (const Layer& l : layers_) n += l.textMap.size();
    return n;
}

bool VpkVoiceBank::find_entry_by_key(std::uint64_t clipKey, std::size_t& outLayer,
                                     std::size_t& outEntry) const noexcept {
    for (std::size_t li = 0; li < layers_.size(); ++li) {
        const auto& entries = layers_[li].entries;
        const auto it = std::lower_bound(
            entries.begin(), entries.end(), clipKey,
            [](const Entry& e, std::uint64_t k) { return e.clipKey < k; });
        if (it != entries.end() && it->clipKey == clipKey) {
            outLayer = li;
            outEntry = static_cast<std::size_t>(it - entries.begin());
            return true;
        }
    }
    return false;
}

bool VpkVoiceBank::find_entry_by_text(std::uint64_t textHash, std::uint32_t actorId,
                                      std::size_t& outLayer,
                                      std::size_t& outEntry) const noexcept {
    for (std::size_t li = 0; li < layers_.size(); ++li) {
        const Layer& l = layers_[li];
        const auto itLo = std::lower_bound(
            l.textMap.begin(), l.textMap.end(), textHash,
            [](const TextMap& m, std::uint64_t h) { return m.textHash < h; });
        if (itLo != l.textMap.end() && itLo->textHash == textHash) {
            auto itHi = itLo;
            while (itHi != l.textMap.end() && itHi->textHash == textHash) ++itHi;
            const std::size_t span = static_cast<std::size_t>(itHi - itLo);
            const std::size_t pick = span > 1u ? (static_cast<std::size_t>(actorId) % span) : 0u;
            const std::uint64_t targetKey = (itLo + static_cast<std::ptrdiff_t>(pick))->clipKey;
            const auto it = std::lower_bound(
                l.entries.begin(), l.entries.end(), targetKey,
                [](const Entry& e, std::uint64_t k) { return e.clipKey < k; });
            if (it != l.entries.end() && it->clipKey == targetKey) {
                outLayer = li;
                outEntry = static_cast<std::size_t>(it - l.entries.begin());
                return true;
            }
        }
        const auto itDirect = std::lower_bound(
            l.entries.begin(), l.entries.end(), textHash,
            [](const Entry& e, std::uint64_t k) { return e.clipKey < k; });
        if (itDirect != l.entries.end() && itDirect->clipKey == textHash) {
            outLayer = li;
            outEntry = static_cast<std::size_t>(itDirect - l.entries.begin());
            return true;
        }
    }
    return false;
}

bool VpkVoiceBank::has_key(std::uint64_t clipKey) const noexcept {
    std::size_t li = 0;
    std::size_t ei = 0;
    return find_entry_by_key(clipKey, li, ei);
}

bool VpkVoiceBank::has_text(const char* utf8Text) const noexcept {
    if (!utf8Text || !*utf8Text) return false;
    std::size_t li = 0;
    std::size_t ei = 0;
    return find_entry_by_text(vpk_fnv1a64(utf8Text), 0u, li, ei);
}

void VpkVoiceBank::push_ready_locked(VpkReadyClip&& clip) noexcept {
    if (readyCount_ == kReadyCap) {
        readyQueue_[readyHead_] = std::move(clip);
        readyHead_ = (readyHead_ + 1u) % kReadyCap;
        return;
    }
    const std::size_t tail = (readyHead_ + readyCount_) % kReadyCap;
    readyQueue_[tail] = std::move(clip);
    ++readyCount_;
}

bool VpkVoiceBank::enqueue_entry(std::size_t layerIdx, std::size_t entryIdx,
                                 const VpkPlayMeta& meta) noexcept {
    if (layerIdx >= layers_.size()) return false;
    const Layer& layer = layers_[layerIdx];
    if (entryIdx >= layer.entries.size()) return false;
    const bool rawPcm = (layer.flags & kVpkFlagRawPcm16) != 0u;
    if (!rawPcm && (!opusDec_ || !fnOpusDecodeFloat_)) return false;
    const Entry& e = layer.entries[entryIdx];
    if (e.byteSize == 0u || e.byteSize > kMaxClipBytes) return false;

    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        for (CacheSlot& s : cache_) {
            if (s.clipKey == e.clipKey && s.pcm) {
                s.stamp = ++cacheClock_;
                VpkReadyClip ready;
                ready.pcm = s.pcm;
                ready.info = s.info;
                ready.meta = meta;
                push_ready_locked(std::move(ready));
                return true;
            }
        }
        if (!workerActive_) return false;
        DecodeRequest req;
        req.layerIdx = layerIdx;
        req.entryIdx = entryIdx;
        req.clipKey = e.clipKey;
        req.meta = meta;
        if (reqCount_ == kReqCap) {
            reqQueue_[reqHead_] = req;
            reqHead_ = (reqHead_ + 1u) % kReqCap;
        } else {
            const std::size_t tail = (reqHead_ + reqCount_) % kReqCap;
            reqQueue_[tail] = req;
            ++reqCount_;
        }
        notify = true;
    }
    if (notify) cv_.notify_one();
    return true;
}

bool VpkVoiceBank::enqueue_by_key(std::uint64_t clipKey, const VpkPlayMeta& meta) noexcept {
    if (!can_decode()) return false;
    std::size_t li = 0;
    std::size_t ei = 0;
    if (!find_entry_by_key(clipKey, li, ei)) return false;
    return enqueue_entry(li, ei, meta);
}

bool VpkVoiceBank::enqueue_by_text(const char* utf8Text, const VpkPlayMeta& meta) noexcept {
    if (!can_decode() || !utf8Text || !*utf8Text) return false;
    std::size_t li = 0;
    std::size_t ei = 0;
    if (!find_entry_by_text(vpk_fnv1a64(utf8Text), meta.actorId, li, ei)) return false;
    return enqueue_entry(li, ei, meta);
}

std::size_t VpkVoiceBank::drain_ready(std::vector<VpkReadyClip>& out) {
    std::lock_guard<std::mutex> lock(mtx_);
    const std::size_t n = readyCount_;
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t idx = (readyHead_ + i) % kReadyCap;
        out.push_back(std::move(readyQueue_[idx]));
        readyQueue_[idx].pcm.reset();
    }
    readyHead_ = 0;
    readyCount_ = 0;
    return n;
}

std::size_t VpkVoiceBank::pending_count() const noexcept {
    std::lock_guard<std::mutex> lock(mtx_);
    return reqCount_ + (decodingNow_ ? 1u : 0u);
}

bool VpkVoiceBank::wait_idle(int timeoutMs) {
    std::unique_lock<std::mutex> lock(mtx_);
    return idleCv_.wait_for(
        lock, std::chrono::milliseconds(timeoutMs),
        [this]() { return reqCount_ == 0u && !decodingNow_; });
}

bool VpkVoiceBank::decode_entry_worker(std::size_t layerIdx, std::size_t entryIdx,
                                       std::vector<SDL_IOStream*>& layerStreams,
                                       std::vector<std::uint8_t>& readBuf,
                                       std::vector<std::int16_t>& outPcm,
                                       VpkClipInfo& outInfo) {
    outPcm.clear();
    if (layerIdx >= layers_.size()) return false;
    const Layer& layer = layers_[layerIdx];
    if (entryIdx >= layer.entries.size()) return false;
    const Entry& e = layer.entries[entryIdx];
    const bool rawPcm = (layer.flags & kVpkFlagRawPcm16) != 0u;
    if (!rawPcm && (!opusDec_ || !fnOpusDecodeFloat_)) return false;
    if (e.byteSize == 0u || e.byteSize > kMaxClipBytes) return false;

    if (!layerStreams[layerIdx]) {
        layerStreams[layerIdx] = SDL_IOFromFile(layer.path.c_str(), "rb");
        if (!layerStreams[layerIdx]) return false;
    }
    SDL_IOStream* io = layerStreams[layerIdx];
    const Sint64 seekPos =
        static_cast<Sint64>(layer.dataOffset) + static_cast<Sint64>(e.relDataOffset);
    if (SDL_SeekIO(io, seekPos, SDL_IO_SEEK_SET) < 0) return false;
    readBuf.resize(e.byteSize);
    if (!read_io_exact(io, readBuf.data(), e.byteSize)) return false;

    if (rawPcm) {
        const std::size_t n =
            std::min<std::size_t>(e.byteSize / sizeof(std::int16_t), kVpkMaxSpeechSamples);
        outPcm.resize(n);
        std::memcpy(outPcm.data(), readBuf.data(), n * sizeof(std::int16_t));
    } else {
        if (readBuf.size() >= 4u && std::memcmp(readBuf.data(), "OggS", 4u) == 0) return false;
        if (fnOpusInit_) {
            (void)fnOpusInit_(opusDec_, static_cast<std::int32_t>(kAudioSampleRate), 1);
        }
        float tmp[kOpusMaxFrameSamples];
        std::size_t pos = 0;
        const std::size_t total = readBuf.size();
        outPcm.reserve(std::min<std::size_t>(
            static_cast<std::size_t>(e.durationMs) * 48u + 4096u, kVpkMaxSpeechSamples));
        while (pos + 2u <= total && outPcm.size() < kVpkMaxSpeechSamples) {
            const std::uint16_t pktLen = read_u16_le(readBuf.data() + pos);
            pos += 2u;
            if (pktLen == 0u || pos + pktLen > total) break;
            const int decoded = fnOpusDecodeFloat_(
                opusDec_, readBuf.data() + pos, static_cast<std::int32_t>(pktLen),
                tmp, kOpusMaxFrameSamples, 0);
            pos += pktLen;
            if (decoded <= 0) continue;
            const std::size_t take = std::min<std::size_t>(
                static_cast<std::size_t>(decoded), kVpkMaxSpeechSamples - outPcm.size());
            const std::size_t oldSz = outPcm.size();
            outPcm.resize(oldSz + take);
            for (std::size_t s = 0; s < take; ++s) {
                const float x = std::clamp(tmp[s], -1.0f, 1.0f);
                outPcm[oldSz + s] = static_cast<std::int16_t>(std::lrintf(x * 32767.0f));
            }
        }
    }

    if (outPcm.empty()) return false;
    outInfo.clipKey = e.clipKey;
    outInfo.durationMs = e.durationMs;
    outInfo.voiceIdx = e.voiceIdx;
    outInfo.genderTag = e.genderTag;
    outInfo.layerIdx = static_cast<std::uint8_t>(layerIdx);
    return true;
}

void VpkVoiceBank::worker_loop() {
    std::vector<SDL_IOStream*> layerStreams(layers_.size(), nullptr);
    std::vector<std::uint8_t> readBuf;
    readBuf.reserve(65536u);

    for (;;) {
        DecodeRequest req{};
        std::shared_ptr<const std::vector<std::int16_t>> cachedPcm;
        VpkClipInfo cachedInfo{};
        {
            std::unique_lock<std::mutex> lock(mtx_);
            cv_.wait(lock, [this]() { return stopFlag_ || reqCount_ > 0u; });
            if (stopFlag_) break;
            req = reqQueue_[reqHead_];
            reqHead_ = (reqHead_ + 1u) % kReqCap;
            --reqCount_;
            for (CacheSlot& s : cache_) {
                if (s.clipKey == req.clipKey && s.pcm) {
                    s.stamp = ++cacheClock_;
                    cachedPcm = s.pcm;
                    cachedInfo = s.info;
                    break;
                }
            }
            if (cachedPcm) {
                VpkReadyClip ready;
                ready.pcm = std::move(cachedPcm);
                ready.info = cachedInfo;
                ready.meta = req.meta;
                push_ready_locked(std::move(ready));
                if (reqCount_ == 0u) idleCv_.notify_all();
                continue;
            }
            decodingNow_ = true;
        }

        auto pcm = std::make_shared<std::vector<std::int16_t>>();
        VpkClipInfo info{};
        const bool ok = decode_entry_worker(req.layerIdx, req.entryIdx, layerStreams,
                                            readBuf, *pcm, info);

        {
            std::lock_guard<std::mutex> lock(mtx_);
            decodingNow_ = false;
            if (ok && !stopFlag_) {
                std::size_t victim = 0;
                for (std::size_t i = 1; i < kCacheCap; ++i) {
                    if (cache_[i].stamp < cache_[victim].stamp) victim = i;
                }
                std::shared_ptr<const std::vector<std::int16_t>> sharedPcm = std::move(pcm);
                cache_[victim].clipKey = info.clipKey;
                cache_[victim].stamp = ++cacheClock_;
                cache_[victim].info = info;
                cache_[victim].pcm = sharedPcm;

                VpkReadyClip ready;
                ready.pcm = std::move(sharedPcm);
                ready.info = info;
                ready.meta = req.meta;
                push_ready_locked(std::move(ready));
            }
            if (reqCount_ == 0u) idleCv_.notify_all();
        }
    }

    for (SDL_IOStream* io : layerStreams) {
        if (io) SDL_CloseIO(io);
    }
}

}
