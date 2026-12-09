#include "app/cpuid_guard.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#if defined(_M_X64) || defined(_M_IX86) || defined(__x86_64__) || defined(__i386__)
#define GIGA_CPUID_X86 1
#if defined(_MSC_VER)
#include <intrin.h>
#else
#include <cpuid.h>
#endif
#else
#define GIGA_CPUID_X86 0
#endif

#if defined(GIGA_CPUID_GUARD_ISOLATED) && GIGA_CPUID_X86 && (defined(__AVX2__) || defined(__AVX__))
#error "cpuid_guard.cpp must compile without AVX/AVX2 flags or pre-2013 CPUs SIGILL before CPUID"
#endif

namespace giga::app {

namespace {

std::atomic<bool> g_cpuidChecked{false};

#if GIGA_CPUID_X86

constexpr std::uint32_t kLeaf1EcxFma = 1u << 12;
constexpr std::uint32_t kLeaf1EcxXsave = 1u << 26;
constexpr std::uint32_t kLeaf1EcxOsXsave = 1u << 27;
constexpr std::uint32_t kLeaf1EcxAvx = 1u << 28;
constexpr std::uint32_t kLeaf7EbxBmi1 = 1u << 3;
constexpr std::uint32_t kLeaf7EbxAvx2 = 1u << 5;
constexpr std::uint32_t kLeaf7EbxBmi2 = 1u << 8;
constexpr std::uint64_t kXcr0SseAvxMask = 0x6u;

void cpuid_leaf(std::uint32_t leaf, std::uint32_t subleaf, std::uint32_t out[4]) noexcept {
#if defined(_MSC_VER)
    int regs[4] = {0, 0, 0, 0};
    __cpuidex(regs, static_cast<int>(leaf), static_cast<int>(subleaf));
    for (int i = 0; i < 4; ++i) {
        out[i] = static_cast<std::uint32_t>(regs[i]);
    }
#else
    std::uint32_t eax = 0;
    std::uint32_t ebx = 0;
    std::uint32_t ecx = 0;
    std::uint32_t edx = 0;
    __cpuid_count(leaf, subleaf, eax, ebx, ecx, edx);
    out[0] = eax;
    out[1] = ebx;
    out[2] = ecx;
    out[3] = edx;
#endif
}

std::uint64_t read_xcr0() noexcept {
#if defined(_MSC_VER)
    return static_cast<std::uint64_t>(_xgetbv(0u));
#else
    std::uint32_t lo = 0;
    std::uint32_t hi = 0;
    // Raw xgetbv opcode (0F 01 D0) stays valid even when compiled with -mno-xsave/-mno-avx.
    __asm__ volatile(".byte 0x0f, 0x01, 0xd0" : "=a"(lo), "=d"(hi) : "c"(0u));
    return (static_cast<std::uint64_t>(hi) << 32) | static_cast<std::uint64_t>(lo);
#endif
}

void append_token(char* dst, std::size_t cap, std::size_t& len, const char* tok) noexcept {
    if (len >= cap - 1) return;
    if (len > 0) {
        if (len + 2 >= cap) return;
        dst[len++] = ',';
        dst[len++] = ' ';
    }
    for (std::size_t i = 0; tok[i] != '\0' && len + 1 < cap; ++i) {
        dst[len++] = tok[i];
    }
    dst[len] = '\0';
}

void format_missing(const CpuidAvx2Report& r, char* dst, std::size_t cap) noexcept {
    std::size_t len = 0;
    dst[0] = '\0';
    if (!r.hasAvx2) append_token(dst, cap, len, "AVX2");
    if (!r.hasFma) append_token(dst, cap, len, "FMA");
    if (!r.hasAvx) append_token(dst, cap, len, "AVX");
    if (!r.hasXsave || !r.hasOsXsave) append_token(dst, cap, len, "OSXSAVE");
    if (r.hasOsXsave && !r.hasXcr0Avx) append_token(dst, cap, len, "XCR0(XMM+YMM)");
#if defined(_MSC_VER)
    if (!r.hasBmi1) append_token(dst, cap, len, "BMI1");
    if (!r.hasBmi2) append_token(dst, cap, len, "BMI2");
#endif
    if (len == 0) append_token(dst, cap, len, "AVX2");
}

[[noreturn]] void report_unsupported_and_exit(const CpuidAvx2Report& r) noexcept {
    char missing[128];
    format_missing(r, missing, sizeof missing);
    std::fprintf(
        stderr,
        "[cpuid] FATAL: GigaHrush 2 requires an x86-64 CPU with AVX2+FMA "
        "(Intel Haswell 2013+ / AMD Excavator or Zen 2015+) and OS AVX state. "
        "Missing: %s\n",
        missing);
    std::fflush(stderr);
#if defined(_WIN32)
    wchar_t wmissing[128];
    std::size_t wi = 0;
    for (; missing[wi] != '\0' && wi + 1 < 128; ++wi) {
        wmissing[wi] = static_cast<wchar_t>(static_cast<std::uint8_t>(missing[wi]));
    }
    wmissing[wi] = L'\0';
    wchar_t wmsg[512];
    std::swprintf(
        wmsg,
        sizeof(wmsg) / sizeof(wmsg[0]),
        L"Для запуска GigaHrush 2 требуется 64-разрядный процессор с поддержкой "
        L"AVX2 и FMA (Intel Haswell 2013+ / AMD Zen 2017+) и 64-разрядная ОС с AVX.\n\n"
        L"GigaHrush 2 requires an x86-64 CPU with AVX2 and FMA support "
        L"(Intel Haswell 2013+ / AMD Zen 2017+) and OS AVX support.\n\n"
        L"Отсутствует / Missing: %ls",
        wmissing);
    MessageBoxW(nullptr, wmsg, L"GigaHrush 2", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
    ExitProcess(1u);
#else
    std::_Exit(1);
#endif
}

#endif

}

CpuidAvx2Report cpuid_probe_avx2() noexcept {
    CpuidAvx2Report r{};
#if GIGA_CPUID_X86
    r.isX86 = true;
    r.supported = false;

    std::uint32_t regs[4] = {0, 0, 0, 0};
    cpuid_leaf(0u, 0u, regs);
    const std::uint32_t maxLeaf = regs[0];
    r.hasLeaf7 = (maxLeaf >= 7u);

    if (maxLeaf >= 1u) {
        cpuid_leaf(1u, 0u, regs);
        r.hasFma = (regs[2] & kLeaf1EcxFma) != 0u;
        r.hasXsave = (regs[2] & kLeaf1EcxXsave) != 0u;
        r.hasOsXsave = (regs[2] & kLeaf1EcxOsXsave) != 0u;
        r.hasAvx = (regs[2] & kLeaf1EcxAvx) != 0u;
    }

    // Calling xgetbv without OSXSAVE raises #UD on pre-XSAVE CPUs or VMs.
    if (r.hasOsXsave) {
        r.hasXcr0Avx = (read_xcr0() & kXcr0SseAvxMask) == kXcr0SseAvxMask;
    }

    if (r.hasLeaf7) {
        cpuid_leaf(7u, 0u, regs);
        r.hasBmi1 = (regs[1] & kLeaf7EbxBmi1) != 0u;
        r.hasAvx2 = (regs[1] & kLeaf7EbxAvx2) != 0u;
        r.hasBmi2 = (regs[1] & kLeaf7EbxBmi2) != 0u;
    }

    r.supported = r.hasLeaf7 && r.hasXsave && r.hasOsXsave && r.hasXcr0Avx &&
                  r.hasAvx && r.hasAvx2 && r.hasFma;
#if defined(_MSC_VER)
    // MSVC /arch:AVX2 enables BMI1/BMI2 codegen alongside AVX2/FMA.
    r.supported = r.supported && r.hasBmi1 && r.hasBmi2;
#endif
#endif
    return r;
}

void cpuid_require_avx2() noexcept {
    if (g_cpuidChecked.load(std::memory_order_acquire)) return;
#if GIGA_CPUID_X86
    const CpuidAvx2Report r = cpuid_probe_avx2();
    if (!r.supported) {
        report_unsupported_and_exit(r);
    }
#endif
    g_cpuidChecked.store(true, std::memory_order_release);
}

}

#if GIGA_CPUID_X86
#if defined(_MSC_VER)
// .CRT$XIU runs before .CRT$XCU C++ initializers and main()'s AVX2 prologue.
#pragma section(".CRT$XIU", long, read)
extern "C" {
int __cdecl giga_cpuid_preinit_fn() {
    giga::app::cpuid_require_avx2();
    return 0;
}
using GigaCpuidPreinitFn = int(__cdecl*)();
extern const GigaCpuidPreinitFn giga_cpuid_preinit_entry;
__declspec(allocate(".CRT$XIU")) const GigaCpuidPreinitFn giga_cpuid_preinit_entry =
    &giga_cpuid_preinit_fn;
}
#if defined(_M_X64)
#pragma comment(linker, "/INCLUDE:giga_cpuid_preinit_entry")
#elif defined(_M_IX86)
#pragma comment(linker, "/INCLUDE:_giga_cpuid_preinit_entry")
#endif
#elif defined(__GNUC__) || defined(__clang__)
// Priority 101 runs before default C++ global constructors and main().
__attribute__((constructor(101))) static void giga_cpuid_preinit_ctor() noexcept {
    giga::app::cpuid_require_avx2();
}
#endif
#endif
