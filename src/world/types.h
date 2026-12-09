#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>

#include "core/wrap.h"

namespace giga {

inline constexpr int kMacroDim = 128;
inline constexpr std::size_t kMacroCells =
    static_cast<std::size_t>(kMacroDim) * kMacroDim * kMacroDim;

inline constexpr int kSubDim = 8;
inline constexpr int kSubVoxels = kSubDim * kSubDim * kSubDim;
inline constexpr std::size_t kSubMaskWords = (kSubVoxels + 63) / 64;

// Метры (клетка ≈ 2 м, атом 0.25 м): скорости и ускорения тел читаются в настоящих м/с
inline constexpr float kCellSize = 2.0f;
inline constexpr float kVoxelSize = kCellSize / static_cast<float>(kSubDim);

inline constexpr float kWorldExtent = kMacroDim * kCellSize;

inline constexpr float kFogEndFrac = 0.50f;
inline constexpr float kFogStartFrac = kFogEndFrac / 2.0f;
static_assert(kWorldExtent * kFogEndFrac == 128.0f,
              "предел однозначной дальности на торе = period/2 = 128 м; если "
              "поехал kMacroDim или kCellSize — поехал и tCap марша");
static_assert(kWorldExtent * kFogStartFrac == 64.0f,
              "старт дымки = половина однозначной дальности = 64 м");

// Caller must pass in-range coordinates (wrap_macro first).
inline std::size_t macro_index(int x, int y, int z) {
    return static_cast<std::size_t>(x)
         + static_cast<std::size_t>(y) * kMacroDim
         + static_cast<std::size_t>(z) * kMacroDim * kMacroDim;
}

inline int wrap_macro(int c) { return wrapi(c, kMacroDim); }

// floor, не static_cast: каст округляет к нулю, и −0.1 м попало бы в клетку 0 вместо 127
inline int cell_of_metres(float m) {
    return wrap_macro(static_cast<int>(std::floor(m / kCellSize)));
}

inline int sub_bit(int sx, int sy, int sz) {
    return sx + sy * kSubDim + sz * kSubDim * kSubDim;
}

} // namespace giga

#include "core/po2.h"

GIGA_PO2(giga::kMacroDim);
GIGA_PO2(giga::kSubDim);
GIGA_PO2(giga::kSubVoxels);

static_assert(giga::po2_log2(giga::kMacroDim) == 7,
              "сторона мира 128 = 2^7: адрес клетки берётся сдвигом на 7, и "
              "это число живёт в GIGA_MACRO_DIM, который CMakeLists парсит "
              "отсюда и раздаёт шейдерам (-DGIGA_*)");
static_assert(giga::po2_log2(giga::kSubDim) == 3,
              "сторона субблока 8 = 2^3: sub_bit складывает три сдвига по 3");
static_assert(giga::kSubMaskWords * 64 == giga::kSubVoxels,
              "512 субвокселей упаковываются В ТОЧНОСТИ в 8 слов по 64 бита — "
              "без остатка и без хвостового слова с мусорными битами. Это и "
              "есть причина, по которой сторона субблока обязана быть "
              "степенью двойки: полубитовое слово сделало бы маску ЛОЖЬЮ в "
              "старших битах, и `full()` перестал бы отвечать правду.");
