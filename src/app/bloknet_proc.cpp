#include "app/bloknet_proc.h"

#include "core/calendar.h"
#include "core/rng.h"
#include "game/floor_kind.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace giga {

namespace {

constexpr std::uint32_t kProcIdStride = 10u;
constexpr std::uint32_t kProcIdSlots =
    (kBloknetProcIdMax - kBloknetProcIdBase + 1u) / kProcIdStride;
constexpr std::size_t kMaxThreadsPerSnap = 8u;

struct ExpandCtx {
    std::string_view floorTag;
    std::string_view floorNom;
    std::string_view floorLoc;
    std::string_view floorGen;
    std::string_view dateText;
    std::string_view eventText;
    std::string_view freqText;
    std::string_view cellText;
    std::string_view prevRefText;
    std::uint32_t count = 0;
};

std::uint64_t fnv_mix_u64(std::uint64_t h, std::uint64_t v) noexcept {
    h ^= v;
    h *= 1099511628211ull;
    return h;
}

std::uint64_t fnv_mix_sv(std::uint64_t h, std::string_view sv) noexcept {
    for (char ch : sv) {
        h ^= static_cast<unsigned char>(ch);
        h *= 1099511628211ull;
    }
    return fnv_mix_u64(h, 0xffull);
}

int normalize_floor(int floorNo) noexcept {
    for (const game::FloorClaimRow& r : game::kFloorClaims) {
        if (r.number == floorNo) return floorNo;
    }
    return game::kStartFloorNumber;
}

bool is_deep_or_anomalous_floor(int floorNo) noexcept {
    return floorNo <= 1 || floorNo == 5 || floorNo == 8 || floorNo == 15 ||
           floorNo == 16 || floorNo == 20;
}

std::uint8_t psi_stage_of(float psi01) noexcept {
    if (psi01 < 0.30f) return 2u;
    if (psi01 < 0.50f) return 1u;
    return 0u;
}

std::string_view lookup_floor_slot(BloknetSlot slot, int floorNo) noexcept {
    const std::size_t si = static_cast<std::size_t>(slot);
    if (si >= kBloknetSlotCount) return {};
    const std::size_t off = kBloknetSlotOffset[si];
    const std::size_t cnt = kBloknetSlotSize[si];
    const int target = normalize_floor(floorNo);
    std::string_view fallback;
    for (std::size_t i = 0; i < cnt; ++i) {
        const BloknetGrammarRow& row = kBloknetGrammarRows[off + i];
        if (row.slot != slot) continue;
        if (fallback.empty()) fallback = row.textRu;
        if (row.floorFilter == target) return row.textRu;
    }
    return fallback;
}

std::string_view lookup_event_prefix(BloknetProcEventKind kind) noexcept {
    const std::size_t si = static_cast<std::size_t>(BloknetSlot::EventPrefix);
    const std::size_t off = kBloknetSlotOffset[si];
    const std::size_t cnt = kBloknetSlotSize[si];
    const std::size_t idx = static_cast<std::size_t>(kind);
    if (idx < cnt) return kBloknetGrammarRows[off + idx].textRu;
    return cnt > 0u ? kBloknetGrammarRows[off].textRu : std::string_view{};
}

bool row_matches(const BloknetGrammarRow& row, BloknetTopic topic,
                 BloknetArchetype arch, int floorNo,
                 bool strictTopic, bool strictArch,
                 bool floorSpecificOnly) noexcept {
    if (strictTopic) {
        if (row.topic != topic) return false;
    } else if (row.topic != BloknetTopic::Any && row.topic != topic) {
        return false;
    }
    if (strictArch) {
        if (row.archetype != arch) return false;
    } else if (row.archetype != BloknetArchetype::Any && row.archetype != arch) {
        return false;
    }
    if (floorSpecificOnly) {
        return row.floorFilter == floorNo;
    }
    return row.floorFilter == kBloknetAnyFloor || row.floorFilter == floorNo;
}

std::size_t pick_row_index(BloknetSlot slot, BloknetTopic topic,
                           BloknetArchetype arch, int floorNo,
                           std::uint32_t rngWord,
                           const std::size_t* excludeIdx,
                           std::size_t excludeCount,
                           bool preferFloorSpecific) noexcept {
    const std::size_t si = static_cast<std::size_t>(slot);
    if (si >= kBloknetSlotCount) return kBloknetGrammarCount;
    const std::size_t off = kBloknetSlotOffset[si];
    const std::size_t cnt = kBloknetSlotSize[si];
    if (cnt == 0u) return kBloknetGrammarCount;

    auto is_excluded = [&](std::size_t absIdx) noexcept {
        for (std::size_t e = 0; e < excludeCount; ++e) {
            if (excludeIdx[e] == absIdx) return true;
        }
        return false;
    };

    auto try_pass = [&](bool strictTopic, bool strictArch,
                        bool floorOnly, bool honorExcl) noexcept -> std::size_t {
        std::uint32_t totalW = 0u;
        for (std::size_t i = 0; i < cnt; ++i) {
            const std::size_t absIdx = off + i;
            if (honorExcl && is_excluded(absIdx)) continue;
            const BloknetGrammarRow& row = kBloknetGrammarRows[absIdx];
            if (!row_matches(row, topic, arch, floorNo,
                             strictTopic, strictArch, floorOnly)) {
                continue;
            }
            totalW += row.weight;
        }
        if (totalW == 0u) return kBloknetGrammarCount;
        std::uint32_t pick = rngWord % totalW;
        for (std::size_t i = 0; i < cnt; ++i) {
            const std::size_t absIdx = off + i;
            if (honorExcl && is_excluded(absIdx)) continue;
            const BloknetGrammarRow& row = kBloknetGrammarRows[absIdx];
            if (!row_matches(row, topic, arch, floorNo,
                             strictTopic, strictArch, floorOnly)) {
                continue;
            }
            if (pick < row.weight) return absIdx;
            pick -= row.weight;
        }
        return kBloknetGrammarCount;
    };

    if (preferFloorSpecific) {
        std::size_t r = try_pass(true, true, true, true);
        if (r < kBloknetGrammarCount) return r;
        r = try_pass(false, false, true, true);
        if (r < kBloknetGrammarCount) return r;
    }

    std::size_t r = try_pass(true, true, false, true);
    if (r < kBloknetGrammarCount) return r;
    r = try_pass(true, false, false, true);
    if (r < kBloknetGrammarCount) return r;
    r = try_pass(false, true, false, true);
    if (r < kBloknetGrammarCount) return r;
    r = try_pass(false, false, false, true);
    if (r < kBloknetGrammarCount) return r;
    r = try_pass(true, true, false, false);
    if (r < kBloknetGrammarCount) return r;
    r = try_pass(false, false, false, false);
    if (r < kBloknetGrammarCount) return r;
    return off + (rngWord % cnt);
}

void append_u32(std::string& out, std::uint32_t v) {
    char buf[16];
    const int n = std::snprintf(buf, sizeof buf, "%u",
                                static_cast<unsigned>(v));
    if (n > 0) out.append(buf, static_cast<std::size_t>(n));
}

void expand_text(std::string_view tmpl, const ExpandCtx& ctx,
                 std::string& out) {
    out.clear();
    if (tmpl.empty()) return;
    out.reserve(tmpl.size() + 64u);
    std::size_t pos = 0u;
    while (pos < tmpl.size()) {
        const std::size_t open = tmpl.find('{', pos);
        if (open == std::string_view::npos) {
            out.append(tmpl.substr(pos));
            break;
        }
        out.append(tmpl.substr(pos, open - pos));
        const std::size_t close = tmpl.find('}', open + 1u);
        if (close == std::string_view::npos) {
            out.append(tmpl.substr(open));
            break;
        }
        const std::string_view key =
            tmpl.substr(open + 1u, close - open - 1u);
        if (key == "floor_nom") {
            out.append(ctx.floorNom);
        } else if (key == "floor_loc") {
            out.append(ctx.floorLoc);
        } else if (key == "floor_gen") {
            out.append(ctx.floorGen);
        } else if (key == "floor_tag") {
            out.append(ctx.floorTag);
        } else if (key == "date") {
            out.append(ctx.dateText);
        } else if (key == "event") {
            out.append(ctx.eventText);
        } else if (key == "count") {
            append_u32(out, ctx.count);
        } else if (key == "freq") {
            out.append(ctx.freqText);
        } else if (key == "cell") {
            out.append(ctx.cellText);
        } else if (key == "prev_ref") {
            out.append(ctx.prevRefText);
        }
        pos = close + 1u;
    }
}

BloknetProcBoard board_for_topic(BloknetTopic topic, bool isMadness,
                                 bool samosborHot) noexcept {
    if (isMadness && samosborHot) return BloknetProcBoard::Samosbor;
    switch (topic) {
        case BloknetTopic::Samosbor: return BloknetProcBoard::Samosbor;
        case BloknetTopic::Combat:   return BloknetProcBoard::Liquidator;
        case BloknetTopic::Hazard:   return BloknetProcBoard::Zhek;
        case BloknetTopic::Trade:    return BloknetProcBoard::Trade;
        case BloknetTopic::Anomaly:  return BloknetProcBoard::Bred;
        case BloknetTopic::Floor:    return BloknetProcBoard::Bred;
        case BloknetTopic::Any:
        case BloknetTopic::Count:    break;
    }
    return BloknetProcBoard::Bred;
}

BloknetTopic topic_for_event(BloknetProcEventKind kind) noexcept {
    switch (kind) {
        case BloknetProcEventKind::SamosborWarning:
        case BloknetProcEventKind::SamosborActive:
        case BloknetProcEventKind::SamosborAftermath:
            return BloknetTopic::Samosbor;
        case BloknetProcEventKind::ChronicleKill:
        case BloknetProcEventKind::ChronicleStrike:
            return BloknetTopic::Combat;
        case BloknetProcEventKind::PowerOutage:
        case BloknetProcEventKind::WaterBreach:
        case BloknetProcEventKind::MacroAccident:
            return BloknetTopic::Hazard;
        case BloknetProcEventKind::ChronicleRob:
            return BloknetTopic::Trade;
        case BloknetProcEventKind::MacroYearTurn:
            return BloknetTopic::Anomaly;
        case BloknetProcEventKind::ChronicleHeal:
        case BloknetProcEventKind::ChronicleToilet:
        case BloknetProcEventKind::MacroMigration:
        case BloknetProcEventKind::MacroBirth:
        case BloknetProcEventKind::MacroMarriage:
        case BloknetProcEventKind::None:
        case BloknetProcEventKind::Count:
            return BloknetTopic::Floor;
    }
    return BloknetTopic::Floor;
}

BloknetArchetype op_archetype_for_topic(BloknetTopic topic, bool isMadness,
                                        std::uint32_t rng) noexcept {
    if (isMadness) return BloknetArchetype::Madness;
    const std::uint32_t r = rng % 100u;
    switch (topic) {
        case BloknetTopic::Samosbor:
            if (r < 40u) return BloknetArchetype::Liquidator;
            if (r < 75u) return BloknetArchetype::Resident;
            if (r < 92u) return BloknetArchetype::Scientist;
            return BloknetArchetype::Trader;
        case BloknetTopic::Combat:
            if (r < 55u) return BloknetArchetype::Liquidator;
            if (r < 85u) return BloknetArchetype::Resident;
            return BloknetArchetype::Scientist;
        case BloknetTopic::Hazard:
            if (r < 45u) return BloknetArchetype::Resident;
            if (r < 75u) return BloknetArchetype::Scientist;
            if (r < 92u) return BloknetArchetype::Liquidator;
            return BloknetArchetype::Trader;
        case BloknetTopic::Trade:
            if (r < 65u) return BloknetArchetype::Trader;
            if (r < 88u) return BloknetArchetype::Resident;
            return BloknetArchetype::Scientist;
        case BloknetTopic::Anomaly:
            if (r < 45u) return BloknetArchetype::Scientist;
            if (r < 80u) return BloknetArchetype::Resident;
            return BloknetArchetype::Liquidator;
        case BloknetTopic::Floor:
        case BloknetTopic::Any:
        case BloknetTopic::Count:
            if (r < 42u) return BloknetArchetype::Resident;
            if (r < 68u) return BloknetArchetype::Liquidator;
            if (r < 86u) return BloknetArchetype::Trader;
            return BloknetArchetype::Scientist;
    }
    return BloknetArchetype::Resident;
}

BloknetTopic pick_shift_topic(int floorNo, const BloknetProcInput& in,
                              std::uint32_t rng) noexcept {
    if (in.samosborActive || in.samosborWarning) {
        const std::uint32_t r = rng % 100u;
        if (r < 45u) return BloknetTopic::Samosbor;
        if (r < 65u) return BloknetTopic::Anomaly;
        if (r < 82u) return BloknetTopic::Hazard;
        return BloknetTopic::Combat;
    }
    if (floorNo == 14 || floorNo == 19) {
        const std::uint32_t r = rng % 100u;
        if (r < 50u) return BloknetTopic::Trade;
        if (r < 75u) return BloknetTopic::Floor;
        if (r < 88u) return BloknetTopic::Combat;
        return BloknetTopic::Hazard;
    }
    if (floorNo == 7 || floorNo == 3 || floorNo == 13 || floorNo == 18 ||
        floorNo == -2) {
        const std::uint32_t r = rng % 100u;
        if (r < 38u) return BloknetTopic::Hazard;
        if (r < 60u) return BloknetTopic::Floor;
        if (r < 78u) return BloknetTopic::Anomaly;
        if (r < 90u) return BloknetTopic::Samosbor;
        return BloknetTopic::Trade;
    }
    if (floorNo == 15 || floorNo == 1 || floorNo == 16 || floorNo == 20) {
        const std::uint32_t r = rng % 100u;
        if (r < 32u) return BloknetTopic::Anomaly;
        if (r < 58u) return BloknetTopic::Combat;
        if (r < 80u) return BloknetTopic::Samosbor;
        return BloknetTopic::Floor;
    }
    static constexpr BloknetTopic kCycle[6] = {
        BloknetTopic::Floor,
        BloknetTopic::Trade,
        BloknetTopic::Hazard,
        BloknetTopic::Combat,
        BloknetTopic::Anomaly,
        BloknetTopic::Samosbor,
    };
    return kCycle[rng % 6u];
}

int pick_sector_floor(std::uint32_t rng, int avoidFloor) noexcept {
    constexpr std::size_t n = game::kFloorClaimCount;
    std::size_t idx = static_cast<std::size_t>(rng % static_cast<std::uint32_t>(n));
    if (game::kFloorClaims[idx].number == avoidFloor) {
        idx = (idx + 1u) % n;
    }
    return game::kFloorClaims[idx].number;
}

std::string_view extract_tail_words_utf8(std::string_view text,
                                         std::size_t maxWords) noexcept {
    while (!text.empty() &&
           (text.back() == ' ' || text.back() == '\n' || text.back() == '\r')) {
        text.remove_suffix(1u);
    }
    if (text.empty()) return {};
    std::size_t spaces = 0u;
    std::size_t pos = text.size();
    while (pos > 0u) {
        --pos;
        if (text[pos] == '\n') {
            return text.substr(pos + 1u);
        }
        if (text[pos] == ' ') {
            ++spaces;
            if (spaces >= maxWords) {
                return text.substr(pos + 1u);
            }
        }
    }
    return text;
}

void append_madness_glitch(std::string& body, const ExpandCtx& ctx,
                           std::uint32_t rng, bool addEcho) {
    const std::size_t gIdx =
        pick_row_index(BloknetSlot::MadGlitch, BloknetTopic::Any,
                       BloknetArchetype::Madness, kBloknetAnyFloor,
                       rng, nullptr, 0u, false);
    if (gIdx < kBloknetGrammarCount) {
        std::string line;
        expand_text(kBloknetGrammarRows[gIdx].textRu, ctx, line);
        if (!line.empty()) {
            if (!body.empty()) body.push_back('\n');
            body += line;
        }
    }
    if (addEcho) {
        std::string_view tail = extract_tail_words_utf8(body, 3u);
        while (!tail.empty() &&
               (tail.front() == ' ' || tail.front() == '-' ||
                tail.front() == '.' || tail.front() == ',')) {
            tail.remove_prefix(1u);
        }
        if (tail.size() >= 3u &&
            static_cast<unsigned char>(tail[0]) == 0xE2u &&
            static_cast<unsigned char>(tail[1]) == 0x80u &&
            static_cast<unsigned char>(tail[2]) == 0x94u) {
            tail.remove_prefix(3u);
            while (!tail.empty() && tail.front() == ' ') tail.remove_prefix(1u);
        }
        if (tail.size() >= 6u && tail.size() <= 72u &&
            bloknet_proc_valid_utf8(tail)) {
            const std::string tailCopy(tail);
            if (body.size() >= 3u && body.compare(body.size() - 3u, 3u, "...") == 0) {
                body.push_back(' ');
            } else {
                body += " ... ";
            }
            body += tailCopy;
        }
    }
}

std::uint32_t alloc_thread_base_id(std::uint32_t threadHash,
                                   std::array<std::uint32_t, kMaxThreadsPerSnap>& usedBases,
                                   std::size_t& usedCount) noexcept {
    std::uint32_t slot = threadHash % kProcIdSlots;
    for (std::size_t probe = 0u; probe < kProcIdSlots; ++probe) {
        const std::uint32_t cand =
            kBloknetProcIdBase + ((slot + static_cast<std::uint32_t>(probe)) % kProcIdSlots) * kProcIdStride;
        bool taken = false;
        for (std::size_t i = 0u; i < usedCount; ++i) {
            if (usedBases[i] == cand) {
                taken = true;
                break;
            }
        }
        if (!taken) {
            if (usedCount < kMaxThreadsPerSnap) usedBases[usedCount++] = cand;
            return cand;
        }
    }
    return kBloknetProcIdBase;
}

void emit_procedural_thread(const BloknetProcInput& in,
                            int rawFloor,
                            std::uint64_t eventTick,
                            BloknetTopic topic,
                            BloknetProcEventKind evKind,
                            std::string_view eventSummary,
                            std::uint32_t eventCount,
                            std::uint32_t threadSeed,
                            bool forcePin,
                            std::array<std::uint32_t, kMaxThreadsPerSnap>& usedBases,
                            std::size_t& usedCount,
                            std::vector<BloknetProcPost>& out) {
    const int floorNo = normalize_floor(rawFloor);
    const std::uint32_t madPct = bloknet_proc_madness_pct(
        floorNo, in.psi01, in.samosborWarning, in.samosborActive,
        in.samosborAftermath);
    const bool opMadness = (hash2(threadSeed, 0x101u) % 100u) < madPct;
    const BloknetArchetype opArch =
        op_archetype_for_topic(topic, opMadness, hash2(threadSeed, 0x102u));
    const BloknetProcBoard defaultBoard =
        board_for_topic(topic, opMadness,
                        in.samosborActive || in.samosborWarning);

    char dateBuf[32] = {};
    (void)calendar_date_text(eventTick, dateBuf, sizeof dateBuf);

    static constexpr std::uint32_t kFreqs[12] = {
        3810u, 4125u, 4480u, 4625u, 4890u, 5120u,
        5440u, 5790u, 6115u, 6420u, 6885u, 7140u,
    };
    char freqBuf[16] = {};
    std::snprintf(freqBuf, sizeof freqBuf, "%u",
                  static_cast<unsigned>(kFreqs[hash2(threadSeed, 0x103u) % 12u]));

    char cellBuf[16] = {};
    const std::uint32_t cellNo = 4u + (hash2(threadSeed, 0x104u) % 38u);
    std::snprintf(cellBuf, sizeof cellBuf, "%u", static_cast<unsigned>(cellNo));

    ExpandCtx ctx{};
    ctx.floorTag = lookup_floor_slot(BloknetSlot::FloorTag, floorNo);
    ctx.floorNom = lookup_floor_slot(BloknetSlot::FloorNom, floorNo);
    ctx.floorLoc = lookup_floor_slot(BloknetSlot::FloorLoc, floorNo);
    ctx.floorGen = lookup_floor_slot(BloknetSlot::FloorGen, floorNo);
    ctx.dateText = dateBuf;
    ctx.eventText = eventSummary;
    ctx.freqText = freqBuf;
    ctx.cellText = cellBuf;
    ctx.count = eventCount;

    const std::uint32_t opId =
        alloc_thread_base_id(hash2(threadSeed, 0x105u), usedBases, usedCount);

    BloknetProcPost op{};
    op.id = opId;
    op.parentId = 0u;
    op.board = defaultBoard;
    op.topic = topic;
    op.archetype = opArch;
    op.pinned = forcePin;
    op.isMadness = opMadness;
    op.floorTag = std::string(ctx.floorTag);

    const std::size_t auIdx = pick_row_index(
        BloknetSlot::Author, BloknetTopic::Any, opArch, floorNo,
        hash2(threadSeed, 0x106u), nullptr, 0u, false);
    if (auIdx < kBloknetGrammarCount) {
        expand_text(kBloknetGrammarRows[auIdx].textRu, ctx, op.authorTag);
    }

    const BloknetTopic titleTopic = opMadness ? BloknetTopic::Any : topic;
    const BloknetArchetype titleArch =
        opMadness ? BloknetArchetype::Madness : BloknetArchetype::Any;
    const bool preferFloorTitle =
        !opMadness && (hash2(threadSeed, 0x107u) % 100u) < 45u;
    const std::size_t tiIdx = pick_row_index(
        BloknetSlot::Title, titleTopic, titleArch, floorNo,
        hash2(threadSeed, 0x108u), nullptr, 0u, preferFloorTitle);
    std::string rawTitle;
    if (tiIdx < kBloknetGrammarCount) {
        const BloknetGrammarRow& tiRow = kBloknetGrammarRows[tiIdx];
        if (tiRow.board != BloknetProcBoard::Any) {
            op.board = tiRow.board;
        }
        expand_text(tiRow.textRu, ctx, rawTitle);
    }
    const BloknetProcBoard board = op.board;
    op.title = std::string(ctx.dateText);
    op.title.push_back(' ');
    op.title += rawTitle;

    std::string body;
    body.reserve(512u);

    const bool evNeedsSummary =
        evKind >= BloknetProcEventKind::ChronicleKill &&
        evKind <= BloknetProcEventKind::MacroYearTurn;
    const BloknetProcEventKind effectiveEvKind =
        (evNeedsSummary && eventSummary.empty()) ? BloknetProcEventKind::None
                                                 : evKind;
    const std::string_view evPrefixTmpl = lookup_event_prefix(effectiveEvKind);
    if (!evPrefixTmpl.empty() &&
        (effectiveEvKind != BloknetProcEventKind::None || !eventSummary.empty())) {
        std::string evLine;
        expand_text(evPrefixTmpl, ctx, evLine);
        if (!evLine.empty()) {
            body += evLine;
            body.push_back('\n');
        }
    }

    const std::size_t ldIdx = pick_row_index(
        BloknetSlot::OpLead, titleTopic, titleArch, floorNo,
        hash2(threadSeed, 0x109u), nullptr, 0u,
        !opMadness && (hash2(threadSeed, 0x10au) % 100u) < 40u);
    if (ldIdx < kBloknetGrammarCount) {
        std::string ld;
        expand_text(kBloknetGrammarRows[ldIdx].textRu, ctx, ld);
        body += ld;
    }

    const bool useFloorDetail =
        !opMadness && (hash2(threadSeed, 0x10bu) % 100u) < 50u;
    const std::size_t dtIdx = pick_row_index(
        BloknetSlot::OpDetail, titleTopic, titleArch, floorNo,
        hash2(threadSeed, 0x10cu), nullptr, 0u, useFloorDetail);
    if (dtIdx < kBloknetGrammarCount) {
        std::string dt;
        expand_text(kBloknetGrammarRows[dtIdx].textRu, ctx, dt);
        if (!dt.empty()) {
            if (!body.empty()) body.push_back('\n');
            body += dt;
        }
    }

    const std::size_t clIdx = pick_row_index(
        BloknetSlot::OpClose, titleTopic, titleArch, floorNo,
        hash2(threadSeed, 0x10du), nullptr, 0u, false);
    if (clIdx < kBloknetGrammarCount) {
        std::string cl;
        expand_text(kBloknetGrammarRows[clIdx].textRu, ctx, cl);
        if (!cl.empty()) {
            if (!body.empty()) body.push_back('\n');
            body += cl;
        }
    }

    if (opMadness || (madPct >= 30u && (hash2(threadSeed, 0x10eu) % 100u) < 35u)) {
        append_madness_glitch(body, ctx, hash2(threadSeed, 0x10fu),
                              opMadness && (hash2(threadSeed, 0x110u) % 100u) < 55u);
    }

    op.body = std::move(body);
    out.push_back(std::move(op));

    const std::uint32_t nReplies = 2u + (hash2(threadSeed, 0x200u) % 4u);
    std::array<std::size_t, 6> usedReplies{};
    std::size_t usedReplyCount = 0u;
    std::array<std::size_t, 6> usedQuips{};
    std::size_t usedQuipCount = 0u;
    std::array<std::size_t, 6> usedAuthors{};
    std::size_t usedAuthorCount = 0u;
    if (auIdx < kBloknetGrammarCount) usedAuthors[usedAuthorCount++] = auIdx;

    static constexpr BloknetArchetype kNormalPool[4] = {
        BloknetArchetype::Liquidator,
        BloknetArchetype::Resident,
        BloknetArchetype::Scientist,
        BloknetArchetype::Trader,
    };

    BloknetArchetype prevArch = opArch;
    bool hadMadReply = false;

    for (std::uint32_t r = 0u; r < nReplies; ++r) {
        const std::uint32_t rSeed = hash3(threadSeed, 0x300u + r, opId);
        bool repMad = false;
        const std::uint32_t repMadThreshold =
            opMadness ? std::min<std::uint32_t>(70u, madPct + 25u) : madPct;
        if (!hadMadReply && (r == nReplies - 1u || opMadness)) {
            repMad = (hash2(rSeed, 0x301u) % 100u) < repMadThreshold;
        } else if (hadMadReply && madPct >= 35u) {
            repMad = (hash2(rSeed, 0x302u) % 100u) < (madPct / 2u);
        }
        if (repMad) hadMadReply = true;

        BloknetArchetype repArch = BloknetArchetype::Resident;
        if (repMad) {
            repArch = BloknetArchetype::Madness;
        } else {
            std::uint32_t start = hash2(rSeed, 0x303u) % 4u;
            repArch = kNormalPool[start];
            if (repArch == prevArch) {
                repArch = kNormalPool[(start + 1u + (r % 3u)) % 4u];
            }
        }
        prevArch = repArch;

        const std::uint32_t repId = opId + 1u + r;
        const bool quotePrev =
            (r > 0u) && ((hash2(rSeed, 0x304u) % 100u) < 42u);
        const std::uint32_t quoteTarget = quotePrev ? (repId - 1u) : opId;

        char refBuf[24] = {};
        std::snprintf(refBuf, sizeof refBuf, ">>%u",
                      static_cast<unsigned>(quoteTarget));
        ctx.prevRefText = refBuf;

        BloknetProcPost rep{};
        rep.id = repId;
        rep.parentId = opId;
        rep.board = board;
        rep.topic = topic;
        rep.archetype = repArch;
        rep.pinned = false;
        rep.isMadness = repMad;

        const bool sameFloorReply = (hash2(rSeed, 0x305u) % 100u) < 70u;
        const int repFloor = sameFloorReply
                                 ? floorNo
                                 : pick_sector_floor(hash2(rSeed, 0x306u), floorNo);
        rep.floorTag =
            std::string(lookup_floor_slot(BloknetSlot::FloorTag, repFloor));

        const std::size_t rAuIdx = pick_row_index(
            BloknetSlot::Author, BloknetTopic::Any, repArch, repFloor,
            hash2(rSeed, 0x307u), usedAuthors.data(), usedAuthorCount, false);
        if (rAuIdx < kBloknetGrammarCount) {
            if (usedAuthorCount < usedAuthors.size())
                usedAuthors[usedAuthorCount++] = rAuIdx;
            expand_text(kBloknetGrammarRows[rAuIdx].textRu, ctx, rep.authorTag);
        }

        std::string rBody(refBuf);
        rBody.push_back('\n');

        const std::size_t rmIdx = pick_row_index(
            BloknetSlot::ReplyMain, topic, repArch, floorNo,
            hash2(rSeed, 0x308u), usedReplies.data(), usedReplyCount, false);
        if (rmIdx < kBloknetGrammarCount) {
            if (usedReplyCount < usedReplies.size())
                usedReplies[usedReplyCount++] = rmIdx;
            std::string mainLine;
            expand_text(kBloknetGrammarRows[rmIdx].textRu, ctx, mainLine);
            rBody += mainLine;
        }

        if ((hash2(rSeed, 0x309u) % 100u) < 55u) {
            const std::size_t rqIdx = pick_row_index(
                BloknetSlot::ReplyQuip, topic, repArch, floorNo,
                hash2(rSeed, 0x30au), usedQuips.data(), usedQuipCount, false);
            if (rqIdx < kBloknetGrammarCount) {
                if (usedQuipCount < usedQuips.size())
                    usedQuips[usedQuipCount++] = rqIdx;
                std::string quip;
                expand_text(kBloknetGrammarRows[rqIdx].textRu, ctx, quip);
                if (!quip.empty()) {
                    rBody.push_back(' ');
                    rBody += quip;
                }
            }
        }

        if (repMad && (hash2(rSeed, 0x30bu) % 100u) < 65u) {
            append_madness_glitch(rBody, ctx, hash2(rSeed, 0x30cu),
                                  (hash2(rSeed, 0x30du) % 100u) < 40u);
        }

        rep.body = std::move(rBody);
        out.push_back(std::move(rep));
    }
}

}

bool bloknet_proc_valid_utf8(std::string_view sv) noexcept {
    std::size_t i = 0u;
    while (i < sv.size()) {
        const auto b0 = static_cast<unsigned char>(sv[i]);
        if (b0 == 0x00u) return false;
        if (b0 <= 0x7Fu) {
            ++i;
            continue;
        }
        if (b0 >= 0xC2u && b0 <= 0xDFu) {
            if (i + 1u >= sv.size()) return false;
            const auto b1 = static_cast<unsigned char>(sv[i + 1u]);
            if ((b1 & 0xC0u) != 0x80u) return false;
            i += 2u;
            continue;
        }
        if (b0 >= 0xE0u && b0 <= 0xEFu) {
            if (i + 2u >= sv.size()) return false;
            const auto b1 = static_cast<unsigned char>(sv[i + 1u]);
            const auto b2 = static_cast<unsigned char>(sv[i + 2u]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return false;
            if (b0 == 0xE0u && b1 < 0xA0u) return false;
            if (b0 == 0xEDu && b1 > 0x9Fu) return false;
            i += 3u;
            continue;
        }
        if (b0 >= 0xF0u && b0 <= 0xF4u) {
            if (i + 3u >= sv.size()) return false;
            const auto b1 = static_cast<unsigned char>(sv[i + 1u]);
            const auto b2 = static_cast<unsigned char>(sv[i + 2u]);
            const auto b3 = static_cast<unsigned char>(sv[i + 3u]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u ||
                (b3 & 0xC0u) != 0x80u) {
                return false;
            }
            if (b0 == 0xF0u && b1 < 0x90u) return false;
            if (b0 == 0xF4u && b1 > 0x8Fu) return false;
            i += 4u;
            continue;
        }
        return false;
    }
    return true;
}

std::string_view bloknet_proc_truncate_utf8(std::string_view sv,
                                            std::size_t maxBytes) noexcept {
    if (sv.size() <= maxBytes) return sv;
    std::size_t cut = maxBytes;
    while (cut > 0u &&
           (static_cast<unsigned char>(sv[cut]) & 0xC0u) == 0x80u) {
        --cut;
    }
    return sv.substr(0u, cut);
}

std::uint64_t bloknet_proc_dirty_key_raw(std::uint32_t runSeed, int currentFloor,
                                         std::uint64_t simTick,
                                         bool samosborWarning,
                                         bool samosborActive,
                                         bool samosborAftermath,
                                         std::uint16_t samosborCount,
                                         std::uint32_t powerOutages,
                                         std::uint32_t waterBreaches,
                                         float psi01,
                                         const BloknetProcEvent* events,
                                         std::size_t eventCount) noexcept {
    std::uint8_t phase = 0u;
    if (samosborActive) phase = 2u;
    else if (samosborWarning) phase = 1u;
    else if (samosborAftermath) phase = 3u;
    std::uint64_t h = 1469598103934665603ull;
    h = fnv_mix_u64(h, runSeed);
    h = fnv_mix_u64(h, static_cast<std::uint64_t>(currentFloor));
    h = fnv_mix_u64(h, calendar_shift(simTick));
    h = fnv_mix_u64(h, phase);
    h = fnv_mix_u64(h, samosborCount);
    h = fnv_mix_u64(h, powerOutages);
    h = fnv_mix_u64(h, waterBreaches);
    h = fnv_mix_u64(h, psi_stage_of(psi01));
    const std::size_t nEv =
        events != nullptr ? std::min(eventCount, BloknetProcInput::kMaxEvents) : 0u;
    h = fnv_mix_u64(h, nEv);
    for (std::size_t i = 0u; i < nEv; ++i) {
        const BloknetProcEvent& ev = events[i];
        h = fnv_mix_u64(h, static_cast<std::uint64_t>(ev.kind));
        h = fnv_mix_u64(h, static_cast<std::uint64_t>(ev.floor));
        h = fnv_mix_u64(h, ev.seq);
        h = fnv_mix_u64(h, ev.param);
        h = fnv_mix_sv(h, ev.factSummary);
    }
    return h;
}

std::uint64_t bloknet_proc_dirty_key(const BloknetProcInput& in) noexcept {
    return bloknet_proc_dirty_key_raw(
        in.runSeed, in.currentFloor, in.simTick, in.samosborWarning,
        in.samosborActive, in.samosborAftermath, in.samosborCount,
        in.powerOutages, in.waterBreaches, in.psi01, in.events.data(),
        in.eventCount);
}

std::uint32_t bloknet_proc_madness_pct(int floorNo, float psi01,
                                       bool samosborWarning,
                                       bool samosborActive,
                                       bool samosborAftermath) noexcept {
    std::uint32_t pct = 7u;
    if (is_deep_or_anomalous_floor(normalize_floor(floorNo))) pct += 6u;
    const std::uint8_t psiStage = psi_stage_of(psi01);
    if (psiStage == 1u) pct += 18u;
    else if (psiStage >= 2u) pct += 35u;
    if (samosborActive) pct += 28u;
    else if (samosborWarning) pct += 15u;
    else if (samosborAftermath) pct += 10u;
    return std::clamp(pct, 5u, 55u);
}

void bloknet_proc_generate(const BloknetProcInput& in,
                           std::vector<BloknetProcPost>& out) {
    out.clear();
    out.reserve(32u);

    std::array<std::uint32_t, kMaxThreadsPerSnap> usedBases{};
    std::size_t usedCount = 0u;
    const std::uint64_t shift = calendar_shift(in.simTick);
    const std::uint32_t shiftLo = static_cast<std::uint32_t>(shift);

    if (in.samosborActive || in.samosborWarning || in.samosborAftermath) {
        const BloknetProcEventKind sk =
            in.samosborActive ? BloknetProcEventKind::SamosborActive
                              : (in.samosborWarning
                                     ? BloknetProcEventKind::SamosborWarning
                                     : BloknetProcEventKind::SamosborAftermath);
        const std::uint32_t tSeed = hash3(
            in.runSeed, shiftLo ^ (static_cast<std::uint32_t>(in.samosborCount) << 16u),
            static_cast<std::uint32_t>(sk) + 0x9001u);
        emit_procedural_thread(in, in.currentFloor, in.simTick,
                               BloknetTopic::Samosbor, sk, {},
                               static_cast<std::uint32_t>(in.samosborCount),
                               tSeed, true, usedBases, usedCount, out);
    } else if (in.powerOutages > 0u || in.waterBreaches > 0u) {
        const bool isPower = in.powerOutages >= in.waterBreaches;
        const BloknetProcEventKind hk = isPower
                                            ? BloknetProcEventKind::PowerOutage
                                            : BloknetProcEventKind::WaterBreach;
        const std::uint32_t cnt = isPower ? in.powerOutages : in.waterBreaches;
        const std::uint32_t tSeed = hash3(
            in.runSeed, shiftLo ^ (cnt << 8u),
            static_cast<std::uint32_t>(hk) + 0x9020u);
        emit_procedural_thread(in, in.currentFloor, in.simTick,
                               BloknetTopic::Hazard, hk, {}, cnt,
                               tSeed, false, usedBases, usedCount, out);
    }

    const std::size_t nEv = std::min(in.eventCount, BloknetProcInput::kMaxEvents);
    std::size_t emittedEvents = 0u;
    for (std::size_t i = 0u; i < nEv && emittedEvents < 2u; ++i) {
        const BloknetProcEvent& ev = in.events[i];
        if (ev.kind == BloknetProcEventKind::None) continue;
        const BloknetTopic evTopic = topic_for_event(ev.kind);
        const std::uint32_t tSeed = hash3(
            in.runSeed,
            ev.seq ^ (static_cast<std::uint32_t>(ev.kind) << 20u),
            static_cast<std::uint32_t>(ev.floor + 64) ^ shiftLo);
        const std::uint64_t evTick = ev.tick != 0ull ? ev.tick : in.simTick;
        emit_procedural_thread(in, ev.floor, evTick, evTopic, ev.kind,
                               ev.factSummary, ev.param, tSeed, false,
                               usedBases, usedCount, out);
        ++emittedEvents;
    }

    const std::uint32_t curShiftSeed0 =
        hash3(in.runSeed, shiftLo, static_cast<std::uint32_t>(in.currentFloor + 100));
    const BloknetTopic curTopic0 =
        pick_shift_topic(normalize_floor(in.currentFloor), in,
                         hash2(curShiftSeed0, 0x501u));
    emit_procedural_thread(in, in.currentFloor, in.simTick, curTopic0,
                           BloknetProcEventKind::None, {}, 0u, curShiftSeed0,
                           false, usedBases, usedCount, out);

    const std::uint32_t curShiftSeed1 =
        hash3(in.runSeed, shiftLo ^ 0x4b1d23u, 0x7711u);
    const int remoteFloor1 =
        pick_sector_floor(hash2(curShiftSeed1, 0x502u), normalize_floor(in.currentFloor));
    const BloknetTopic remoteTopic1 =
        pick_shift_topic(remoteFloor1, in, hash2(curShiftSeed1, 0x503u));
    emit_procedural_thread(in, remoteFloor1, in.simTick, remoteTopic1,
                           BloknetProcEventKind::None, {}, 0u, curShiftSeed1,
                           false, usedBases, usedCount, out);

    const std::uint64_t prevShift = shift > 0ull ? (shift - 1ull) : 0ull;
    const std::uint64_t prevTick =
        shift > 0ull ? (prevShift << kShiftShift) : in.simTick;
    const std::uint32_t prevShiftSeed =
        hash3(in.runSeed, static_cast<std::uint32_t>(prevShift) ^ 0x99123u, 0x3317u);
    const int remoteFloor2 =
        pick_sector_floor(hash2(prevShiftSeed, 0x504u), remoteFloor1);
    const BloknetTopic remoteTopic2 =
        pick_shift_topic(remoteFloor2, in, hash2(prevShiftSeed, 0x505u));
    emit_procedural_thread(in, remoteFloor2, prevTick, remoteTopic2,
                           BloknetProcEventKind::None, {}, 0u, prevShiftSeed,
                           false, usedBases, usedCount, out);
}

}
