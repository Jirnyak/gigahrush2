// Комната как ОБЪЕКТ — CANON S12 + решения владельца 2026-08-28
// ([markoaudit/plans/rooms-object.md]).
//
// Комната — это СМЫСЛ, а не материал: планировка этажа, карта мола (S12.1).
// Здесь её предмет: RoomId, к которому крепится всё остальное — вектор
// предложения (S12.4), запас (S12.5), владелец (S14.3), репутация (S13.6),
// собственник места для свидетельства (S19).
//
// Три закона этого файла:
//   1. КОМНАТА = ЗОНА, агностичная к геометрии (владелец 2026-08-28): модуль
//      объявляет 3D-боксы в клетках и НЕ думает о стенах — стены эмерджентны
//      (1 субвоксель или 3 клетки, не константа). Никакого вывода комнат из
//      материи, стрида или хеша. «Квартиры» не существует: комната — элемент
//      соц-алайф-мира, эмерджентно соединённый с соседями.
//   2. Жизненный цикл — закон масок (S18): объявление — чистая функция модуля
//      (kind, number, seed), перештамповывается на generate И restore. В сейв
//      едет только накопленное (репутация; владелец — если сменился). RoomId
//      устойчив, потому что порядок объявления детерминирован.
//   3. roomAt — ЕДИНСТВЕННЫЙ шов (S12.5): плоский u16 на клетку, 4 МиБ на
//      резидентный этаж (решение владельца: платим). В какой комнате агент,
//      чей контейнер, куда упал труп, чья клетка у карва — одно чтение.
//
// Клеточная гранулярность законна: комнаты — макровопрос (S2); субвоксельная
// стена внутри клетки не делит клетку между зонами — модуль сам решает, чья
// она. Вида комнаты НЕТ (S12.2): только вектор глаголов + теги + псевдонимы.
//
// Pure game-layer: no SDL/Vulkan. Headless-tested (suite_rooms_object).
#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

#include "game/verb_table.h" // kVerbCount — K из verbs.csv, не литерал
#include "world/anchor.h"    // SubVoxelAnchor — субвоксельный якорь цели бокса
#include "world/macro_grid.h" // SubMask — сечение полотна в клетке проёма
#include "world/types.h"     // kMacroDim — бины комнат той же сетки, что roomAt

namespace giga::game {

// ПРОЁМ — часть объявления модуля (ступень L2), как комнаты: проём есть щель
// между комнатами, которую модуль прорезал. До 2026-12-01 тип жил в сборщике
// ([floor_gen.h]), и дверь включала сборщик ради него (срез лестницы S33).
// One opening this generator punches through an interior wall — the cell a DOOR
// occupies ([door.h]). Positions are macro cells, so a byte each.
//
// `axis` says which wall line the opening is IN, which is the only thing a
// consumer cannot re-derive from the cell alone once the wall has decayed:
//   0 -> the wall line x == cx, so the jambs are at (cx, cy+-1)
//   1 -> the wall line y == cy, so the jambs are at (cx+-1, cy)
struct Doorway {
    std::uint8_t cx = 0;   // opening cell, X
    std::uint8_t cy = 0;   // opening cell, Y
    std::uint8_t cz = 0;   // BOTTOM cell of the opening
    std::uint8_t h = 0;    // opening height in cells, >= 1
    std::uint8_t axis = 0; // which wall line holds it (see above)
    // ФОРМА ПОЛОТНА — какие атомы КЛЕТКИ ПРОЁМА оно занимает, одна на все
    // клетки проёма по высоте. Закон (владелец, 2026-11-12): «дверь просто
    // заполняет субвокселями материала дверной проём… не важно какая сторона,
    // толщиной дверного проёма». То есть полотно — это СЕЧЕНИЕ СТЕНЫ, в
    // которой проём прорезан: те самые атомы, которых стене в этой клетке не
    // хватает. Закрытая дверь поэтому стоит заподлицо со стеной, сторон у неё
    // нет, а толщина — толщина стены, какой бы та ни была.
    //
    // Называет её МОДУЛЬ, а не `door_declare`, и по той же причине, по которой
    // здесь лежит `axis`: из мира сечение не вывести, когда косяки выбиты
    // карвом, — а объявление обязано быть чистой функцией (номер, сид).
    // До этого дня полотном была ПОЛНАЯ клетка на всю высоту проёма — блок
    // 2 × 2 × 4 м вместо двери в стене толщиной полметра; он и замуровывал
    // тело, стоявшее рядом с проёмом.
    SubMask leaf;
};

// 0 = не объявлено: коридор, шахта, толща. Коридор — НЕ комната (S12.1):
// то, через что идут, не то, куда идут.
using RoomId = std::uint16_t;
inline constexpr RoomId kNoRoom = 0;

// Теги — глобальный словарь КЛАССОВ комнат (решение владельца 2026-08-28):
// метка для контента и общих механик, НЕ вид. Конкретная авторская комната
// («лаборатория Якова») — псевдоним у модуля, не тег.
inline constexpr std::uint16_t kRoomTagHermetic = 1u << 0; // гермозона (S17: полотно гермокласса)
inline constexpr std::uint16_t kRoomTagNest = 1u << 1;     // логово: авторский контроль гнёзд (S13.7)

// 3D-зона в клетках: origin + size, оси равноправны (S1), координаты
// заворачиваются тором — зона на шве законна, как блок падика на шве.
struct RoomBox {
    std::uint8_t x = 0, y = 0, z = 0;    // origin, wrapped
    std::uint8_t sx = 0, sy = 0, sz = 0; // size >= 1 по каждой оси
};

// ---------------------------------------------------------------------------
// RoomFeature (16 Б) — неизменяемая геометрическая и авторская фича (S18)
// ---------------------------------------------------------------------------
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

// ---------------------------------------------------------------------------
// RoomRecord (8 Б) — горячее изменяемое состояние комнаты в макросиме (S18)
// ---------------------------------------------------------------------------
struct RoomRecord {
    std::int16_t rep = 0;         // репутация/отношение к игроку
    std::uint16_t owner = 0;      // текущий владелец (может отличаться от baseOwner)
    std::uint16_t supplyIdx = 0;  // слот в FloorRooms::supplies (0 = нулевой)
    std::uint16_t occupants = 0;  // текущая занятость (живых тел внутри + в пути)
};

// Композитный фасад для тестов и легаси-вызовов (строго 136 Б).
struct Room {
    std::uint16_t tags = 0;
    // КОДИРОВКА СОБСТВЕННИКА (S14.3, посажена свидетельством S19):
    // 0 = ничья; 1..kSocietyCount = общество (значение-1); значения выше —
    // резерв под персонального владельца (NpcHandle), когда появится
    // потребитель.
    std::uint16_t owner = 0;
    // РЕПУТАЦИЯ КОМНАТЫ (S13.6/S19.4): одна запись, знак = «здесь лечили» /
    // «здесь убивали», выцветает в witness_step.
    std::int16_t rep = 0;
    std::uint32_t boxFirst = 0; // композиция: боксы в общем пуле FloorRooms
    std::uint16_t boxCount = 0;
    std::uint16_t cells = 0;    // Σ проштампованных клеток (вместимость, гейты)
    // S12.4: ОБЪЯВЛЕНО — неразрушимая часть предложения.
    std::int16_t declared[kVerbCount] = {};
    // S12.4: кэш предложения (supply).
    std::int32_t supply[kVerbCount] = {};
};

// БИНЫ КОМНАТ — ступень иерархии над roomAt для радиус-отбора кандидатов
// (agent-goals B). Законна по оговорке S2: бин СУЖАЕТ множество («в этом
// объёме такие-то комнаты»), ОТВЕЧАЕТ всё равно комната честной дистанцией
// по своим боксам. CellBins (sim/) не переиспользован осознанно: он
// сущностный (Entity-ключ, пере-сборка по тику), здесь — статичная карта
// зон этажа, штампуемая room_declare и живущая до rooms_reset.
//
// Бин несёт ДВЕ вещи: список комнат и ПОТОЛОК предложения по глаголу
// (максимум declared+supply по своим комнатам, храповик — только растёт).
// Потолок и есть отсечка: Σ спрос·потолок[бин] минус нижняя грань пути до
// бина — верхняя грань score ЛЮБОЙ комнаты бина; не догоняет лидера —
// бин пропущен целиком, комнаты даже не суждены. Глобальный максимум
// (maxOffer ниже) для этого слишком верхний: он собран из максимумов
// РАЗНЫХ комнат, и одна богатая столовая растягивала радиус на весь тор
// (живой замер B: cand=14742, все бины впустую).
//
// Ребро бина = 8 клеток (kRoomBinShift = 3) — вывод: обход при отсечке
// потолками упирается не в комнаты, а в сами бины; (128/8)³ = 4096 бинов
// проверяются одним Σ спрос·потолок даже в худшем случае за копейки, а
// потолки стоят 4096 × kVerbCount × 4 Б = 304 КиБ поверх 4 МиБ roomAt.
// Ребро 4 давало бы ×8 бинов и мегабайты потолков ради разрешения
// отсечки в 4 клетки — гейт B (< 0.1 мс) того не требует.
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

// Плотность вместимости комнаты (У1.7): выведена из геометрии макроклетки
// (`kSubDim = 8` субвокселей = 2.0 м) и ширины футпринта тела с клиренсом
// (`kBodyClearanceSub = 4` субвокселя = 1.0 м, [game/embody.h]):
// (kSubDim / kBodyClearanceSub)^2 = (8 / 4)^2 = 4 тела на клетку (проверяется
// при компиляции в place.cpp, где видны оба заголовка).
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

// Комнаты одного этажа: плотные SoA-таблицы фич (16 Б) и мутируемого состояния
// (8 Б) + пулы объявленных профилей и разреженных запасов + плоский roomAt.
// Пересоздаётся на каждом входе (закон 2) — в снимок этажа не едет.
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
    // Бины: какие комнаты пересекают объём бина (комната может лежать в
    // нескольких — дедуп на обходе штампом эпохи, GoalsScratch).
    std::vector<std::vector<RoomId>> bins; // kRoomBinCount после rooms_reset
    // Потолки бинов [бин × kVerbCount], храповик как maxOffer (см. шапку).
    std::vector<std::int32_t> binCeil;
    // ХРАПОВИК верхней границы предложения по глаголу: max по комнатам от
    // (declared + supply). Только растёт (room_declare, supply-хуки) и
    // сбрасывается rooms_reset — падение supply границу не сужает, значит
    // она ВСЕГДА верхняя и отсечка радиусом никогда не отрежет честного
    // кандидата (S13.2: R = maxИнтерес / цена клетки — радиус ВЫВОДИТСЯ).
    std::int32_t maxOffer[kVerbCount] = {};
    // Псевдонимы модуля: fnv1a(токен) -> id. Линейный список: их единицы
    // на этаж (только авторские комнаты), поиск — по событию, не по тику.
    std::vector<std::pair<std::uint32_t, RoomId>> aliases;
    // Клетки, объявленные дважды. Гейт: 0. Первый объявивший владеет клеткой
    // (детерминизм); второй считается вслух, а не молчит.
    std::uint32_t overlapCells = 0;
    // Отказы room_declare (пустая композиция, нулевой размер). Гейт: 0.
    std::uint32_t refused = 0;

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
    [[nodiscard]] Room room(RoomId id) const noexcept;
};

// Очистить и подготовить к объявлениям нового этажа (аллоцирует roomAt).
void rooms_reset(FloorRooms& fr);

// Объявить комнату: композиция боксов под одним id, теги, стартовый владелец,
// ОБЪЯВЛЕННОЕ предложение (nullptr = нули). Штампует roomAt сразу; порядок
// вызовов и есть источник устойчивости RoomId. Возвращает kNoRoom (и считает
// refused) на пустую/нулевую композицию — комната без клеток запрещена.
RoomId room_declare(FloorRooms& fr, const RoomBox* boxes, int boxCount,
                    std::uint16_t tags, std::uint16_t owner,
                    const std::int16_t* declared = nullptr);

// Выделить/вернуть мутабельный слот запаса для комнаты.
std::array<std::int32_t, kVerbCount>& room_ensure_supply(FloorRooms& fr, RoomId id);

// Поднять потолки всех бинов комнаты до её текущего declared+supply.
// Зовут room_declare и supply-хуки (падение supply потолок не опускает —
// он верхний по построению, как maxOffer).
void rooms_bin_ceil_raise(FloorRooms& fr, RoomId id);
void rooms_bin_ceil_raise(FloorRooms& fr, const RoomFeature& feat);
void rooms_bin_ceil_raise(FloorRooms& fr, const Room& r);

// В какой комнате клетка (wrap по всем осям). kNoRoom = коридор/толща.
//
// ЭТО ОБЪЯВЛЕНИЕ, А НЕ РАЗБИВКА ПРОСТРАНСТВА. Нав по зонам раздувает зоны до
// соприкосновения, но делает это в СВОЁМ массиве ([game/zone_nav.h]
// ZonePartition), потому что раздутие зависит от проходимости и перепекается на
// карв, а `roomAt` по закону S18 есть чистая функция (kind, number, seed) и не
// меняется ничем после объявления. Решение владельца 2026-10-06.
RoomId room_at(const FloorRooms& fr, int x, int y, int z);

// Текущая занятость комнаты `id` (тел внутри + нацеленных туда). 0 для kNoRoom
// или вне диапазона.
std::uint16_t room_occupants(const FloorRooms& fr, RoomId id);
// Инкрементальное обновление занятости (с насыщением 0..0xFFFFu).
void room_occupant_add(FloorRooms& fr, RoomId id, int delta);
// Сброс всех счётчиков занятости в 0 (перед пересчётом за тик).
void rooms_occupants_clear(FloorRooms& fr);

// УМЕСТНО ЛИ ЗДЕСЬ ЭТО ДЕЯНИЕ (S19.1.3): комната САМА предлагает глагол —
// объявлено или в запасе. Один предикат на двух читателей: свидетель зануляет
// по нему цену деяния (`witness_step`), дверь утоления — не льёт лужу при
// облегчении (`serve.cpp`).
inline bool room_offers(const Room* r, VerbId v) {
    return r != nullptr && v < kVerbCount &&
           (r->declared[v] > 0 || r->supply[v] > 0);
}
inline bool room_offers(const FloorRooms& fr, RoomId id, VerbId v) noexcept {
    if (id == kNoRoom || v >= kVerbCount) return false;
    return fr.room_declared(id)[v] > 0 || fr.room_supply(id)[v] > 0;
}

// Псевдонимы модуля (решение владельца 2026-08-28, образец named_rooms.ts
// референса): контент ссылается на авторскую комнату токеном, не именем для
// игрока (S13.9) и не глобальным битом.
inline constexpr std::uint32_t room_alias_hash(const char* s) {
    std::uint32_t h = 2166136261u; // FNV-1a offset basis
    for (; *s != '\0'; ++s) {
        h ^= static_cast<std::uint32_t>(static_cast<unsigned char>(*s));
        h *= 16777619u; // kFnvPrime (ai.h) — constexpr-копия, тот же алгоритм
    }
    return h;
}
void room_alias(FloorRooms& fr, std::uint32_t aliasHash, RoomId id);
RoomId room_find_alias(const FloorRooms& fr, std::uint32_t aliasHash);

} // namespace giga::game

// ---- ЗАКОН СТЕПЕНИ ДВОЙКИ У РЕШЁТКИ БИНОВ ---------------------------------
// `room_bin_index` заворачивает бин МАСКОЙ (`bx & (kRoomBinDim - 1)`), и
// комментарий там прямо говорит «dim — степень двойки, wrap маской». Держало
// это утверждение ничто: до 2026-10-01 ни одного static_assert рядом не стояло,
// а на не-степени маска даёт не медленный ответ, а МОЛЧА НЕВЕРНЫЙ — бины
// начали бы накладываться, и отсечка радиусом отрезала бы честных кандидатов.
//
// Там же исправлена ложь комментария: `// 32` стояло у величины, равной 16
// (замерено исполнением: kMacroDim 128 >> kRoomBinShift 3 = 16, и
// kRoomBinCount = 16^3 = 4096, что прозе выше соответствует).
#include "core/po2.h"

// ---- ГВОЗДИ РАЗМЕРА СТРОК МИРА --------------------------------------------
// Перепись 2026-10-01 нашла, что ни у `Room`, ни у `RoomBox` размер не прибит
// ничем: `grep -rn 'sizeof(Room)\|sizeof(RoomBox)' src/ tests/` давал НОЛЬ, при
// том что комната умножается на кап этажа (до 65534), а бокс — на их
// композиции. Размеры сняты ИСПОЛНЕНИЕМ пробника, а не арифметикой по шапке:
// 132 и 6 байт.
//
// ПОЧЕМУ ЭТОТ ЗАГОЛОВОК НЕ ВНЕСЁН В СПИСОК `check_row_law.cmake`, и это
// названное решение, а не лазейка: тот прибор требует контур у КАЖДОЙ `struct`
// на начале строки, а здесь их три — две строки мира и ВЛАДЕЛЕЦ `FloorRooms`,
// который держит плоские массивы этажа (`roomAt` 4 МиБ, пул боксов, бины).
// Контур на владельца запретил бы плоскую память ради буквы правила — ровно по
// тому же доводу, по которому его нет на `MacroGrid`. Разница лишь в том, что
// `MacroGrid` объявлен `class` и под `^struct` не попадает случайно, а
// `FloorRooms` — `struct`, и случайность тут решать не должна.
//
// 132 → 136 (2026-11-07): глагол `craft` дописан в verbs.csv (K 19 → 20,
// интеракция-навес), `declared` вырос на 2 и съел бывшую дыру выравнивания
// перед `supply`, `supply` вырос на 4 — арифметика: 16 + 20·2 = 56 (кратно 4,
// паддинга больше нет) + 20·4 = 136. Гвоздь и поймал рост, как задуман.
#include "core/row_law.h"

GIGA_ROW_BYTES(giga::game::RoomBox, 6);
GIGA_ROW_BYTES(giga::game::RoomFeature, 16);
GIGA_ROW_BYTES(giga::game::RoomRecord, 8);
GIGA_ROW_BYTES(giga::game::Room, 136);

GIGA_PO2(giga::game::kRoomBinDim);
GIGA_PO2(giga::game::kRoomBinCount);

static_assert(giga::game::kRoomBinDim << giga::game::kRoomBinShift
                  == giga::kMacroDim,
              "решётка бинов покрывает тор РОВНО: сдвиг и сторона не "
              "разъехались, иначе у крайнего бина другой размер — "
              "привилегированное место, которого изотропия не допускает");
