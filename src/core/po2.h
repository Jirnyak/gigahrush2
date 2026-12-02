#pragma once
#include <bit>
#include <cstdint>
#include <type_traits>

namespace giga {

// Шаблон, не перегрузки u64/i64: int-кап приводится к обеим одинаково — вызов неоднозначен
template <class T>
inline constexpr bool is_po2(T v) {
    static_assert(std::is_integral_v<T>, "кап — целое число");
    if constexpr (std::is_signed_v<T>) {
        if (v <= 0) return false;
    }
    return std::has_single_bit(static_cast<std::uint64_t>(v));
}

inline constexpr int po2_log2(std::uint64_t v) { return std::countr_zero(v); }

#define GIGA_PO2(CAP)                                                          \
    static_assert(::giga::is_po2(CAP),                                         \
                  #CAP ": кап обязан быть степенью двойки (CANON S15.2 — "     \
                       "«не эстетика, а отсутствие делений»). На степени "     \
                       "двойки адрес берётся маской и сдвигом; стоит ей "      \
                       "уйти — заворот тора, индекс страницы и бит маски "     \
                       "начинают требовать деления, и ни один рантайм-тест "   \
                       "этого не поймает, потому что до смены числа оба "      \
                       "написания давали ПОБИТОВО одно и то же.")

} // namespace giga
