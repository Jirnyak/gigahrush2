#pragma once
#include <cstdint>
#include <vector>

#include "core/math.h"
#include "world/material_props.h"
#include "world/subfield.h"
#include "world/world.h"

namespace giga {

inline constexpr const char* kSubMaterialName = "sub_material";

// Absolute sub-voxel grid: 128 cells x 8 = 1024 per axis, a power of two, so
// toroidal wrap is a mask.
inline constexpr int kSubGridDim = kMacroDim * kSubDim;
inline constexpr int kSubGridMask = kSubGridDim - 1;

// One removed sub-voxel: packed cell index + sub bit, and the material it was.
// 8 bytes; `cell` is the flat macro_index, `bit` the sub_bit.
struct CarvedVoxel {
    std::uint32_t cell;
    std::uint16_t bit;
    CellType mat;
};

struct CarveOp {
    float x = 0, y = 0, z = 0; // centre, world metres (toroidal)
    float radius = 0;          // metres; power falls off quadratically to 0 here
    std::uint16_t power = 0;   // applied power at the centre (hardness scale)
    std::uint32_t seed = 0;    // deterministic stream id — server's choice
    std::int32_t detachLimit = kSubVoxels;
};

struct CarveResult {
    std::vector<CarvedVoxel> destroyed;
    std::vector<CarvedVoxel> detached;
    std::vector<std::uint32_t> dirtyCells;
    std::uint32_t shielded = 0;
    void clear() {
        destroyed.clear();
        detached.clear();
        dirtyCells.clear();
        shielded = 0;
    }
};

struct CarveScratch {
    std::vector<std::uint32_t> slots; // open addressing, stores key+1, 0=empty
    std::vector<std::uint32_t> runs;  // run id per slot (valid where slots!=0)
    std::vector<std::uint32_t> used;  // occupied slot indices, for cheap wipe

    // --- кэш иерархического судьи (живёт одну развёртку: маски не меняются,
    // конверсия трогает только материалы) --------------------------------
    std::vector<std::uint32_t> cellSlotKey; // open addressing: cell+1
    std::vector<std::uint32_t> cellSlotVal; // -> entry-индекс разбиения
    std::vector<std::uint32_t> cellSlotUsed;
    std::vector<std::uint32_t> partFirst;   // entry -> первый компонент
    std::vector<std::uint16_t> partCount;   // entry -> число компонентов
    std::vector<std::uint64_t> compWords;   // 8 слов маски на компонент
    std::vector<std::uint32_t> nodeQueue;   // BFS узлов: (cell<<8)|comp
};

inline constexpr std::int32_t kDetachNodeBudget = 512;

// The deterministic per-sub-voxel roll hash. Public so tests and future
// consumers (e.g. a client-side predictor) can reproduce the server's rolls.
std::uint32_t carve_hash(std::uint32_t seed, std::uint32_t cell,
                         std::uint32_t bit);

inline constexpr std::uint32_t kCarveEnduranceStressInv = 2;  // σ_вын/σ_пр = 1/2
inline constexpr std::uint32_t kCarveEnduranceInv =
    kCarveEnduranceStressInv * kCarveEnduranceStressInv;      // по энергии: 1/4

// power — сила, дошедшая до атома (после спада), а не в центре удара: порог — закон материала
bool carve_roll(std::uint32_t h, std::uint16_t power, std::uint16_t hardness);

// Material of one sub-voxel: the sub_material page if the cell is mixed, else
// the cell's uniform CellType.
CellType sub_material_at(const World& w, int cx, int cy, int cz, int sx,
                         int sy, int sz);
CellType atom_at(const World& w, const vec3& p);

CellType* materialize_sub_page(World& w, std::size_t ci);

inline bool uniform_mask(const SubMask& m) { return m.empty() || m.full(); }

bool settle_sub_page(World& w, std::size_t ci);

inline constexpr std::uint32_t kMatterBudgetUnlimited = 0xFFFFFFFFu;

enum class MatterWriteMode : std::uint8_t {
    AirOnly = 0,
    Replace = 1,
    ReplaceAirAndMedium = 2,
};

enum class MatterAtomStatus : std::uint8_t {
    Written = 0,
    Unchanged,
    Shielded,
    Occupied,
    Invalid,
};

struct MatterWriteResult {
    std::uint32_t written = 0;
    std::uint32_t skippedShield = 0;
    std::uint32_t skippedOccupied = 0;
    std::uint32_t skippedBudget = 0;
    std::uint32_t skippedInvalid = 0;
    bool maskChanged = false;
    bool solidChanged = false;
};

struct MatterWriteCounters {
    std::uint64_t calls = 0;
    std::uint64_t written = 0;
    std::uint64_t shortEvents = 0;
    std::uint64_t lostAtoms = 0;
    std::uint64_t shieldRejects = 0;
    std::uint64_t budgetRejects = 0;
    std::uint64_t invalidRejects = 0;
};

struct CarveDiagCounters {
    std::uint64_t shieldRejects = 0;
    std::uint64_t invalidCalls = 0;
};

MatterWriteCounters matter_write_counters();
void matter_write_counters_reset();

CarveDiagCounters carve_diag_counters();
void carve_diag_counters_reset();

MatterAtomStatus write_matter_atom(World& w, int cx, int cy, int cz, int sx,
                                   int sy, int sz, CellType mat,
                                   MatterWriteMode mode,
                                   std::vector<std::uint32_t>* dirtyCells,
                                   bool* outMaskChanged = nullptr,
                                   bool* outSolidChanged = nullptr);

std::uint32_t write_matter_bits(World& w, int cx, int cy, int cz, int wz,
                                std::uint64_t bits, CellType mat,
                                std::vector<std::uint32_t>* dirtyCells = nullptr);

MatterWriteResult write_matter_point(World& w, const vec3& pos, CellType mat,
                                     int count, std::uint32_t maxAtoms,
                                     MatterWriteMode mode,
                                     std::vector<std::uint32_t>& dirtyCells);

MatterWriteResult write_matter_sphere(World& w, const vec3& centre,
                                      float radius, CellType mat,
                                      std::uint32_t maxAtoms,
                                      MatterWriteMode mode,
                                      std::vector<std::uint32_t>& dirtyCells);

void set_sub_material(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
                      CellType mat);

int pour_matter(World& w, const vec3& pos, CellType mat, int count,
                std::vector<std::uint32_t>& dirtyCells);

std::int32_t carve_sphere(World& w, const CarveOp& op, CarveScratch& scratch,
                          CarveResult& out);

bool carve_at(World& w, int cx, int cy, int cz, int sx, int sy, int sz,
              std::uint16_t power, std::uint32_t seed, CarveScratch& scratch,
              CarveResult& out);

std::int32_t detach_scan(World& w, int cx, int cy, int cz, int sx, int sy,
                         int sz, CarveScratch& scratch, CarveResult& out);

std::int32_t detach_judge_cells(World& w, const std::uint32_t* cells,
                                std::size_t n, CarveScratch& scratch,
                                CarveResult& out);

void collect_mobile_support_cells(const World& w,
                                  std::vector<std::uint32_t>& out);

std::uint64_t support_gen();

// A: положить дело (клетка-очаг). Дедуп по клетке; оправданный при
// текущем поколении очаг не кладётся повторно (кэш оправданий).
void big_judge_enqueue(std::uint32_t cell);

// Смена этажа: очередь и текущее дело гасятся (мир уехал).
void big_judge_reset();

std::uint32_t detach_cap_events();

void big_judge_step(World& w, std::vector<std::uint32_t>& dirtyOut);

// Бюджеты шага для тестов/A-B (0 = не менять). Дефолты выведены в .cpp.
void big_judge_budgets(std::uint32_t floodNodes, std::uint32_t convertCells);

struct BigJudgeCounters {
    std::uint64_t cases = 0;      // дел ВЗЯТО в фазе 0 (включая оправданные)
    std::uint64_t opens = 0;      // из них ОТКРЫТО (big_open_case == true)
    std::uint64_t floodNodes = 0; // узлов флуда пройдено фазой 1
    std::uint64_t steps = 0;      // вызовов big_judge_step (= сим-тиков)
};
BigJudgeCounters big_judge_counters();

std::uint32_t big_judge_flood_budget();

struct BigCourtStatus {
    std::uint32_t pending = 0;           // дел в очереди
    std::uint32_t phase = 0;             // 0 idle / 1 флуд / 2 конверсия
    std::uint32_t caseNodes = 0;         // узлов собрано текущим делом
    std::uint32_t convertLeft = 0;       // узлов осталось конвертировать
    std::uint32_t verdictsLoose = 0;
    std::uint32_t verdictsSupported = 0; // оправданий (перколяция/щит)
    std::uint32_t retries = 0;           // пересуды по грязи
};
BigCourtStatus big_judge_status();

} // namespace giga
