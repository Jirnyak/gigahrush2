#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "game/condition_table.h"
#include "game/verb_table.h"
#include "world/anchor.h"
#include "world/macro_grid.h"
#include "world/types.h"

namespace giga::game {

struct Doorway {
    std::uint8_t cx = 0;   // opening cell, X
    std::uint8_t cy = 0;   // opening cell, Y
    std::uint8_t cz = 0;   // BOTTOM cell of the opening
    std::uint8_t h = 0;    // opening height in cells, >= 1
    std::uint8_t axis = 0; // 0 = X, 1 = Y, 2 = Z
    // Сечение стены в проёме задаёт модуль: из мира его не вывести, когда косяки выбиты карвом
    SubMask leaf;
};

using RoomId = std::uint16_t;
inline constexpr RoomId kNoRoom = 0;

inline constexpr std::uint16_t kRoomTagHermetic = 1u << 0;
inline constexpr std::uint16_t kRoomTagNest = 1u << 1;

struct RoomBox {
    std::uint8_t x = 0, y = 0, z = 0;    // origin, wrapped
    std::uint8_t sx = 0, sy = 0, sz = 0; // size >= 1 по каждой оси
};

struct RoomFeature {
    std::uint32_t boxFirst = 0;         // композиция: боксы в общем пуле FloorRooms
    std::uint16_t boxCount = 0;         // число боксов композиции
    std::uint16_t cells = 0;            // Σ проштампованных клеток (вместимость, гейты)
    std::uint16_t tags = 0;             // маска kRoomTag*
    std::uint16_t baseOwner = 0;        // исходный автор/фракция при генерации
    std::uint8_t declaredArchetype = 0; // индекс профиля в FloorRooms::declaredArchetypes
    std::uint8_t reserved_ = 0;
    std::uint16_t reserved2_ = 0;
};

struct RoomRecord {
    std::int16_t rep = 0;         // репутация/отношение к игроку
    std::uint16_t owner = 0;
    std::uint16_t supplyIdx = 0;  // слот в FloorRooms::supplies (0 = нулевой)
    std::uint16_t occupants = 0;  // текущая занятость (живых тел внутри + в пути)
};

// Композитный фасад для тестов и легаси-вызовов (строго 184 Б: kVerbCount == 28).
struct Room {
    std::uint16_t tags = 0;
    std::uint16_t owner = 0;
    // Знак: плюс — здесь лечили, минус — били, грабили, убивали; выцветает к нулю
    std::int16_t rep = 0;
    std::uint32_t boxFirst = 0; // композиция: боксы в общем пуле FloorRooms
    std::uint16_t boxCount = 0;
    std::uint16_t cells = 0;    // Σ проштампованных клеток (вместимость, гейты)
    std::int16_t declared[kVerbCount] = {};
    std::int32_t supply[kVerbCount] = {};
};

// Ребро 8: (128/8)³ = 4096 бинов дёшево судятся потолками; ребро 4 дало бы ×8 бинов ради 4 клеток
inline constexpr int kRoomBinShift = 3;
inline constexpr int kRoomBinEdge = 1 << kRoomBinShift;        // 8 клеток = 16 м
inline constexpr int kRoomBinDim = kMacroDim >> kRoomBinShift; // 128 >> 3 = 16
inline constexpr std::size_t kRoomBinCount =
    static_cast<std::size_t>(kRoomBinDim) * kRoomBinDim * kRoomBinDim;

inline std::size_t room_bin_index(int bx, int by, int bz) {
    const int m = kRoomBinDim - 1; // dim — степень двойки, wrap маской
    return (static_cast<std::size_t>(bz & m) * kRoomBinDim +
            static_cast<std::size_t>(by & m)) *
               kRoomBinDim +
           static_cast<std::size_t>(bx & m);
}

// (kSubDim / kBodyClearanceSub)² = (8 / 4)²: тел с клиренсом 1 м на клетку 2 м
inline constexpr std::uint32_t kRoomBodiesPerCell = 4;

inline std::uint32_t room_capacity(std::uint16_t cells) noexcept {
    return static_cast<std::uint32_t>(cells) * kRoomBodiesPerCell;
}
inline std::uint32_t room_capacity(const Room& r) noexcept {
    return room_capacity(r.cells);
}
inline std::uint32_t room_capacity(const RoomFeature& f) noexcept {
    return room_capacity(f.cells);
}

// Опорная цель одного RoomBox (Инкремент D): O(1)-чтение для `place_target_cell`
// вместо слепого центра бокса, не знавшего колонн, дыр в полу и гравитации.
struct RoomTargetAnchor {
    SubVoxelAnchor support{}; // субвоксельный якорь опоры под клеткой цели
    std::uint8_t cx = 0;      // клетка стояния (0..127), внутри комнаты
    std::uint8_t cy = 0;
    std::uint8_t cz = 0;
    std::uint8_t valid = 0;   // 1 = опора + боковой выход подтверждены
};

struct FloorRooms {
    std::vector<RoomFeature> features; // неизменяемые фичи этажа; RoomId = индекс + 1
    std::vector<RoomRecord> records;   // горячее изменяемое состояние комнат
    std::vector<RoomBox> boxes;        // композиции всех комнат, подряд
    // Опорные цели параллельно `boxes` (`boxAnchors.size() == boxes.size()`
    // после `rooms_bake_anchors`, пусто до запекания по геометрии).
    std::vector<RoomTargetAnchor> boxAnchors;
    std::vector<std::array<std::int16_t, kVerbCount>> declaredArchetypes;
    std::vector<std::array<std::int32_t, kVerbCount>> supplies;
    std::vector<RoomId> roomAt;  // kMacroDim^3, u16; пуст до rooms_reset
    std::vector<std::vector<RoomId>> bins; // kRoomBinCount после rooms_reset
    // Потолки бинов [бин × kVerbCount], храповик как maxOffer.
    std::vector<std::int32_t> binCeil;
    std::int32_t maxOffer[kVerbCount] = {};
    // Клетки, объявленные дважды. Гейт: 0. Первый объявивший владеет клеткой
    // (детерминизм); второй считается вслух, а не молчит.
    std::uint32_t overlapCells = 0;
    // Отказы room_declare (пустая композиция, нулевой размер). Гейт: 0.
    std::uint32_t refused = 0;
    // события шины до пересчёта запаса уже в нём: без отметки они учлись бы дважды
    std::uint32_t supplyBusEpoch = 0;
    std::uint32_t supplyBusFrom = 0;
    bool supplyCounted = false;

    [[nodiscard]] std::size_t size() const noexcept { return features.size(); }
    [[nodiscard]] bool empty() const noexcept { return features.empty(); }

    [[nodiscard]] std::uint16_t room_tags(RoomId id) const noexcept {
        return (id != kNoRoom && id <= features.size()) ? features[id - 1].tags : 0u;
    }
    [[nodiscard]] std::uint16_t room_owner(RoomId id) const noexcept {
        return (id != kNoRoom && id <= records.size()) ? records[id - 1].owner : 0u;
    }
    [[nodiscard]] std::int16_t room_rep(RoomId id) const noexcept {
        return (id != kNoRoom && id <= records.size()) ? records[id - 1].rep : 0;
    }
    [[nodiscard]] std::uint16_t room_cells(RoomId id) const noexcept {
        return (id != kNoRoom && id <= features.size()) ? features[id - 1].cells : 0u;
    }
    [[nodiscard]] std::uint32_t room_capacity(RoomId id) const noexcept {
        return giga::game::room_capacity(room_cells(id));
    }
    [[nodiscard]] std::span<const RoomBox> room_boxes(RoomId id) const noexcept {
        if (id == kNoRoom || id > features.size()) return {};
        const auto& f = features[id - 1];
        if (f.boxFirst + f.boxCount > boxes.size()) return {};
        return {boxes.data() + f.boxFirst, f.boxCount};
    }
    [[nodiscard]] std::span<const std::int16_t, kVerbCount> room_declared(
        RoomId id) const noexcept {
        static constexpr std::array<std::int16_t, kVerbCount> kZeroDeclared{};
        if (id == kNoRoom || id > features.size()) return kZeroDeclared;
        const std::uint8_t arch = features[id - 1].declaredArchetype;
        if (arch >= declaredArchetypes.size()) return kZeroDeclared;
        return declaredArchetypes[arch];
    }
    [[nodiscard]] std::span<const std::int32_t, kVerbCount> room_supply(
        RoomId id) const noexcept {
        static constexpr std::array<std::int32_t, kVerbCount> kZeroSupply{};
        if (id == kNoRoom || id > records.size()) return kZeroSupply;
        const std::uint16_t sidx = records[id - 1].supplyIdx;
        if (sidx >= supplies.size()) return kZeroSupply;
        return supplies[sidx];
    }
};

// Очистить и подготовить к объявлениям нового этажа (аллоцирует roomAt).
void rooms_reset(FloorRooms& fr);

// до первого пересчёта факт запаса не нужен: пересчёт прочтёт мир сам, а рождение этажа переполнило бы кольцо шины
[[nodiscard]] inline bool supply_open(const FloorRooms* fr) noexcept {
    return fr == nullptr || fr->supplyCounted;
}

RoomId room_declare(FloorRooms& fr, const RoomBox* boxes, int boxCount,
                    std::uint16_t tags, std::uint16_t owner,
                    const std::int16_t* declared = nullptr);

// Выделить/вернуть мутабельный слот запаса для комнаты.
std::array<std::int32_t, kVerbCount>& room_ensure_supply(FloorRooms& fr, RoomId id);

void rooms_bin_ceil_raise(FloorRooms& fr, RoomId id);

RoomId room_at(const FloorRooms& fr, int x, int y, int z);

// Текущая занятость комнаты `id` (тел внутри + нацеленных туда). 0 для kNoRoom
// или вне диапазона.
std::uint16_t room_occupants(const FloorRooms& fr, RoomId id);
// Инкрементальное обновление занятости (с насыщением 0..0xFFFFu).
void room_occupant_add(FloorRooms& fr, RoomId id, int delta);
// Сброс всех счётчиков занятости в 0 (перед пересчётом за тик).
void rooms_occupants_clear(FloorRooms& fr);

enum class SpawnWho : std::uint8_t {
    Mob,
    MobRow,
    Resident,
    ResidentCond,
};

struct SpawnPoint {
    Place at;
    std::uint16_t row = 0;
    SpawnWho who = SpawnWho::Mob;
    std::uint8_t pad_ = 0;
};

// 16384 точки × 8 Б = 128 КиБ на этаж
inline constexpr std::uint32_t kSpawnPointCap = 1u << 14;

struct SpawnPoints {
    std::array<SpawnPoint, kSpawnPointCap> at{};
    std::uint32_t count = 0;
    std::uint32_t refused = 0;
};

constexpr std::uint16_t spawn_fit(int widthAtoms, int heightAtoms) {
    const int w = widthAtoms < 0 ? 0 : (widthAtoms > 255 ? 255 : widthAtoms);
    const int h = heightAtoms < 0 ? 0 : (heightAtoms > 255 ? 255 : heightAtoms);
    return static_cast<std::uint16_t>((h << 8) | w);
}

void no_such_condition_row();
void condition_needs_body();
consteval std::uint16_t spawn_cond(const char* id) {
    std::uint16_t found = kNoCond;
    for (std::size_t i = 0; i < kCondCount; ++i) {
        const char* a = kCondIds[i];
        const char* b = id;
        while (*a != '\0' && *a == *b) {
            ++a;
            ++b;
        }
        if (*a != '\0' || *b != '\0') continue;
        for (const CondAtom& at : kCondTable[i].atoms)
            if (at.kind != CondAtomKind::None &&
                (!cond_atom_of_record(at.kind) || at.role != CondRole::Self ||
                 at.n == kCondNFromCtx || at.obj.kind == ObjectKind::CtxItem))
                condition_needs_body();
        found = static_cast<std::uint16_t>(i);
        break;
    }
    if (found == kNoCond) no_such_condition_row();
    return found;
}

inline bool spawn_point(SpawnPoints& pts, Place at, SpawnWho who,
                        std::uint16_t row = 0) {
    if (pts.count >= kSpawnPointCap) {
        ++pts.refused;
        return false;
    }
    pts.at[pts.count++] = SpawnPoint{at, row, who};
    return true;
}

inline bool room_offers(const Room* r, VerbId v) {
    return r != nullptr && v < kVerbCount &&
           (r->declared[v] > 0 || r->supply[v] > 0);
}
inline bool room_offers(const FloorRooms& fr, RoomId id, VerbId v) noexcept {
    if (id == kNoRoom || v >= kVerbCount) return false;
    return fr.room_declared(id)[v] > 0 || fr.room_supply(id)[v] > 0;
}

} // namespace giga::game

#include "core/po2.h"

#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::RoomBox, 6);
GIGA_ROW_BYTES(giga::game::RoomFeature, 16);
GIGA_ROW_BYTES(giga::game::RoomRecord, 8);
GIGA_ROW_BYTES(giga::game::Room, 184);
GIGA_ROW_BYTES(giga::game::SpawnPoint, 8);

GIGA_PO2(giga::game::kRoomBinDim);
GIGA_PO2(giga::game::kRoomBinCount);

static_assert(giga::game::kRoomBinDim << giga::game::kRoomBinShift
                  == giga::kMacroDim,
              "решётка бинов покрывает тор РОВНО: сдвиг и сторона не "
              "разъехались, иначе у крайнего бина другой размер — "
              "привилегированное место, которого изотропия не допускает");
