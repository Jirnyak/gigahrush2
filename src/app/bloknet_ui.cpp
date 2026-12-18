#include "app/bloknet_ui.h"

#include "app/app_paths.h"
#include "game/floor_kind.h"
#include "render/crt_style.h"
#include "render/imgui_layer.h"

#include <SDL3/SDL.h>
#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace giga {

namespace {

constexpr std::size_t kMaxTsvBytes = 4u * 1024u * 1024u;
constexpr int thread_floor_lo() noexcept {
    int lo = game::kFloorClaims[0].number;
    for (const game::FloorClaimRow& r : game::kFloorClaims)
        if (r.number < lo) lo = r.number;
    return lo;
}
constexpr int thread_floor_hi() noexcept {
    int hi = game::kFloorClaims[0].number;
    for (const game::FloorClaimRow& r : game::kFloorClaims)
        if (r.number > hi) hi = r.number;
    return hi;
}
constexpr int kThreadFloorLo = thread_floor_lo();
constexpr int kThreadFloorHi = thread_floor_hi();
constexpr int kThreadFloorNone = kThreadFloorHi + 1;
constexpr const char* kLoreRelDir = "assets/lore";
constexpr const char* kBoardTsvFile = "bloknet_board.tsv";
constexpr const char* kFeedTsvFile = "bloknet_feed.tsv";
constexpr const char* kUserPostsSidecarFile = "bloknet_posts.tsv";

std::string user_posts_sidecar_path() {
    const app::AppPaths p = app::app_paths();
    const std::string& base = !p.prefDir.empty() ? p.prefDir : p.saveDir;
    if (base.empty()) return {};
    std::string out = base;
    if (out.back() != '/' && out.back() != '\\') out.push_back('/');
    out += kUserPostsSidecarFile;
    return out;
}

std::string escape_tsv_field(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() + 8u);
    for (char ch : raw) {
        if (ch == '\r') continue;
        if (ch == '\n') {
            out += "\\n";
        } else if (ch == '\t') {
            out.push_back(' ');
        } else {
            out.push_back(ch);
        }
    }
    return out;
}

int psi_stage_of(float psi01) noexcept {
    if (psi01 < 0.30f) return 2;
    if (psi01 < 0.50f) return 1;
    return 0;
}

enum class FeedEntryKind : std::uint8_t {
    Lore = 0,
    Fallback,
    SamosborActiveAlarm,
    SamosborActiveDefault,
    SamosborWarningAlarm,
    SamosborWarningDefault,
    SamosborAftermathAlarm,
    SamosborAftermathDefault,
    PowerOutage,
    WaterBreach,
    ChronicleOp,
    ChronicleReply,
    SamosborSurvived,
};

struct FeedTemplate {
    std::uint32_t id = 0;
    std::uint32_t parentId = 0;
    std::uint32_t minSeverity = 0;
    BloknetBoard board = BloknetBoard::Bred;
    FeedEntryKind kind = FeedEntryKind::Lore;
    std::string floorTag;
    std::string authorTag;
    std::string title;
    std::string body;
};

struct BoardArchiveCache {
    bool initialized = false;
    bool loadedFromDisk = false;
    std::uint32_t maxId = 0;
    std::vector<BloknetPost> posts;
};

struct FeedArchiveCache {
    bool initialized = false;
    bool loadedFromDisk = false;
    std::uint32_t maxId = 0;
    std::vector<BloknetPost> lorePosts;
    std::vector<BloknetPost> fallbackPosts;
    std::vector<FeedTemplate> liveTemplates;
};

struct LiveTemplateVars {
    int floor = 0;
    std::string_view floorTag;
    std::uint32_t count = 0;
    std::uint32_t powerOutages = 0;
    std::uint32_t waterBreaches = 0;
    std::uint16_t samosborCount = 0;
    std::uint32_t opId = 0;
    std::string_view alarmText;
    std::string_view chronicle0;
    std::string_view chronicleLine;
};

struct BloknetViewCache {
    bool valid = false;
    std::size_t archiveCount = 0;
    std::size_t sessionCount = 0;
    std::uint64_t liveGen = 0;
    int floor = -9999;
    BloknetBoard activeBoard = BloknetBoard::All;
    BloknetScopeFilter scopeFilter = BloknetScopeFilter::All;
    std::size_t boardThreads[static_cast<std::size_t>(BloknetBoard::Count)] = {};
    std::size_t allThreads = 0;
    std::size_t thisFloorThreads = 0;
    std::size_t clueThreads = 0;
    std::vector<const BloknetPost*> allPosts;
    std::vector<const BloknetPost*> ops;
    std::vector<std::size_t> opReplyCounts;
    std::uint32_t cachedRepliesFor = 0;
    std::vector<const BloknetPost*> replies;
};

struct LiveSnapCache {
    bool initialized = false;
    std::uint64_t generation = 0;
    std::uint64_t procDirtyKey = 0;
    BloknetLiveSnap prev{};
    std::vector<BloknetPost> posts;
    std::string summaryText;
};

BloknetBoard map_proc_board(BloknetProcBoard b) noexcept {
    switch (b) {
    case BloknetProcBoard::Bred:       return BloknetBoard::Bred;
    case BloknetProcBoard::Samosbor:   return BloknetBoard::Samosbor;
    case BloknetProcBoard::Liquidator: return BloknetBoard::Liquidator;
    case BloknetProcBoard::Trade:      return BloknetBoard::Trade;
    case BloknetProcBoard::Zhek:       return BloknetBoard::Zhek;
    case BloknetProcBoard::Any:
    case BloknetProcBoard::Count:      break;
    }
    return BloknetBoard::Bred;
}

BloknetProcInput make_proc_input(const BloknetLiveSnap& snap) {
    BloknetProcInput in{};
    in.runSeed = snap.runSeed;
    in.currentFloor = snap.floor;
    in.simTick = snap.simTick;
    in.samosborWarning = snap.samosborWarning;
    in.samosborActive = snap.samosborActive;
    in.samosborAftermath = snap.samosborAftermath;
    in.samosborCount = snap.samosborCount;
    in.powerOutages = snap.powerOutages;
    in.waterBreaches = snap.waterBreaches;
    in.psi01 = snap.psi01;
    const std::size_t nEv =
        std::min(snap.procEventCount, BloknetProcInput::kMaxEvents);
    in.eventCount = nEv;
    for (std::size_t i = 0u; i < nEv; ++i) {
        in.events[i] = snap.procEvents[i];
    }
    return in;
}

const char* board_code(BloknetBoard b) {
    switch (b) {
    case BloknetBoard::Bred:       return "/b/";
    case BloknetBoard::Samosbor:   return "/sam/";
    case BloknetBoard::Liquidator: return "/liq/";
    case BloknetBoard::Trade:      return "/trd/";
    case BloknetBoard::Zhek:       return "/zhek/";
    case BloknetBoard::All:
    case BloknetBoard::Count:      break;
    }
    return "/all/";
}

const char* board_name(BloknetBoard b) {
    switch (b) {
    case BloknetBoard::Bred:       return "КУРИЛКА";
    case BloknetBoard::Samosbor:   return "САМОСБОР";
    case BloknetBoard::Liquidator: return "ЛИКВИДАТОРЫ";
    case BloknetBoard::Trade:      return "БАРАХОЛКА";
    case BloknetBoard::Zhek:       return "ХОЗЧАСТЬ";
    case BloknetBoard::All:
    case BloknetBoard::Count:      break;
    }
    return "ВСЕ";
}

void format_board_tab(std::size_t keyNum, BloknetBoard b, std::size_t threads,
                      char* buf, std::size_t cap) {
    if (b == BloknetBoard::All)
        std::snprintf(buf, cap, "[%zu · ВСЕ · %zu]", keyNum, threads);
    else
        std::snprintf(buf, cap, "[%zu · %s · %zu]", keyNum, board_name(b), threads);
}

bool parse_board_strict(std::string_view code, BloknetBoard& out) {
    struct Entry { const char* code; BloknetBoard board; };
    static constexpr Entry kMap[] = {
        {"/b/", BloknetBoard::Bred},
        {"/sam/", BloknetBoard::Samosbor},
        {"/liq/", BloknetBoard::Liquidator},
        {"/trd/", BloknetBoard::Trade},
        {"/zhek/", BloknetBoard::Zhek},
    };
    for (const Entry& e : kMap) {
        if (code == e.code) {
            out = e.board;
            return true;
        }
    }
    return false;
}

bool parse_condition_tag(std::string_view tag, FeedEntryKind& out) {
    struct Entry { const char* name; FeedEntryKind kind; };
    static constexpr Entry kMap[] = {
        {"lore", FeedEntryKind::Lore},
        {"fallback", FeedEntryKind::Fallback},
        {"samosbor_active_alarm", FeedEntryKind::SamosborActiveAlarm},
        {"samosbor_active_default", FeedEntryKind::SamosborActiveDefault},
        {"samosbor_warning_alarm", FeedEntryKind::SamosborWarningAlarm},
        {"samosbor_warning_default", FeedEntryKind::SamosborWarningDefault},
        {"samosbor_aftermath_alarm", FeedEntryKind::SamosborAftermathAlarm},
        {"samosbor_aftermath_default", FeedEntryKind::SamosborAftermathDefault},
        {"power_outage", FeedEntryKind::PowerOutage},
        {"water_breach", FeedEntryKind::WaterBreach},
        {"chronicle_op", FeedEntryKind::ChronicleOp},
        {"chronicle_reply", FeedEntryKind::ChronicleReply},
        {"samosbor_survived", FeedEntryKind::SamosborSurvived},
    };
    for (const Entry& e : kMap) {
        if (tag == e.name) {
            out = e.kind;
            return true;
        }
    }
    return false;
}

std::size_t utf8_clamp_bytes(const char* s, std::size_t maxBytes) noexcept {
    if (!s || maxBytes == 0u) return 0u;
    std::size_t pos = 0u;
    while (s[pos] != '\0') {
        const unsigned char b = static_cast<unsigned char>(s[pos]);
        std::size_t step = 1u;
        if ((b & 0x80u) == 0u) step = 1u;
        else if ((b & 0xE0u) == 0xC0u) step = 2u;
        else if ((b & 0xF0u) == 0xE0u) step = 3u;
        else if ((b & 0xF8u) == 0xF0u) step = 4u;
        if (pos + step > maxBytes) break;
        bool intact = true;
        for (std::size_t k = 1u; k < step; ++k) {
            if ((static_cast<unsigned char>(s[pos + k]) & 0xC0u) != 0x80u) {
                intact = false;
                break;
            }
        }
        if (!intact) break;
        pos += step;
    }
    return pos;
}

std::size_t utf8_codepoint_count(std::string_view sv) noexcept {
    std::size_t n = 0u;
    for (char ch : sv) {
        if ((static_cast<unsigned char>(ch) & 0xC0u) != 0x80u) ++n;
    }
    return n;
}

std::size_t utf8_prefix_bytes_n(std::string_view sv, std::size_t maxCodepoints) noexcept {
    if (maxCodepoints == 0u) return 0u;
    std::size_t cp = 0u;
    std::size_t i = 0u;
    while (i < sv.size()) {
        const unsigned char b = static_cast<unsigned char>(sv[i]);
        if ((b & 0xC0u) != 0x80u) {
            if (cp == maxCodepoints) break;
            ++cp;
        }
        ++i;
    }
    return i;
}

bool is_valid_utf8(std::string_view sv) {
    std::size_t i = 0;
    while (i < sv.size()) {
        const auto b0 = static_cast<unsigned char>(sv[i]);
        if (b0 == 0x00u) return false;
        if (b0 <= 0x7Fu) {
            ++i;
            continue;
        }
        if (b0 >= 0xC2u && b0 <= 0xDFu) {
            if (i + 1 >= sv.size()) return false;
            const auto b1 = static_cast<unsigned char>(sv[i + 1]);
            if ((b1 & 0xC0u) != 0x80u) return false;
            i += 2;
            continue;
        }
        if (b0 >= 0xE0u && b0 <= 0xEFu) {
            if (i + 2 >= sv.size()) return false;
            const auto b1 = static_cast<unsigned char>(sv[i + 1]);
            const auto b2 = static_cast<unsigned char>(sv[i + 2]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return false;
            if (b0 == 0xE0u && b1 < 0xA0u) return false;
            if (b0 == 0xEDu && b1 > 0x9Fu) return false;
            i += 3;
            continue;
        }
        if (b0 >= 0xF0u && b0 <= 0xF4u) {
            if (i + 3 >= sv.size()) return false;
            const auto b1 = static_cast<unsigned char>(sv[i + 1]);
            const auto b2 = static_cast<unsigned char>(sv[i + 2]);
            const auto b3 = static_cast<unsigned char>(sv[i + 3]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u)
                return false;
            if (b0 == 0xF0u && b1 < 0x90u) return false;
            if (b0 == 0xF4u && b1 > 0x8Fu) return false;
            i += 4;
            continue;
        }
        return false;
    }
    return true;
}

std::string trim_copy(std::string_view sv) {
    std::size_t b = 0;
    while (b < sv.size() && (sv[b] == ' ' || sv[b] == '\t' || sv[b] == '\r' || sv[b] == '\n'))
        ++b;
    std::size_t e = sv.size();
    while (e > b && (sv[e - 1] == ' ' || sv[e - 1] == '\t' || sv[e - 1] == '\r' || sv[e - 1] == '\n'))
        --e;
    return std::string(sv.substr(b, e - b));
}

std::string unescape_body(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] == '\\' && i + 1 < raw.size() && raw[i + 1] == 'n') {
            out.push_back('\n');
            ++i;
        } else {
            out.push_back(raw[i]);
        }
    }
    return out;
}

bool parse_u32_strict(std::string_view sv, std::uint32_t& out) {
    if (sv.empty()) return false;
    std::uint32_t val = 0u;
    for (char ch : sv) {
        if (ch < '0' || ch > '9') return false;
        const auto digit = static_cast<std::uint32_t>(ch - '0');
        if (val > (std::numeric_limits<std::uint32_t>::max() - digit) / 10u) return false;
        val = val * 10u + digit;
    }
    out = val;
    return true;
}

int split_tsv_line(std::string_view line, std::string_view* cols, int expectedCols) {
    std::size_t cPos = 0;
    int colCount = 0;
    while (colCount + 1 < expectedCols) {
        const std::size_t tab = line.find('\t', cPos);
        if (tab == std::string_view::npos) break;
        cols[colCount++] = line.substr(cPos, tab - cPos);
        cPos = tab + 1;
    }
    if (cPos <= line.size()) {
        const std::string_view tail = line.substr(cPos);
        if (colCount + 1 == expectedCols && tail.find('\t') != std::string_view::npos)
            return -1;
        cols[colCount++] = tail;
    }
    return colCount;
}

void format_floor_tag(int floor, char* buf, std::size_t cap) {
    if (floor < 0)
        std::snprintf(buf, cap, "ЭТ-%d", floor);
    else
        std::snprintf(buf, cap, "ЭТ-%02d", floor);
}

bool parse_floor_tag(std::string_view tag, int& outFloor) {
    if (tag.empty()) return false;
    struct Alias { const char* name; int floor; };
    static constexpr Alias kAliases[] = {
        {"КОТЛ",  7},
        {"КОЛЛ",  3},
        {"ХРУЩИ", 6},
        {"ПАДИК", 4},
        {"БЛЕЙМ", 5},
    };
    for (const Alias& a : kAliases) {
        if (tag == a.name) {
            outFloor = a.floor;
            return true;
        }
    }
    std::size_t i = tag.size();
    while (i > 0u && (tag[i - 1u] < '0' || tag[i - 1u] > '9')) --i;
    if (i == 0u) return false;
    const std::size_t end = i;
    while (i > 0u && tag[i - 1u] >= '0' && tag[i - 1u] <= '9') --i;
    bool neg = false;
    if (i > 0u && tag[i - 1u] == '-') {
        if (i == 1u || tag[i - 2u] == '-' || tag[i - 2u] == ' ' || tag[i - 2u] == '#')
            neg = true;
    }
    int val = 0;
    for (std::size_t k = i; k < end; ++k) {
        if (val > 100000) return false;
        val = val * 10 + static_cast<int>(tag[k] - '0');
    }
    outFloor = neg ? -val : val;
    return true;
}

bool text_mentions_floor(std::string_view text, int floor) {
    if (text.empty()) return false;
    char needle[16];
    const int n = std::snprintf(needle, sizeof needle, "#%d", floor);
    if (n <= 0) return false;
    const std::string_view key(needle, static_cast<std::size_t>(n));
    std::size_t pos = 0u;
    while ((pos = text.find(key, pos)) != std::string_view::npos) {
        const std::size_t after = pos + key.size();
        if (after >= text.size() || text[after] < '0' || text[after] > '9')
            return true;
        pos = after;
    }
    return false;
}

enum class FloorMatch : std::uint8_t { None = 0, ByTag, ByMention };

FloorMatch thread_floor_match(const BloknetPost& op, int floor) {
    int opFloor = 0;
    if (parse_floor_tag(op.floorTag, opFloor)) {
        return opFloor == floor ? FloorMatch::ByTag : FloorMatch::None;
    }
    if (text_mentions_floor(op.title, floor)) return FloorMatch::ByMention;
    return text_mentions_floor(op.body, floor) ? FloorMatch::ByMention
                                               : FloorMatch::None;
}

const char* floor_name_short(int floorNo) noexcept {
    for (const game::FloorClaimRow& r : game::kFloorClaims) {
        if (r.number != floorNo) continue;
        switch (r.kind) {
            case game::FloorKind::Padic:          return "ПАДИК";
            case game::FloorKind::Blame:          return "БЛЕЙМ";
            case game::FloorKind::Khrushi:        return "ХРУЩИ";
            case game::FloorKind::Boiler:         return "КОТЕЛЬНАЯ";
            case game::FloorKind::Collector:      return "КОЛЛЕКТОР";
            case game::FloorKind::Archive:        return "СПЕЦАРХИВ ЭВМ";
            case game::FloorKind::Depot:          return "ДЕПО";
            case game::FloorKind::Hydroponics:    return "ГИДРОПОНИКА";
            case game::FloorKind::Conduit:        return "ГЛУБИННЫЙ СТВОЛ";
            case game::FloorKind::Infirmary:      return "САНЧАСТЬ";
            case game::FloorKind::Substation:     return "ПОДСТАНЦИЯ";
            case game::FloorKind::Bazaar:         return "РЫНОК СЕКТОРОВ";
            case game::FloorKind::Slaughterhouse: return "СКОТОБОЙНЯ";
            case game::FloorKind::Metro:          return "МЕТРО";
            case game::FloorKind::Reactor:        return "РЕАКТОР";
            case game::FloorKind::Vent_tower:     return "ВЕНТБАШНЯ";
            case game::FloorKind::Laundry:        return "ПРАЧЕЧНАЯ";
            case game::FloorKind::Cantina:        return "СТОЛОВАЯ";
            case game::FloorKind::Clinic_lab:     return "ЗАКРЫТЫЙ КОРПУС";
            case game::FloorKind::Cryo_vault:     return "КРИОСВОД";
            case game::FloorKind::Hub_zero:
            case game::FloorKind::Count:          break;
        }
    }
    return nullptr;
}

bool text_has_clue_keyword(std::string_view sv) noexcept {
    if (sv.empty()) return false;
    static constexpr const char* kClues[] = {
        "тайник", "Тайник", "схрон", "Схрон", "сейф", "Сейф",
        "штукатурк", "Штукатурк", "переборк", "Переборк", "закладк", "Закладк",
        "ниша", "нишу", "нише", "ниш", "наводк", "Наводк",
        "примет", "Примет", "Зажим", "Глазниц", "Медн", "Дар Шва",
        "лючок", "лоток", "бочка кислот", "кислотн", "ломом",
        "шкаф", "Шкаф", "кладовк", "Кладовк",
    };
    for (const char* kw : kClues) {
        if (sv.find(kw) != std::string_view::npos) return true;
    }
    return false;
}

bool thread_is_clue(const BloknetPost& op) noexcept {
    return text_has_clue_keyword(op.title) || text_has_clue_keyword(op.body);
}

bool thread_passes_scope(const BloknetPost& op, const BloknetUiState& state,
                         int currentFloor) {
    if (state.scopeFilter == BloknetScopeFilter::CurrentFloor)
        return thread_floor_match(op, currentFloor) != FloorMatch::None;
    if (state.scopeFilter == BloknetScopeFilter::CluesOnly)
        return thread_is_clue(op);
    return true;
}

const BloknetPost* find_post_by_id(const std::vector<const BloknetPost*>& allPosts,
                                   std::uint32_t id) noexcept {
    for (const BloknetPost* p : allPosts) {
        if (p->id == id) return p;
    }
    return nullptr;
}

int thread_floor_key(const BloknetPost& p) {
    int f = 0;
    if (!parse_floor_tag(p.floorTag, f) || f < kThreadFloorLo ||
        f > kThreadFloorHi)
        return kThreadFloorNone;
    return f;
}

bool read_file_utf8(const std::string& utf8Path, std::string& out) {
    std::FILE* fp = app::fopen_utf8(utf8Path, "rb");
    if (!fp) return false;
    if (std::fseek(fp, 0, SEEK_END) != 0) {
        std::fclose(fp);
        return false;
    }
    const long sz = std::ftell(fp);
    if (sz <= 0 || static_cast<std::size_t>(sz) > kMaxTsvBytes) {
        std::fclose(fp);
        return false;
    }
    if (std::fseek(fp, 0, SEEK_SET) != 0) {
        std::fclose(fp);
        return false;
    }
    out.resize(static_cast<std::size_t>(sz));
    const std::size_t rd = std::fread(out.data(), 1, out.size(), fp);
    std::fclose(fp);
    if (rd != out.size()) {
        out.clear();
        return false;
    }
    return true;
}

std::string_view strip_utf8_bom(std::string_view text) {
    if (text.size() >= 3 &&
        static_cast<unsigned char>(text[0]) == 0xEFu &&
        static_cast<unsigned char>(text[1]) == 0xBBu &&
        static_cast<unsigned char>(text[2]) == 0xBFu) {
        text.remove_prefix(3);
    }
    return text;
}

bool load_lore_tsv(const char* filename, std::string& out) {
    const char* base = SDL_GetBasePath();
    const std::string dir =
        app::resolve_resource_dir(nullptr, kLoreRelDir, base, filename, nullptr);
    if (!dir.empty()) {
        std::string full = dir;
        if (full.back() != '/' && full.back() != '\\') full.push_back('/');
        full += filename;
        if (read_file_utf8(full, out)) return true;
    }
    if (base && *base != '\0') {
        std::string root(base);
        if (root.back() != '/' && root.back() != '\\') root.push_back('/');
        root += "../../../assets/lore/";
        root += filename;
        if (read_file_utf8(root, out)) return true;
    }
    return false;
}

bool contains_post_id(const std::vector<BloknetPost>& posts, std::uint32_t id) {
    for (const BloknetPost& p : posts) {
        if (p.id == id) return true;
    }
    return false;
}

template <typename Fn>
void for_each_tsv_line(std::string_view raw, std::string_view headerPrefix, Fn&& fn) {
    const std::string_view text = strip_utf8_bom(raw);
    if (!is_valid_utf8(text)) return;

    std::size_t pos = 0;
    bool firstLine = true;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        std::string_view line = (nl == std::string_view::npos)
                                    ? text.substr(pos)
                                    : text.substr(pos, nl - pos);
        pos = (nl == std::string_view::npos) ? text.size() : nl + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        if (firstLine) {
            firstLine = false;
            if (line.starts_with(headerPrefix)) continue;
        }
        fn(line);
    }
}

void parse_board_tsv(std::string_view raw, BoardArchiveCache& cache) {
    for_each_tsv_line(raw, "board\t", [&](std::string_view line) {
        std::string_view cols[7];
        if (split_tsv_line(line, cols, 7) != 7) return;

        BloknetBoard board = BloknetBoard::Bred;
        std::uint32_t id = 0u;
        std::uint32_t parentId = 0u;
        if (!parse_board_strict(cols[0], board)) return;
        if (!parse_u32_strict(cols[1], id) || id == 0u) return;
        if (!parse_u32_strict(cols[2], parentId)) return;
        if (contains_post_id(cache.posts, id)) return;

        std::string body = unescape_body(cols[6]);
        if (body.empty()) return;

        BloknetPost post{};
        post.id = id;
        post.parentId = parentId;
        post.board = board;
        post.floorTag = std::string(cols[3]);
        post.authorTag = std::string(cols[4]);
        post.title = std::string(cols[5]);
        post.body = std::move(body);
        if (post.id > cache.maxId) cache.maxId = post.id;
        cache.posts.push_back(std::move(post));
    });
}

void parse_feed_tsv(std::string_view raw, FeedArchiveCache& cache) {
    for_each_tsv_line(raw, "id\t", [&](std::string_view line) {
        std::string_view cols[9];
        if (split_tsv_line(line, cols, 9) != 9) return;

        std::uint32_t id = 0u;
        std::uint32_t parentId = 0u;
        std::uint32_t minSeverity = 0u;
        BloknetBoard board = BloknetBoard::Bred;
        FeedEntryKind kind = FeedEntryKind::Lore;

        if (!parse_u32_strict(cols[0], id) || id == 0u) return;
        if (!parse_u32_strict(cols[1], parentId)) return;
        if (!parse_board_strict(cols[2], board)) return;
        if (!parse_condition_tag(cols[3], kind)) return;
        if (!parse_u32_strict(cols[4], minSeverity)) return;

        std::string body = unescape_body(cols[8]);
        if (body.empty() || cols[6].empty()) return;
        if (id > cache.maxId) cache.maxId = id;

        if (kind == FeedEntryKind::Lore || kind == FeedEntryKind::Fallback) {
            std::vector<BloknetPost>& target =
                (kind == FeedEntryKind::Lore) ? cache.lorePosts : cache.fallbackPosts;
            if (contains_post_id(target, id)) return;
            BloknetPost post{};
            post.id = id;
            post.parentId = parentId;
            post.board = board;
            post.floorTag = std::string(cols[5]);
            post.authorTag = std::string(cols[6]);
            post.title = std::string(cols[7]);
            post.body = std::move(body);
            target.push_back(std::move(post));
            return;
        }

        FeedTemplate tpl{};
        tpl.id = id;
        tpl.parentId = parentId;
        tpl.minSeverity = minSeverity;
        tpl.board = board;
        tpl.kind = kind;
        tpl.floorTag = std::string(cols[5]);
        tpl.authorTag = std::string(cols[6]);
        tpl.title = std::string(cols[7]);
        tpl.body = std::move(body);
        cache.liveTemplates.push_back(std::move(tpl));
    });
}

const BoardArchiveCache& get_board_cache() {
    static BoardArchiveCache cache{};
    if (!cache.initialized) {
        cache.initialized = true;
        std::string raw;
        if (load_lore_tsv(kBoardTsvFile, raw)) {
            parse_board_tsv(raw, cache);
            cache.loadedFromDisk = !cache.posts.empty();
        }
    }
    return cache;
}

const FeedArchiveCache& get_feed_cache() {
    static FeedArchiveCache cache{};
    if (!cache.initialized) {
        cache.initialized = true;
        std::string raw;
        if (load_lore_tsv(kFeedTsvFile, raw)) {
            parse_feed_tsv(raw, cache);
            cache.loadedFromDisk = !cache.lorePosts.empty() ||
                                   !cache.fallbackPosts.empty() ||
                                   !cache.liveTemplates.empty();
        }
    }
    return cache;
}

void append_u32_text(std::string& out, std::uint32_t value) {
    char buf[16];
    const int n = std::snprintf(buf, sizeof buf, "%u", static_cast<unsigned>(value));
    if (n > 0) out.append(buf, static_cast<std::size_t>(n));
}

void append_int_text(std::string& out, int value) {
    char buf[16];
    const int n = std::snprintf(buf, sizeof buf, "%d", value);
    if (n > 0) out.append(buf, static_cast<std::size_t>(n));
}

void expand_placeholders(std::string_view tmpl, const LiveTemplateVars& vars, std::string& out) {
    out.clear();
    if (tmpl.empty()) return;
    out.reserve(tmpl.size() + 32u);
    std::size_t pos = 0;
    while (pos < tmpl.size()) {
        const std::size_t open = tmpl.find('{', pos);
        if (open == std::string_view::npos) {
            out.append(tmpl.substr(pos));
            break;
        }
        out.append(tmpl.substr(pos, open - pos));
        const std::size_t close = tmpl.find('}', open + 1);
        if (close == std::string_view::npos) {
            out.append(tmpl.substr(open));
            break;
        }
        const std::string_view key = tmpl.substr(open + 1, close - open - 1);
        if (key == "floor") {
            append_int_text(out, vars.floor);
        } else if (key == "floor_tag") {
            out.append(vars.floorTag);
        } else if (key == "count") {
            append_u32_text(out, vars.count);
        } else if (key == "power_outages") {
            append_u32_text(out, vars.powerOutages);
        } else if (key == "water_breaches") {
            append_u32_text(out, vars.waterBreaches);
        } else if (key == "samosbor_count") {
            append_u32_text(out, static_cast<std::uint32_t>(vars.samosborCount));
        } else if (key == "op_id") {
            append_u32_text(out, vars.opId);
        } else if (key == "alarm_text") {
            out.append(vars.alarmText);
        } else if (key == "chronicle_0") {
            out.append(vars.chronicle0);
        } else if (key == "chronicle_line") {
            out.append(vars.chronicleLine);
        } else {
            out.append(tmpl.substr(open, close - open + 1));
        }
        pos = close + 1;
    }
}

BloknetPost instantiate_live_post(const FeedTemplate& tpl, std::uint32_t idOverride,
                                  std::uint32_t parentOverride, const LiveTemplateVars& vars) {
    BloknetPost post{};
    post.id = idOverride;
    post.parentId = parentOverride;
    post.board = tpl.board;
    expand_placeholders(tpl.floorTag, vars, post.floorTag);
    expand_placeholders(tpl.authorTag, vars, post.authorTag);
    expand_placeholders(tpl.title, vars, post.title);
    expand_placeholders(tpl.body, vars, post.body);
    post.pinned = (post.parentId == 0u);
    post.liveSynth = true;
    return post;
}

void emit_live_kind(const FeedArchiveCache& cache, FeedEntryKind kind,
                    std::uint32_t severity, LiveTemplateVars vars,
                    std::vector<BloknetPost>& out) {
    std::uint32_t activeOpId = 0u;
    for (const FeedTemplate& tpl : cache.liveTemplates) {
        if (tpl.kind != kind) continue;
        if (severity < tpl.minSeverity) continue;
        if (tpl.parentId == 0u) activeOpId = tpl.id;
        vars.opId = (tpl.parentId != 0u) ? tpl.parentId : activeOpId;
        if (contains_post_id(out, tpl.id)) continue;
        BloknetPost post = instantiate_live_post(tpl, tpl.id, tpl.parentId, vars);
        if (post.body.empty()) continue;
        out.push_back(std::move(post));
    }
}

void save_user_posts_sidecar(const std::vector<BloknetPost>& sessionPosts) {
    const std::string path = user_posts_sidecar_path();
    if (path.empty()) return;
    const app::AppPaths p = app::app_paths();
    const std::string& dir = !p.prefDir.empty() ? p.prefDir : p.saveDir;
    if (!dir.empty()) (void)app::ensure_directory(dir);
    std::FILE* fp = app::fopen_utf8(path, "wb");
    if (!fp) return;
    std::fprintf(fp, "board\tid\tparent_id\tfloor\tauthor\ttitle\tbody\n");
    for (const BloknetPost& post : sessionPosts) {
        if (!post.userAuthored || post.liveSynth) continue;
        const std::string fl = escape_tsv_field(post.floorTag);
        const std::string au = escape_tsv_field(post.authorTag);
        const std::string ti = escape_tsv_field(post.title);
        const std::string bo = escape_tsv_field(post.body);
        std::fprintf(fp, "%s\t%u\t%u\t%s\t%s\t%s\t%s\n",
                     board_code(post.board),
                     static_cast<unsigned>(post.id),
                     static_cast<unsigned>(post.parentId),
                     fl.c_str(), au.c_str(), ti.c_str(), bo.c_str());
    }
    std::fflush(fp);
    std::fclose(fp);
}

void load_user_posts_sidecar(BloknetUiState& state) {
    const std::string path = user_posts_sidecar_path();
    if (path.empty()) return;
    std::string raw;
    if (!read_file_utf8(path, raw)) return;
    for_each_tsv_line(raw, "board\t", [&](std::string_view line) {
        std::string_view cols[7];
        if (split_tsv_line(line, cols, 7) != 7) return;
        BloknetBoard board = BloknetBoard::Bred;
        std::uint32_t id = 0u;
        std::uint32_t parentId = 0u;
        if (!parse_board_strict(cols[0], board)) return;
        if (!parse_u32_strict(cols[1], id) || id == 0u) return;
        if (!parse_u32_strict(cols[2], parentId)) return;
        if (contains_post_id(state.sessionPosts, id)) return;
        std::string body = unescape_body(cols[6]);
        if (body.empty()) return;
        BloknetPost post{};
        post.id = id;
        post.parentId = parentId;
        post.board = board;
        post.floorTag = std::string(cols[3]);
        post.authorTag = cols[4].empty() ? std::string("Анон [Терминал]") : std::string(cols[4]);
        post.title = std::string(cols[5]);
        post.body = std::move(body);
        post.userAuthored = true;
        if (post.id >= state.nextLocalId) state.nextLocalId = post.id + 1u;
        state.sessionPosts.push_back(std::move(post));
    });
}

void build_live_posts(const BloknetLiveSnap& snap, const FeedArchiveCache& cache,
                      std::vector<BloknetPost>& out) {
    out.clear();

    char flTagBuf[24];
    format_floor_tag(snap.floor, flTagBuf, sizeof flTagBuf);

    // ПСИ-газлайтинг: при psi01 < 0.50 подмешиваем 1-2 фантомных поста от имени самого игрока
    const int psiStage = psi_stage_of(snap.psi01);
    if (psiStage >= 1) {
        BloknetPost ghost1{};
        ghost1.id = 99001u;
        ghost1.parentId = 0u;
        ghost1.board = BloknetBoard::Samosbor;
        ghost1.floorTag = flTagBuf;
        ghost1.authorTag = "Анон [Терминал]";
        ghost1.title = "Не открывай гермодверь, это я пишу";
        ghost1.body = std::string("Если читаешь это на ") + flTagBuf +
                      ", не верь счётчику. Я проверял коридор за лифтом пять минут назад.\n"
                      "Там пусто, но шаги всё ещё идут прямо за спиной. Не оборачивайся.";
        ghost1.pinned = true;
        ghost1.liveSynth = true;
        ghost1.userAuthored = true;
        out.push_back(std::move(ghost1));
    }
    if (psiStage >= 2) {
        BloknetPost ghost2{};
        ghost2.id = 99002u;
        ghost2.parentId = 0u;
        ghost2.board = BloknetBoard::Bred;
        ghost2.floorTag = flTagBuf;
        ghost2.authorTag = "Анон [Терминал]";
        ghost2.title = "Не помню, как отправил это";
        ghost2.body = std::string("Узел ") + flTagBuf +
                      " светит мой же номер, хотя я к терминалу не подходил.\n"
                      "Кто-то набивает с моей клавиатуры быстрее, чем я читаю.";
        ghost2.pinned = false;
        ghost2.liveSynth = true;
        ghost2.userAuthored = true;
        out.push_back(std::move(ghost2));

        BloknetPost ghost3{};
        ghost3.id = 99003u;
        ghost3.parentId = 99001u;
        ghost3.board = BloknetBoard::Samosbor;
        ghost3.floorTag = flTagBuf;
        ghost3.authorTag = "Анон [Терминал]";
        ghost3.body = ">>99001\nЯ же писал: не смотри на табло. Счётчик врёт, створка уже приоткрыта.";
        ghost3.pinned = false;
        ghost3.liveSynth = true;
        ghost3.userAuthored = true;
        out.push_back(std::move(ghost3));
    }

    if (cache.liveTemplates.empty()) return;

    LiveTemplateVars vars{};
    vars.floor = snap.floor;
    vars.floorTag = flTagBuf;
    vars.powerOutages = snap.powerOutages;
    vars.waterBreaches = snap.waterBreaches;
    vars.samosborCount = snap.samosborCount;
    vars.alarmText = snap.samosborAlarmText;

    const bool hasAlarm = !snap.samosborAlarmText.empty();
    if (snap.samosborActive) {
        vars.count = static_cast<std::uint32_t>(snap.samosborCount);
        emit_live_kind(cache,
                       hasAlarm ? FeedEntryKind::SamosborActiveAlarm
                                : FeedEntryKind::SamosborActiveDefault,
                       1u, vars, out);
    } else if (snap.samosborWarning) {
        vars.count = static_cast<std::uint32_t>(snap.samosborCount);
        emit_live_kind(cache,
                       hasAlarm ? FeedEntryKind::SamosborWarningAlarm
                                : FeedEntryKind::SamosborWarningDefault,
                       1u, vars, out);
    } else if (snap.samosborAftermath) {
        vars.count = static_cast<std::uint32_t>(snap.samosborCount);
        emit_live_kind(cache,
                       hasAlarm ? FeedEntryKind::SamosborAftermathAlarm
                                : FeedEntryKind::SamosborAftermathDefault,
                       1u, vars, out);
    } else if (snap.samosborCount > 0u) {
        vars.count = static_cast<std::uint32_t>(snap.samosborCount);
        emit_live_kind(cache, FeedEntryKind::SamosborSurvived,
                       static_cast<std::uint32_t>(snap.samosborCount), vars, out);
    }

    if (snap.powerOutages > 0u) {
        vars.count = snap.powerOutages;
        emit_live_kind(cache, FeedEntryKind::PowerOutage, snap.powerOutages, vars, out);
    }

    if (snap.waterBreaches > 0u) {
        vars.count = snap.waterBreaches;
        emit_live_kind(cache, FeedEntryKind::WaterBreach, snap.waterBreaches, vars, out);
    }

    const std::size_t nChron =
        std::min(snap.chronicleCount, BloknetLiveSnap::kMaxChronicleLines);
    std::string_view validLines[BloknetLiveSnap::kMaxChronicleLines]{};
    std::size_t validCount = 0;
    for (std::size_t i = 0; i < nChron; ++i) {
        if (!snap.chronicleLines[i].empty())
            validLines[validCount++] = snap.chronicleLines[i];
    }
    if (validCount > 0) {
        vars.count = static_cast<std::uint32_t>(validCount);
        vars.chronicle0 = validLines[0];
        std::uint32_t chronOpId = 0u;
        for (const FeedTemplate& tpl : cache.liveTemplates) {
            if (tpl.kind != FeedEntryKind::ChronicleOp) continue;
            if (contains_post_id(out, tpl.id)) continue;
            chronOpId = tpl.id;
            vars.opId = tpl.id;
            BloknetPost op = instantiate_live_post(tpl, tpl.id, 0u, vars);
            if (!op.body.empty()) out.push_back(std::move(op));
            break;
        }
        if (validCount > 1 && chronOpId != 0u) {
            for (const FeedTemplate& tpl : cache.liveTemplates) {
                if (tpl.kind != FeedEntryKind::ChronicleReply) continue;
                const std::uint32_t parentId = (tpl.parentId != 0u) ? tpl.parentId : chronOpId;
                vars.opId = parentId;
                for (std::size_t i = 1; i < validCount; ++i) {
                    const std::uint32_t repId = tpl.id + static_cast<std::uint32_t>(i - 1u);
                    if (contains_post_id(out, repId)) continue;
                    vars.chronicleLine = validLines[i];
                    BloknetPost rep = instantiate_live_post(tpl, repId, parentId, vars);
                    if (!rep.body.empty()) out.push_back(std::move(rep));
                }
                break;
            }
        }
    }
}

bool live_cache_matches(const LiveSnapCache& cache, const BloknetLiveSnap& snap,
                        std::uint64_t procKey) {
    if (!cache.initialized) return false;
    if (cache.procDirtyKey != procKey) return false;
    const BloknetLiveSnap& p = cache.prev;
    if (p.floor != snap.floor ||
        p.samosborWarning != snap.samosborWarning ||
        p.samosborActive != snap.samosborActive ||
        p.samosborAftermath != snap.samosborAftermath ||
        p.samosborCount != snap.samosborCount ||
        p.powerOutages != snap.powerOutages ||
        p.waterBreaches != snap.waterBreaches ||
        p.samosborAlarmText != snap.samosborAlarmText ||
        psi_stage_of(p.psi01) != psi_stage_of(snap.psi01)) {
        return false;
    }
    const std::size_t nChron =
        std::min(snap.chronicleCount, BloknetLiveSnap::kMaxChronicleLines);
    if (p.chronicleCount != nChron) return false;
    for (std::size_t i = 0; i < nChron; ++i) {
        if (p.chronicleLines[i] != snap.chronicleLines[i]) return false;
    }
    return true;
}

bool update_live_cache(LiveSnapCache& cache, const BloknetLiveSnap& snap,
                       const FeedArchiveCache& feedCache) {
    const std::uint64_t procKey = bloknet_proc_dirty_key_raw(
        snap.runSeed, snap.floor, snap.simTick, snap.samosborWarning,
        snap.samosborActive, snap.samosborAftermath, snap.samosborCount,
        snap.powerOutages, snap.waterBreaches, snap.psi01,
        snap.procEvents.data(), snap.procEventCount);
    if (live_cache_matches(cache, snap, procKey)) return false;
    const BloknetProcInput procInput = make_proc_input(snap);
    cache.initialized = true;
    cache.procDirtyKey = procKey;
    cache.prev.floor = snap.floor;
    cache.prev.samosborWarning = snap.samosborWarning;
    cache.prev.samosborActive = snap.samosborActive;
    cache.prev.samosborAftermath = snap.samosborAftermath;
    cache.prev.samosborCount = snap.samosborCount;
    cache.prev.powerOutages = snap.powerOutages;
    cache.prev.waterBreaches = snap.waterBreaches;
    cache.prev.samosborAlarmText = snap.samosborAlarmText;
    cache.prev.psi01 = snap.psi01;
    cache.prev.safeNoFlicker = snap.safeNoFlicker;
    const std::size_t nChron =
        std::min(snap.chronicleCount, BloknetLiveSnap::kMaxChronicleLines);
    cache.prev.chronicleCount = nChron;
    for (std::size_t i = 0; i < nChron; ++i) {
        cache.prev.chronicleLines[i] = snap.chronicleLines[i];
    }
    build_live_posts(snap, feedCache, cache.posts);
    std::vector<BloknetProcPost> procPosts;
    bloknet_proc_generate(procInput, procPosts);
    for (BloknetProcPost& pp : procPosts) {
        if (contains_post_id(cache.posts, pp.id)) continue;
        BloknetPost post{};
        post.id = pp.id;
        post.parentId = pp.parentId;
        post.board = map_proc_board(pp.board);
        post.floorTag = std::move(pp.floorTag);
        post.authorTag = std::move(pp.authorTag);
        post.title = std::move(pp.title);
        post.body = std::move(pp.body);
        post.pinned = pp.pinned;
        post.liveSynth = true;
        cache.posts.push_back(std::move(post));
    }
    ++cache.generation;
    cache.summaryText.clear();
    const std::size_t nSum =
        std::min(snap.chronicleCount, BloknetLiveSnap::kMaxChronicleLines);
    bool firstSum = true;
    for (std::size_t i = 0; i < nSum; ++i) {
        const std::string line = trim_copy(snap.chronicleLines[i]);
        if (line.empty()) continue;
        if (!firstSum) cache.summaryText += "  ·  ";
        cache.summaryText += line;
        firstSum = false;
    }
    if (snap.samosborCount > 0u) {
        if (!firstSum) cache.summaryText += "  ·  ";
        cache.summaryText += "Пережили самосборов за смену: ";
        append_u32_text(cache.summaryText, snap.samosborCount);
    }
    return true;
}

void seed_minimal_isolated_fallback(BloknetUiState& state) {
    BloknetPost p{};
    p.id = 8001u;
    p.parentId = 0u;
    p.board = BloknetBoard::Samosbor;
    p.floorTag = "УЗЕЛ";
    p.authorTag = "Дежурный узла";
    p.title = "[НЕТ СВЯЗИ С АРХИВОМ]";
    p.body = "Магистральный архив блока не отвечает.\nТерминал держит только записи этой смены.";
    state.archivePosts.push_back(std::move(p));
    if (state.nextLocalId <= 8001u) state.nextLocalId = 8002u;
}

bool crt_button(const char* label, const ImVec4& accent,
                const ImVec2& size = ImVec2(0.0f, 0.0f)) {
    ImGui::PushStyleColor(ImGuiCol_Border, accent);
    ImGui::PushStyleColor(ImGuiCol_Text, accent);
    const bool pressed = ImGui::Button(label, size);
    ImGui::PopStyleColor(2);
    return pressed;
}

void append_quote_to_input(BloknetUiState& state, std::uint32_t postId) {
    char tag[32];
    std::snprintf(tag, sizeof tag, ">>%u ", static_cast<unsigned>(postId));
    const std::size_t curLen = std::strlen(state.bodyInput);
    const std::size_t tagLen = std::strlen(tag);
    if (curLen + tagLen + 1 >= sizeof(state.bodyInput)) return;
    if (curLen > 0 && state.bodyInput[curLen - 1] != ' ' &&
        state.bodyInput[curLen - 1] != '\n') {
        if (curLen + tagLen + 2 >= sizeof(state.bodyInput)) return;
        state.bodyInput[curLen] = ' ';
        std::memcpy(state.bodyInput + curLen + 1, tag, tagLen + 1);
    } else {
        std::memcpy(state.bodyInput + curLen, tag, tagLen + 1);
    }
    state.composeNewThread = false;
}

void render_ref_token(std::uint32_t refId,
                      const std::vector<const BloknetPost*>& allPosts,
                      BloknetUiState& state) {
    char tok[32];
    std::snprintf(tok, sizeof tok, ">>%u", static_cast<std::uint32_t>(refId));
    const BloknetPost* target = find_post_by_id(allPosts, refId);
    ImGui::PushStyleColor(ImGuiCol_Text, target ? crt::kAmber : crt::kPhosphorDim);
    ImGui::TextUnformatted(tok);
    ImGui::PopStyleColor();
    if (target) {
        if (ImGui::IsItemHovered()) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 30.0f);
            ImGui::TextColored(crt::kAmber, "№%u · %s [%s]",
                               static_cast<std::uint32_t>(target->id),
                               target->authorTag.c_str(),
                               target->floorTag.c_str());
            if (!target->title.empty()) {
                ImGui::TextColored(crt::kPhosphor, "%s", target->title.c_str());
            }
            ImGui::Separator();
            ImGui::TextWrapped("%s", target->body.c_str());
            if (target->parentId == 0u && target->id != state.selectedThreadId) {
                ImGui::Separator();
                ImGui::TextColored(crt::kPhosphorDim, "Нажмите, чтобы открыть ветку");
            }
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
        if (ImGui::IsItemClicked() && target->parentId == 0u &&
            target->id != state.selectedThreadId) {
            state.selectedThreadId = target->id;
            state.composeNewThread = false;
        }
    }
}

void render_post_body(std::string_view body,
                      const std::vector<const BloknetPost*>& allPosts,
                      BloknetUiState& state) {
    std::size_t pos = 0;
    while (pos <= body.size()) {
        const std::size_t nl = body.find('\n', pos);
        const std::string_view line = (nl == std::string_view::npos)
                                          ? body.substr(pos)
                                          : body.substr(pos, nl - pos);
        if (!line.empty()) {
            const bool isRefQuote =
                line.size() >= 3 && line[0] == '>' && line[1] == '>' &&
                line[2] >= '0' && line[2] <= '9';
            if (isRefQuote) {
                std::size_t cur = 0;
                bool firstTok = true;
                while (cur < line.size()) {
                    while (cur < line.size() && line[cur] == ' ') ++cur;
                    if (cur + 2 < line.size() && line[cur] == '>' &&
                        line[cur + 1] == '>' && line[cur + 2] >= '0' &&
                        line[cur + 2] <= '9') {
                        std::size_t dEnd = cur + 2;
                        while (dEnd < line.size() && line[dEnd] >= '0' &&
                               line[dEnd] <= '9')
                            ++dEnd;
                        std::uint32_t refId = 0u;
                        if (parse_u32_strict(line.substr(cur + 2, dEnd - (cur + 2)),
                                             refId)) {
                            if (!firstTok) ImGui::SameLine();
                            firstTok = false;
                            render_ref_token(refId, allPosts, state);
                            cur = dEnd;
                            continue;
                        }
                    }
                    const std::string_view rest = line.substr(cur);
                    if (!rest.empty()) {
                        if (!firstTok) ImGui::SameLine();
                        ImGui::PushStyleColor(ImGuiCol_Text, crt::kPhosphor);
                        ImGui::TextWrapped("%.*s", static_cast<int>(rest.size()),
                                           rest.data());
                        ImGui::PopStyleColor();
                    }
                    break;
                }
            } else {
                const ImVec4 lineCol = line[0] == '>' ? crt::kPhosphorDim : crt::kText;
                ImGui::PushStyleColor(ImGuiCol_Text, lineCol);
                ImGui::TextWrapped("%.*s", static_cast<int>(line.size()), line.data());
                ImGui::PopStyleColor();
            }
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
}

void render_post_card(const BloknetPost& post, bool isOp,
                      const BloknetLiveSnap& snap, BloknetUiState& state,
                      const std::vector<const BloknetPost*>& allPosts) {
    ImGui::PushID(static_cast<int>(post.id));
    if (!isOp) ImGui::Indent(16.0f);

    const ImVec4 idColor =
        (post.liveSynth && snap.samosborActive && post.board == BloknetBoard::Samosbor)
            ? crt::kDanger
            : (post.liveSynth ? crt::kAmber : crt::kPhosphor);

    ImGui::AlignTextToFramePadding();
    const float cardSp = ImGui::GetStyle().ItemSpacing.x;
    const float cardAvailW = ImGui::GetContentRegionAvail().x;
    float cardRowX = 0.0f;
    auto meta_chip = [&](const ImVec4& col, const char* txt) {
        const float w = ImGui::CalcTextSize(txt).x;
        if (cardRowX > 0.0f && cardRowX + cardSp + w <= cardAvailW) {
            ImGui::SameLine();
            cardRowX += cardSp + w;
        } else {
            cardRowX = w;
        }
        ImGui::TextColored(col, "%s", txt);
    };
    char idBuf[32], boardBuf[64], flBuf[64];
    std::snprintf(idBuf, sizeof idBuf, "№%u", static_cast<unsigned>(post.id));
    std::snprintf(boardBuf, sizeof boardBuf, "[%s]", board_name(post.board));
    meta_chip(idColor, idBuf);
    meta_chip(crt::kPhosphorDim, boardBuf);
    meta_chip(post.userAuthored ? crt::kAmber : crt::kPhosphor, post.authorTag.c_str());
    if (!post.floorTag.empty()) {
        std::snprintf(flBuf, sizeof flBuf, "[%s]", post.floorTag.c_str());
        meta_chip(crt::kPhosphorDim, flBuf);
    }
    if (post.pinned) {
        meta_chip(snap.samosborActive && post.board == BloknetBoard::Samosbor
                      ? crt::kDanger
                      : crt::kAmber,
                  "[ВАЖНОЕ]");
    }
    if (post.userAuthored) {
        meta_chip(crt::kAmber, "[ВАША ЗАПИСЬ]");
    }
    char qBtn[32];
    std::snprintf(qBtn, sizeof qBtn, ">>%u##q", static_cast<unsigned>(post.id));
    const float qBtnW =
        ImGui::CalcTextSize(qBtn, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
    ImGui::SameLine();
    const float curX = ImGui::GetCursorPosX();
    const float rightEdge = curX + ImGui::GetContentRegionAvail().x;
    const float targetX = rightEdge - qBtnW;
    if (targetX >= curX) {
        ImGui::SetCursorPosX(targetX);
    } else {
        ImGui::NewLine();
        const float lineRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), lineRight - qBtnW));
    }
    if (crt_button(qBtn, crt::kPhosphorDim, ImVec2(qBtnW, 0.0f))) {
        append_quote_to_input(state, post.id);
    }

    if (isOp && !post.title.empty()) {
        const ImVec4 titleCol =
            (post.liveSynth && snap.samosborActive && post.board == BloknetBoard::Samosbor)
                ? crt::kDanger
                : crt::kAmber;
        ImGui::PushStyleColor(ImGuiCol_Text, titleCol);
        ImGui::TextWrapped("%s", post.title.c_str());
        ImGui::PopStyleColor();
    }

    render_post_body(post.body, allPosts, state);

    if (!isOp) ImGui::Unindent(16.0f);
    ImGui::Separator();
    ImGui::PopID();
}

constexpr double kTeletypeCharsPerSec = 45.0;

std::size_t fnv1a_hash(std::string_view sv) {
    std::uint64_t h = 1469598103934665603ull;
    for (char ch : sv) {
        h ^= static_cast<unsigned char>(ch);
        h *= 1099511628211ull;
    }
    return static_cast<std::size_t>(h);
}

void draw_sector_summary(const std::string& text, bool safeNoFlicker) {
    if (text.empty()) return;

    static std::size_t s_textHash = 0u;
    static double s_revealStart = 0.0;
    const std::size_t h = fnv1a_hash(text);
    if (h != s_textHash) {
        s_textHash = h;
        s_revealStart = ImGui::GetTime();
    }

    const std::size_t totalCp = utf8_codepoint_count(text);
    const double fullTime =
        static_cast<double>(totalCp) / kTeletypeCharsPerSec;
    const double elapsed = safeNoFlicker
                               ? fullTime
                               : (ImGui::GetTime() - s_revealStart);
    const std::size_t shownCp =
        (elapsed >= fullTime)
            ? totalCp
            : static_cast<std::size_t>(elapsed * kTeletypeCharsPerSec);
    const std::size_t shownBytes = utf8_prefix_bytes_n(text, shownCp);
    if (shownBytes == 0u) return;

    const float lineH = ImGui::GetTextLineHeightWithSpacing();
    if (ImGui::BeginChild("##bloknet_summary", ImVec2(0.0f, lineH * 2.0f),
                          false, ImGuiWindowFlags_NoScrollbar)) {
        ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
        ImGui::TextWrapped("%.*s", static_cast<int>(shownBytes), text.c_str());
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
}

}

void append_unique_posts(std::vector<BloknetPost>& dst, const std::vector<BloknetPost>& src) {
    dst.reserve(dst.size() + src.size());
    for (const BloknetPost& p : src) {
        if (!contains_post_id(dst, p.id)) {
            dst.push_back(p);
        }
    }
}

void bloknet_ensure_loaded(BloknetUiState& state) {
    if (state.loaded) return;
    state.loaded = true;
    state.archivePosts.clear();

    const BoardArchiveCache& boardCache = get_board_cache();
    const FeedArchiveCache& feedCache = get_feed_cache();

    const std::uint32_t maxKnownId = std::max(boardCache.maxId, feedCache.maxId);
    if (maxKnownId >= state.nextLocalId) state.nextLocalId = maxKnownId + 1u;

    if (boardCache.loadedFromDisk) {
        append_unique_posts(state.archivePosts, boardCache.posts);
        append_unique_posts(state.archivePosts, feedCache.lorePosts);
        state.loadedFromDisk = true;
        load_user_posts_sidecar(state);
        return;
    }

    if (feedCache.loadedFromDisk &&
        (!feedCache.fallbackPosts.empty() || !feedCache.lorePosts.empty())) {
        append_unique_posts(state.archivePosts, feedCache.fallbackPosts);
        append_unique_posts(state.archivePosts, feedCache.lorePosts);
        state.loadedFromDisk = false;
        load_user_posts_sidecar(state);
        return;
    }

    state.loadedFromDisk = false;
    seed_minimal_isolated_fallback(state);
    load_user_posts_sidecar(state);
}

void draw_bloknet_panel(BloknetUiState& state, const BloknetLiveSnap& snap) {
    bloknet_ensure_loaded(state);

    const FeedArchiveCache& feedCache = get_feed_cache();
    static LiveSnapCache s_liveCache{};
    const bool liveRebuilt = update_live_cache(s_liveCache, snap, feedCache);
    static float s_threadsScrollY = 0.0f;
    static float s_feedScrollY = 0.0f;
    static std::uint32_t s_feedShownId = 0u;
    static bool s_navScrollPending = false;
    static bool s_focusBodyPending = false;

    static BloknetViewCache s_view{};
    const bool viewDirty =
        !s_view.valid || liveRebuilt ||
        s_view.archiveCount != state.archivePosts.size() ||
        s_view.sessionCount != state.sessionPosts.size() ||
        s_view.liveGen != s_liveCache.generation ||
        s_view.floor != snap.floor ||
        s_view.activeBoard != state.activeBoard ||
        s_view.scopeFilter != state.scopeFilter;
    if (viewDirty) {
        s_view.valid = true;
        s_view.archiveCount = state.archivePosts.size();
        s_view.sessionCount = state.sessionPosts.size();
        s_view.liveGen = s_liveCache.generation;
        s_view.floor = snap.floor;
        s_view.activeBoard = state.activeBoard;
        s_view.scopeFilter = state.scopeFilter;
        s_view.cachedRepliesFor = 0u;

        s_view.allPosts.clear();
        const std::size_t totalCount =
            s_liveCache.posts.size() + state.sessionPosts.size() + state.archivePosts.size();
        if (s_view.allPosts.capacity() < totalCount) s_view.allPosts.reserve(totalCount);
        for (const BloknetPost& p : s_liveCache.posts) s_view.allPosts.push_back(&p);
        for (const BloknetPost& p : state.sessionPosts) s_view.allPosts.push_back(&p);
        for (const BloknetPost& p : state.archivePosts) s_view.allPosts.push_back(&p);

        for (std::size_t& c : s_view.boardThreads) c = 0u;
        s_view.allThreads = 0u;
        s_view.thisFloorThreads = 0u;
        s_view.clueThreads = 0u;
        s_view.ops.clear();
        if (s_view.ops.capacity() < s_view.allPosts.size())
            s_view.ops.reserve(s_view.allPosts.size());

        for (const BloknetPost* p : s_view.allPosts) {
            if (p->parentId != 0u) continue;
            if (state.activeBoard == BloknetBoard::All || p->board == state.activeBoard) {
                if (thread_floor_match(*p, snap.floor) != FloorMatch::None)
                    ++s_view.thisFloorThreads;
                if (thread_is_clue(*p)) ++s_view.clueThreads;
            }
            if (thread_passes_scope(*p, state, snap.floor)) {
                const std::size_t bIdx = static_cast<std::size_t>(p->board);
                if (bIdx < static_cast<std::size_t>(BloknetBoard::Count)) {
                    ++s_view.boardThreads[bIdx];
                    ++s_view.allThreads;
                }
                if (state.activeBoard == BloknetBoard::All ||
                    p->board == state.activeBoard) {
                    s_view.ops.push_back(p);
                }
            }
        }

        const int curFl = snap.floor;
        std::stable_sort(s_view.ops.begin(), s_view.ops.end(),
                         [curFl](const BloknetPost* a, const BloknetPost* b) {
                             const bool aLive = a->liveSynth && a->pinned;
                             const bool bLive = b->liveSynth && b->pinned;
                             if (aLive != bLive) return aLive;
                             const int fa = thread_floor_key(*a);
                             const int fb = thread_floor_key(*b);
                             const bool aHere = (fa == curFl);
                             const bool bHere = (fb == curFl);
                             if (aHere != bHere) return aHere;
                             return fa < fb;
                         });

        s_view.opReplyCounts.assign(s_view.ops.size(), 0u);
        for (const BloknetPost* p : s_view.allPosts) {
            if (p->parentId == 0u) continue;
            for (std::size_t oi = 0u; oi < s_view.ops.size(); ++oi) {
                if (s_view.ops[oi]->id == p->parentId) {
                    ++s_view.opReplyCounts[oi];
                    break;
                }
            }
        }
    }
    const auto& s_allPosts = s_view.allPosts;
    const auto& s_ops = s_view.ops;

    char flTagBuf[24];
    format_floor_tag(snap.floor, flTagBuf, sizeof flTagBuf);

    ImGui::PushTextWrapPos(0.0f);
    const float hdrAvailW = ImGui::GetContentRegionAvail().x;
    const float hdrSp = ImGui::GetStyle().ItemSpacing.x;
    if (ImFont* hf = gpu::imgui_font_heading()) ImGui::PushFont(hf);
    ImGui::TextColored(crt::kPhosphor, "ХРУЩНЕТ :: ДОМОВАЯ СЕТЬ БЛОКА");
    if (gpu::imgui_font_heading()) ImGui::PopFont();
    float hdrX = ImGui::GetItemRectSize().x;
    auto hdr_chip = [&](const ImVec4& col, const char* txt) {
        const float cw = ImGui::CalcTextSize(txt).x;
        if (hdrX > 0.0f && hdrX + hdrSp + cw <= hdrAvailW) {
            ImGui::SameLine();
            hdrX += hdrSp + cw;
        } else {
            hdrX = cw;
        }
        ImGui::TextColored(col, "%s", txt);
    };
    {
        char nodeBuf[128];
        const char* fn = floor_name_short(snap.floor);
        if (fn)
            std::snprintf(nodeBuf, sizeof nodeBuf, "| УЗЕЛ %s (%s) | ЗАПИСЕЙ: %zu",
                          flTagBuf, fn, s_allPosts.size());
        else
            std::snprintf(nodeBuf, sizeof nodeBuf, "| УЗЕЛ %s | ЗАПИСЕЙ: %zu",
                          flTagBuf, s_allPosts.size());
        hdr_chip(crt::kPhosphorDim, nodeBuf);
    }
    if (snap.psi01 < 0.30f) {
        hdr_chip(crt::kDanger, "| СБОЙ СВЯЗИ УЗЛА");
    } else if (snap.psi01 < 0.50f) {
        hdr_chip(crt::kAmber, "| ПОМЕХИ УЗЛА");
    }
    if (snap.samosborActive) {
        hdr_chip(crt::kDanger, "| [!] САМОСБОР");
    } else if (snap.samosborWarning) {
        hdr_chip(crt::kAmber, "| [!] СИРЕНА");
    } else if (snap.powerOutages > 0u || snap.waterBreaches > 0u) {
        char avBuf[80];
        std::snprintf(avBuf, sizeof avBuf, "| АВАРИИ: ЭЛ %u / ВОДА %u",
                      static_cast<std::uint32_t>(snap.powerOutages),
                      static_cast<std::uint32_t>(snap.waterBreaches));
        hdr_chip(crt::kAmber, avBuf);
    }
    if (!state.loadedFromDisk) {
        ImGui::TextColored(crt::kAmber,
                           "АРХИВ БЛОКА НЕ ОТВЕЧАЕТ · ЛОКАЛЬНЫЕ ЗАПИСИ");
    }
    ImGui::PopTextWrapPos();
    draw_sector_summary(s_liveCache.summaryText, snap.safeNoFlicker);
    ImGui::Separator();

    const BloknetBoard kTabOrder[] = {
        BloknetBoard::Bred,
        BloknetBoard::Samosbor,
        BloknetBoard::Liquidator,
        BloknetBoard::Trade,
        BloknetBoard::Zhek,
        BloknetBoard::All,
    };
    if (!ImGui::GetIO().WantTextInput && !ImGui::IsAnyItemActive()) {
        for (std::size_t k = 0; k < sizeof(kTabOrder) / sizeof(kTabOrder[0]); ++k) {
            const ImGuiKey nk = static_cast<ImGuiKey>(ImGuiKey_1 + static_cast<int>(k));
            const ImGuiKey pk = static_cast<ImGuiKey>(ImGuiKey_Keypad1 + static_cast<int>(k));
            if (ImGui::IsKeyPressed(nk, false) || ImGui::IsKeyPressed(pk, false)) {
                state.activeBoard = kTabOrder[k];
                break;
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) {
            if (state.scopeFilter == BloknetScopeFilter::All)
                state.scopeFilter = BloknetScopeFilter::CurrentFloor;
            else if (state.scopeFilter == BloknetScopeFilter::CurrentFloor)
                state.scopeFilter = BloknetScopeFilter::CluesOnly;
            else
                state.scopeFilter = BloknetScopeFilter::All;
        }
    }
    const auto& boardThreads = s_view.boardThreads;
    const std::size_t allThreads = s_view.allThreads;
    const std::size_t thisFloorThreads = s_view.thisFloorThreads;
    const std::size_t clueThreads = s_view.clueThreads;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float availTabW = ImGui::GetContentRegionAvail().x;
    float rowTabX = 0.0f;
    for (std::size_t i = 0; i < sizeof(kTabOrder) / sizeof(kTabOrder[0]); ++i) {
        const BloknetBoard b = kTabOrder[i];
        const std::size_t cnt = (b == BloknetBoard::All)
                                    ? allThreads
                                    : boardThreads[static_cast<std::size_t>(b)];
        char label[128];
        format_board_tab(i + 1u, b, cnt, label, sizeof label);
        const float btnW = ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f;
        if (i > 0 && rowTabX + style.ItemSpacing.x + btnW <= availTabW) {
            ImGui::SameLine();
            rowTabX += style.ItemSpacing.x + btnW;
        } else {
            rowTabX = btnW;
        }
        const bool active = (state.activeBoard == b);
        const ImVec4 col =
            active ? crt::kAmber
                   : ((b == BloknetBoard::Samosbor &&
                       (snap.samosborActive || snap.samosborWarning))
                          ? crt::kDanger
                          : crt::kPhosphor);
        if (crt_button(label, col)) {
            state.activeBoard = b;
        }
    }
    {
        auto scope_btn = [&](const char* lbl, BloknetScopeFilter target,
                             const ImVec4& activeCol, bool firstScope) {
            const float btnW = ImGui::CalcTextSize(lbl).x + style.FramePadding.x * 2.0f;
            if (!firstScope && rowTabX + style.ItemSpacing.x + btnW <= availTabW) {
                ImGui::SameLine();
                rowTabX += style.ItemSpacing.x + btnW;
            } else if (firstScope && rowTabX + style.ItemSpacing.x + btnW <= availTabW) {
                ImGui::SameLine();
                rowTabX += style.ItemSpacing.x + btnW;
            } else {
                rowTabX = btnW;
            }
            const bool active = (state.scopeFilter == target);
            if (crt_button(lbl, active ? activeCol : crt::kPhosphorDim)) {
                state.scopeFilter = target;
            }
        };
        char flBtn[96], clueBtn[96];
        std::snprintf(flBtn, sizeof flBtn, "[ ЭТОТ ЭТАЖ %s · %zu ]",
                      flTagBuf, thisFloorThreads);
        std::snprintf(clueBtn, sizeof clueBtn, "[ НАВОДКИ И ТАЙНИКИ · %zu ]",
                      clueThreads);
        scope_btn("[ ВСЕ ЭТАЖИ ]", BloknetScopeFilter::All, crt::kAmber, true);
        scope_btn(flBtn, BloknetScopeFilter::CurrentFloor, crt::kAmber, false);
        scope_btn(clueBtn, BloknetScopeFilter::CluesOnly, crt::kPhosphor, false);
    }
    ImGui::Separator();

    const BloknetPost* selectedOp = nullptr;
    for (const BloknetPost* op : s_ops) {
        if (op->id == state.selectedThreadId) {
            selectedOp = op;
            break;
        }
    }
    if (selectedOp == nullptr) {
        for (const BloknetPost* p : s_allPosts) {
            if (p->parentId == 0u && p->id == state.selectedThreadId) {
                selectedOp = p;
                break;
            }
        }
    }
    if (selectedOp == nullptr && !s_ops.empty()) {
        selectedOp = s_ops[0];
        state.selectedThreadId = selectedOp->id;
    }

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const bool stacked = avail.x < 560.0f;
    const float leftW = stacked
                            ? 0.0f
                            : std::clamp(avail.x * 0.37f, std::min(280.0f, avail.x * 0.45f), 400.0f);
    const float leftH = stacked ? std::clamp(avail.y * 0.34f, 120.0f, 240.0f) : 0.0f;

    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, crt::kPanel);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, crt::kPhosphorDim);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, crt::kPhosphor);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, crt::kAmber);
    if (ImGui::BeginChild("##bloknet_threads", ImVec2(leftW, leftH), true,
                          ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
        if (liveRebuilt) {
            ImGui::SetScrollY(std::min(s_threadsScrollY, ImGui::GetScrollMaxY()));
        }
        if (crt_button(state.composeNewThread ? "[ ОТМЕНА НОВОЙ ТЕМЫ ]"
                                              : "[ + НОВАЯ ТЕМА ]",
                       state.composeNewThread ? crt::kAmber : crt::kPhosphor,
                       ImVec2(-1.0f, 0.0f))) {
            state.composeNewThread = !state.composeNewThread;
            state.statusMsg.clear();
        }
        ImGui::Separator();

        auto select_thread = [&](const BloknetPost* op) {
            state.selectedThreadId = op->id;
            state.composeNewThread = false;
            state.statusMsg.clear();
            s_navScrollPending = true;
        };
        if (!s_ops.empty() && !ImGui::GetIO().WantTextInput &&
            ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
            std::size_t selIdx = 0u;
            bool selKnown = false;
            for (std::size_t i = 0; i < s_ops.size(); ++i) {
                if (s_ops[i]->id == state.selectedThreadId) {
                    selIdx = i;
                    selKnown = true;
                    break;
                }
            }
            if (!selKnown) select_thread(s_ops[0]);
            int delta = 0;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_W, true) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadDpadUp, true)) {
                delta = -1;
            }
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true) ||
                ImGui::IsKeyPressed(ImGuiKey_S, true) ||
                ImGui::IsKeyPressed(ImGuiKey_GamepadDpadDown, true)) {
                delta = 1;
            }
            if (delta < 0) {
                select_thread(s_ops[(selIdx == 0u) ? s_ops.size() - 1u
                                                   : selIdx - 1u]);
            } else if (delta > 0) {
                select_thread(s_ops[(selIdx + 1u) % s_ops.size()]);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) {
                select_thread(s_ops.front());
            }
            if (ImGui::IsKeyPressed(ImGuiKey_End, false)) {
                select_thread(s_ops.back());
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) {
                state.selectedThreadId = s_ops[selIdx]->id;
                state.composeNewThread = false;
                state.statusMsg.clear();
                s_focusBodyPending = true;
            }
        }

        if (s_ops.empty()) {
            ImGui::PushTextWrapPos(0.0f);
            if (state.scopeFilter == BloknetScopeFilter::CurrentFloor) {
                ImGui::TextColored(
                    crt::kPhosphorDim,
                    "В разделе «%s» по этому этажу записей нет. Переключите фильтр на «Все этажи» или откройте новую тему.",
                    board_name(state.activeBoard));
            } else if (state.scopeFilter == BloknetScopeFilter::CluesOnly) {
                ImGui::TextColored(
                    crt::kPhosphorDim,
                    "В разделе «%s» наводок по тайникам нет. Сбросьте фильтр или откройте раздел «ВСЕ» [6].",
                    board_name(state.activeBoard));
            } else {
                ImGui::TextColored(
                    crt::kPhosphorDim,
                    "В разделе «%s» пока нет веток. Заведите первую тему или откройте «ВСЕ» [6].",
                    board_name(state.activeBoard));
            }
            ImGui::PopTextWrapPos();
            if (state.activeBoard != BloknetBoard::All ||
                state.scopeFilter != BloknetScopeFilter::All) {
                ImGui::Spacing();
                if (crt_button("[ Показать все записи ]", crt::kAmber,
                               ImVec2(-1.0f, 0.0f))) {
                    state.activeBoard = BloknetBoard::All;
                    state.scopeFilter = BloknetScopeFilter::All;
                }
            }
        } else {
            const float availW = std::max(120.0f, ImGui::GetContentRegionAvail().x);
            constexpr float kCardPadX = 8.0f;
            constexpr float kCardPadY = 5.0f;
            constexpr float kMetaGapY = 3.0f;
            const float textW = std::max(80.0f, availW - kCardPadX * 2.0f);
            const float lineH = ImGui::GetTextLineHeight();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            int lastFloorKey = kThreadFloorNone + 1;

            for (std::size_t opIdx = 0u; opIdx < s_ops.size(); ++opIdx) {
                const BloknetPost* op = s_ops[opIdx];
                const int fkey = thread_floor_key(*op);
                if (fkey != lastFloorKey) {
                    lastFloorKey = fkey;
                    if (fkey == kThreadFloorNone) {
                        ImGui::TextColored(crt::kPhosphorDim,
                                           "ОБЩИЙ КАНАЛ БЛОКА");
                    } else {
                        const char* fn = floor_name_short(fkey);
                        const bool isHere = (fkey == snap.floor);
                        if (fn) {
                            ImGui::TextColored(isHere ? crt::kPhosphor : crt::kAmber,
                                               "ЭТАЖ %d · %s%s", fkey, fn,
                                               isHere ? " [ВЫ ЗДЕСЬ]" : "");
                        } else {
                            ImGui::TextColored(isHere ? crt::kPhosphor : crt::kAmber,
                                               "ЭТАЖ %d%s", fkey,
                                               isHere ? " [ВЫ ЗДЕСЬ]" : "");
                        }
                    }
                    ImGui::Separator();
                }
                ImGui::PushID(static_cast<int>(op->id));
                const bool isSel = (selectedOp != nullptr && op->id == selectedOp->id);
                const std::size_t nRep = s_view.opReplyCounts[opIdx];
                const char* title = op->title.empty() ? "(без темы)" : op->title.c_str();
                const ImVec2 titleSz = ImGui::CalcTextSize(title, nullptr, false, textW);
                const float cardH = kCardPadY + titleSz.y + kMetaGapY + lineH + kCardPadY;

                const ImVec2 cardStart = ImGui::GetCursorPos();
                const ImVec2 cardScreen = ImGui::GetCursorScreenPos();
                if (ImGui::Selectable("##thr_card", isSel,
                                      ImGuiSelectableFlags_AllowOverlap,
                                      ImVec2(0.0f, cardH))) {
                    state.selectedThreadId = op->id;
                    state.composeNewThread = false;
                    state.statusMsg.clear();
                }
                if (s_navScrollPending && op->id == state.selectedThreadId) {
                    ImGui::SetScrollHereY(0.5f);
                    s_navScrollPending = false;
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0f);
                    if (!op->floorTag.empty())
                        ImGui::TextColored(crt::kPhosphorDim, "[%s]",
                                           op->floorTag.c_str());
                    ImGui::TextUnformatted(title);
                    if (!op->body.empty()) {
                        ImGui::Separator();
                        ImGui::TextWrapped("%s", op->body.c_str());
                    }
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
                const ImVec2 afterCard = ImGui::GetCursorPos();

                if (isSel) {
                    dl->AddRectFilled(
                        cardScreen,
                        ImVec2(cardScreen.x + 3.0f, cardScreen.y + cardH),
                        ImGui::GetColorU32(crt::kAmber));
                }

                const ImVec4 titleCol =
                    (op->liveSynth && snap.samosborActive &&
                     op->board == BloknetBoard::Samosbor)
                        ? crt::kDanger
                        : (isSel ? crt::kAmber
                                 : (op->pinned ? crt::kAmber : crt::kPhosphor));

                ImGui::SetCursorPos(ImVec2(cardStart.x + kCardPadX, cardStart.y + kCardPadY));
                ImGui::PushStyleColor(ImGuiCol_Text, titleCol);
                ImGui::PushTextWrapPos(cardStart.x + kCardPadX + textW);
                ImGui::TextUnformatted(title);
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();

                const float metaY = cardStart.y + kCardPadY + titleSz.y + kMetaGapY;
                char leftMeta[160];
                if (!op->floorTag.empty()) {
                    std::snprintf(leftMeta, sizeof leftMeta, "[%s]  [%s]",
                                  board_name(op->board), op->floorTag.c_str());
                } else {
                    std::snprintf(leftMeta, sizeof leftMeta, "[%s]",
                                  board_name(op->board));
                }
                const std::size_t safeLeft =
                    utf8_clamp_bytes(leftMeta, sizeof(leftMeta) - 1u);
                leftMeta[safeLeft] = '\0';

                const char* tagText = nullptr;
                ImVec4 tagCol = crt::kAmber;
                if (op->liveSynth && snap.samosborActive &&
                    op->board == BloknetBoard::Samosbor) {
                    tagText = "[ТРЕВОГА]";
                    tagCol = crt::kDanger;
                } else if (op->liveSynth && op->pinned) {
                    tagText = "[СВОДКА]";
                    tagCol = crt::kAmber;
                } else if (op->liveSynth && op->id >= kBloknetProcIdBase &&
                           op->id <= kBloknetProcIdMax) {
                    tagText = "[ЭФИР]";
                    tagCol = crt::kAmber;
                } else if (op->pinned) {
                    tagText = "[ВАЖНОЕ]";
                    tagCol = crt::kAmber;
                } else if (op->userAuthored) {
                    tagText = "[ВАША]";
                    tagCol = crt::kAmber;
                }

                char repBuf[32];
                std::snprintf(repBuf, sizeof repBuf, "%zu отв.", nRep);
                const float repW = ImGui::CalcTextSize(repBuf).x;
                const float rightLimit = cardStart.x + kCardPadX + textW;
                const float maxLeftX = rightLimit - repW - 8.0f;

                ImGui::SetCursorPos(ImVec2(cardStart.x + kCardPadX, metaY));
                ImGui::TextColored(crt::kPhosphorDim, "%s", leftMeta);
                float curX = cardStart.x + kCardPadX + ImGui::CalcTextSize(leftMeta).x;
                if (tagText != nullptr) {
                    const float tagW = ImGui::CalcTextSize(tagText).x;
                    if (curX + 6.0f + tagW <= maxLeftX) {
                        curX += 6.0f;
                        ImGui::SetCursorPos(ImVec2(curX, metaY));
                        ImGui::TextColored(tagCol, "%s", tagText);
                        curX += tagW;
                    }
                }
                char mentionBuf[80];
                mentionBuf[0] = '\0';
                if (state.scopeFilter == BloknetScopeFilter::CurrentFloor &&
                    thread_floor_match(*op, snap.floor) == FloorMatch::ByMention) {
                    std::snprintf(mentionBuf, sizeof mentionBuf, "[УПОМ. %s]",
                                  flTagBuf);
                } else if (state.scopeFilter != BloknetScopeFilter::CluesOnly &&
                           thread_is_clue(*op)) {
                    std::snprintf(mentionBuf, sizeof mentionBuf, "[НАВОДКА]");
                }
                if (mentionBuf[0] != '\0') {
                    const float menW = ImGui::CalcTextSize(mentionBuf).x;
                    if (curX + 6.0f + menW <= maxLeftX) {
                        curX += 6.0f;
                        ImGui::SetCursorPos(ImVec2(curX, metaY));
                        ImGui::TextColored(
                            state.scopeFilter == BloknetScopeFilter::CurrentFloor
                                ? crt::kPhosphorDim
                                : crt::kPhosphor,
                            "%s", mentionBuf);
                    }
                }

                const float repX = std::max(cardStart.x + kCardPadX, rightLimit - repW);
                ImGui::SetCursorPos(ImVec2(repX, metaY));
                ImGui::TextColored(isSel ? crt::kAmber : crt::kPhosphorDim, "%s", repBuf);

                ImGui::SetCursorPos(afterCard);
                ImGui::Separator();
                ImGui::PopID();
            }
        }
        s_threadsScrollY = ImGui::GetScrollY();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor(4);

    if (!stacked) ImGui::SameLine();

    if (ImGui::BeginChild("##bloknet_right", ImVec2(0.0f, 0.0f), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        const bool showTitleInput = state.composeNewThread || !selectedOp;
        const float statusExtraH =
            state.statusMsg.empty() ? 0.0f : ImGui::GetTextLineHeightWithSpacing();
        const float composerH =
            style.WindowPadding.y * 2.0f +
            ImGui::GetTextLineHeightWithSpacing() +
            (showTitleInput ? ImGui::GetFrameHeightWithSpacing() : 0.0f) +
            ImGui::GetFrameHeightWithSpacing() +
            ImGui::GetFrameHeight() +
            statusExtraH +
            8.0f;
        const float feedH = std::max(120.0f, ImGui::GetContentRegionAvail().y - composerH);

        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, crt::kPanel);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, crt::kPhosphorDim);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, crt::kPhosphor);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, crt::kAmber);
        if (ImGui::BeginChild("##bloknet_feed", ImVec2(0.0f, feedH), true,
                              ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            const std::uint32_t shownId = selectedOp ? selectedOp->id : 0u;
            if (shownId != s_feedShownId) {
                ImGui::SetScrollY(0.0f);
                s_feedShownId = shownId;
            } else if (liveRebuilt) {
                ImGui::SetScrollY(std::min(s_feedScrollY, ImGui::GetScrollMaxY()));
            }
            if (!selectedOp) {
                ImGui::TextColored(crt::kPhosphorDim,
                                   "Выберите ветку слева или заведите новую.");
            } else {
                render_post_card(*selectedOp, true, snap, state, s_allPosts);
                if (s_view.cachedRepliesFor != selectedOp->id) {
                    s_view.cachedRepliesFor = selectedOp->id;
                    s_view.replies.clear();
                    for (const BloknetPost* p : s_allPosts) {
                        if (p->parentId == selectedOp->id) {
                            s_view.replies.push_back(p);
                        }
                    }
                    std::sort(s_view.replies.begin(), s_view.replies.end(),
                              [](const BloknetPost* a, const BloknetPost* b) {
                                  return a->id < b->id;
                              });
                }
                for (const BloknetPost* rep : s_view.replies) {
                    render_post_card(*rep, false, snap, state, s_allPosts);
                }
            }
            s_feedScrollY = ImGui::GetScrollY();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor(4);

        if (ImGui::BeginChild("##bloknet_compose", ImVec2(0.0f, 0.0f), true)) {
            const BloknetBoard targetBoard =
                state.composeNewThread
                    ? (state.activeBoard == BloknetBoard::All ? BloknetBoard::Bred
                                                              : state.activeBoard)
                    : (selectedOp ? selectedOp->board : BloknetBoard::Bred);

            if (showTitleInput) {
                ImGui::TextColored(crt::kAmber, "НОВАЯ ТЕМА · %s (АНОНИМНО)",
                                   board_name(targetBoard));
                ImGui::SetNextItemWidth(-1.0f);
                ImGui::InputTextWithHint("##bn_title", "Заголовок темы...",
                                         state.titleInput, sizeof state.titleInput);
            } else {
                ImGui::TextColored(crt::kPhosphor, "ОТВЕТ В ВЕТКУ №%u · %s",
                                   static_cast<unsigned>(selectedOp->id),
                                   board_name(selectedOp->board));
            }

            ImGui::SetNextItemWidth(-1.0f);
            if (s_focusBodyPending) {
                ImGui::SetKeyboardFocusHere();
                s_focusBodyPending = false;
            }
            const bool enterSubmit = ImGui::InputTextWithHint(
                "##bn_body",
                showTitleInput ? "Текст сообщения..." : "Написать ответ в ветку...",
                state.bodyInput, sizeof state.bodyInput,
                ImGuiInputTextFlags_EnterReturnsTrue);

            if (crt_button("ОТПРАВИТЬ АНОНИМНО", crt::kPhosphor) || enterSubmit) {
                const std::string body = trim_copy(state.bodyInput);
                const std::string title = trim_copy(state.titleInput);
                const bool makeThread = state.composeNewThread || !selectedOp;
                if (body.empty()) {
                    state.statusMsg = "Пустое сообщение узел не примет: напишите текст.";
                } else if (makeThread && title.empty()) {
                    state.statusMsg = "Напишите заголовок темы.";
                } else {
                    BloknetPost np{};
                    np.id = state.nextLocalId++;
                    np.parentId = makeThread ? 0u : selectedOp->id;
                    np.board = targetBoard;
                    np.floorTag = flTagBuf;
                    np.authorTag = "Анон [Терминал]";
                    np.title = makeThread ? title : std::string{};
                    np.body = body;
                    np.userAuthored = true;
                    const std::uint32_t newId = np.id;
                    const std::uint32_t jumpId = makeThread ? np.id : selectedOp->id;
                    state.sessionPosts.push_back(std::move(np));
                    save_user_posts_sidecar(state.sessionPosts);
                    state.selectedThreadId = jumpId;
                    state.composeNewThread = false;
                    state.titleInput[0] = '\0';
                    state.bodyInput[0] = '\0';
                    char msg[128];
                    std::snprintf(msg, sizeof msg, "Запись №%u ушла в память узла.",
                                  static_cast<unsigned>(newId));
                    state.statusMsg = msg;
                }
            }
            if (!state.statusMsg.empty()) {
                ImGui::PushStyleColor(ImGuiCol_Text, crt::kAmber);
                ImGui::TextWrapped("%s", state.statusMsg.c_str());
                ImGui::PopStyleColor();
            } else {
                ImGui::TextColored(crt::kPhosphorDim,
                                   "[1-6] разделы · Tab фильтр · W/S ветки · Enter писать · Esc закрыть");
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
}

void draw_bloknet_ui(bool* p_open, BloknetUiState& state,
                     const BloknetLiveSnap& snap) {
    if (!p_open || !*p_open) return;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float maxW = std::max(280.0f, vp->WorkSize.x - 16.0f);
    const float maxH = std::max(240.0f, vp->WorkSize.y - 16.0f);
    const float winW = std::clamp(vp->WorkSize.x * 0.88f, std::min(320.0f, maxW), std::min(1240.0f, maxW));
    const float winH = std::clamp(vp->WorkSize.y * 0.88f, std::min(260.0f, maxH), std::min(840.0f, maxH));

    ImGui::SetNextWindowPos(
        ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f,
               vp->WorkPos.y + vp->WorkSize.y * 0.5f),
        ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(winW, winH), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(280.0f, maxW), std::min(240.0f, maxH)),
                                        ImVec2(maxW, maxH));

    if (ImGui::Begin("ХРУЩНЕТ :: ДОСКА БЛОКА###bloknet_win", p_open,
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoScrollWithMouse)) {
        const ImVec2 curPos = ImGui::GetWindowPos();
        const ImVec2 curSz = ImGui::GetWindowSize();
        const float minX = vp->WorkPos.x + 4.0f;
        const float minY = vp->WorkPos.y + 4.0f;
        const float maxX = std::max(minX, vp->WorkPos.x + vp->WorkSize.x - curSz.x - 4.0f);
        const float maxY = std::max(minY, vp->WorkPos.y + vp->WorkSize.y - curSz.y - 4.0f);
        const float clampedX = std::clamp(curPos.x, minX, maxX);
        const float clampedY = std::clamp(curPos.y, minY, maxY);
        if (std::abs(clampedX - curPos.x) > 0.5f || std::abs(clampedY - curPos.y) > 0.5f) {
            ImGui::SetWindowPos(ImVec2(clampedX, clampedY));
        }
        draw_bloknet_panel(state, snap);
        if (!ImGui::IsAnyItemActive() && !ImGui::GetIO().WantTextInput &&
            (ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
             ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false))) {
            if (state.composeNewThread) {
                state.composeNewThread = false;
                state.statusMsg.clear();
            } else {
                *p_open = false;
            }
        }
    }
    ImGui::End();
}

}
