#include "game/room.h"

#include "world/types.h"

namespace giga::game {

void rooms_reset(FloorRooms& fr) {
    fr.features.clear();
    fr.records.clear();
    fr.boxes.clear();
    fr.boxAnchors.clear();
    fr.declaredArchetypes.clear();
    // слот 0: нулевой профиль декларации
    fr.declaredArchetypes.push_back({});
    fr.supplies.clear();
    // слот 0: нулевой запас комнаты
    fr.supplies.push_back({});
    fr.supplyCounted = false;
    fr.overlapCells = 0;
    fr.refused = 0;
    fr.roomAt.assign(
        static_cast<std::size_t>(kMacroDim) * kMacroDim * kMacroDim, kNoRoom);
}

std::array<std::int32_t, kVerbCount>& room_ensure_supply(FloorRooms& fr,
                                                         RoomId id) {
    if (fr.supplies.empty()) fr.supplies.push_back({});
    if (id == kNoRoom || id > fr.records.size()) return fr.supplies[0];
    auto& rec = fr.records[id - 1];
    if (rec.supplyIdx == 0 || rec.supplyIdx >= fr.supplies.size()) {
        fr.supplies.push_back({});
        rec.supplyIdx = static_cast<std::uint16_t>(fr.supplies.size() - 1);
    }
    return fr.supplies[rec.supplyIdx];
}

RoomId room_declare(FloorRooms& fr, const RoomBox* boxes, int boxCount,
                    std::uint16_t tags, std::uint16_t owner,
                    const std::int16_t* declared) {
    if (boxes == nullptr || boxCount <= 0) {
        ++fr.refused;
        return kNoRoom;
    }
    for (int b = 0; b < boxCount; ++b)
        if (boxes[b].sx == 0 || boxes[b].sy == 0 || boxes[b].sz == 0) {
            ++fr.refused;
            return kNoRoom;
        }
    // u16-предел: 65534 комнаты на этаж (0 — kNoRoom). Достигнуть его можно
    // только зоной ~в клетку на весь тор; отказ громкий, не обрезание.
    if (fr.features.size() >= 0xFFFEu) {
        ++fr.refused;
        return kNoRoom;
    }

    const RoomId id = static_cast<RoomId>(fr.features.size() + 1);
    if (fr.declaredArchetypes.empty()) fr.declaredArchetypes.push_back({});
    if (fr.supplies.empty()) fr.supplies.push_back({});

    RoomFeature feat{};
    feat.tags = tags;
    feat.baseOwner = owner;
    feat.boxFirst = static_cast<std::uint32_t>(fr.boxes.size());
    feat.boxCount = static_cast<std::uint16_t>(boxCount);

    std::array<std::int16_t, kVerbCount> targetDecl{};
    if (declared != nullptr)
        for (std::size_t v = 0; v < kVerbCount; ++v) targetDecl[v] = declared[v];
    std::uint8_t archIdx = 0;
    for (std::size_t i = 0; i < fr.declaredArchetypes.size(); ++i) {
        if (fr.declaredArchetypes[i] == targetDecl) {
            archIdx = static_cast<std::uint8_t>(i);
            break;
        }
    }
    if (archIdx == 0 && targetDecl != std::array<std::int16_t, kVerbCount>{}) {
        if (fr.declaredArchetypes.size() < 255) {
            fr.declaredArchetypes.push_back(targetDecl);
            archIdx = static_cast<std::uint8_t>(fr.declaredArchetypes.size() - 1);
        }
    }
    feat.declaredArchetype = archIdx;

    std::uint32_t stamped = 0;
    for (int b = 0; b < boxCount; ++b) {
        const RoomBox& box = boxes[b];
        for (int dz = 0; dz < box.sz; ++dz)
            for (int dy = 0; dy < box.sy; ++dy)
                for (int dx = 0; dx < box.sx; ++dx) {
                    const std::size_t ci = macro_index(wrap_macro(box.x + dx),
                                                       wrap_macro(box.y + dy),
                                                       wrap_macro(box.z + dz));
                    if (fr.roomAt[ci] == kNoRoom) {
                        fr.roomAt[ci] = id;
                        ++stamped;
                    } else {
                        ++fr.overlapCells;
                    }
                }
    }
    feat.cells = static_cast<std::uint16_t>(stamped > 0xFFFFu ? 0xFFFFu : stamped);

    fr.boxes.insert(fr.boxes.end(), boxes, boxes + boxCount);
    fr.features.push_back(feat);
    RoomRecord rec{};
    rec.owner = owner;
    rec.supplyIdx = 0;
    fr.records.push_back(rec);
    return id;
}

RoomId room_at(const FloorRooms& fr, int x, int y, int z) {
    if (fr.roomAt.empty()) return kNoRoom;
    return fr.roomAt[macro_index(wrap_macro(x), wrap_macro(y), wrap_macro(z))];
}

}
