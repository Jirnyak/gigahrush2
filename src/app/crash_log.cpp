#include "app/crash_log.h"

#include <atomic>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>

#include "app/app_paths.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__linux__)
#include <execinfo.h>
#endif
#endif

namespace giga::app {

namespace {

constexpr std::size_t kPathCap = 2048;
constexpr const char* kDefaultCrashPath = "logs/crash.log";

// Double-buffered so crash_log_set_path stays lock-free for a faulting thread.
struct CrashPathSlot {
    char utf8[kPathCap]{};
    char logsDirUtf8[kPathCap]{};
#ifdef _WIN32
    wchar_t wide[kPathCap]{};
    wchar_t fallbackWide[kPathCap]{};
    wchar_t dumpWide[kPathCap]{};
    wchar_t fallbackDumpWide[kPathCap]{};
    bool hasWide = false;
    bool hasFallbackWide = false;
    bool hasDumpWide = false;
    bool hasFallbackDumpWide = false;
#else
    char fallbackUtf8[kPathCap]{};
#endif
};

CrashPathSlot g_pathSlots[2]{};
std::atomic<int> g_activePathSlot{0};
std::atomic_flag g_pathWriteLock = ATOMIC_FLAG_INIT;

// Static BSS buffer avoids a 16 KB stack frame inside stack-overflow handlers.
char g_reportBuf[16384]{};

char g_buildVersion[64] = "gigahrush2";
char g_buildKind[32] = "unknown";
char g_buildDate[32] = "?";
char g_buildTime[32] = "?";
std::atomic<int> g_ctxFloor{0};
std::atomic<std::uint32_t> g_ctxFloorSeed{0};
std::atomic<std::uint64_t> g_ctxTick{0};
std::atomic<int> g_ctxSlot{1};
std::atomic<const char*> g_ctxPhase{"startup"};
std::atomic<std::uint64_t> g_installTimeMs{0};
std::atomic<std::uint64_t> g_posixTotalRamMib{0};

constexpr std::size_t kCrumbCap = 32;
struct CrashCrumb {
    std::atomic<std::uint32_t> state{0};
    std::uint64_t tick = 0;
    char tag[24]{};
    char msg[96]{};
};
CrashCrumb g_crumbs[kCrumbCap]{};
std::atomic<std::uint32_t> g_crumbSeq{0};

char g_gpuName[128]{};
std::uint32_t g_gpuDriverVer = 0;
std::uint32_t g_gpuApiVer = 0;
std::atomic<bool> g_hasGpu{false};

std::atomic<int> g_inCrash{0};
std::atomic<std::uint64_t> g_crashTid{0};
std::atomic<bool> g_crashDone{false};
std::atomic<bool> g_installed{false};
std::terminate_handler g_prevTerminate = nullptr;

#ifdef _WIN32
// pshpack4 layout matches Windows SDK dbghelp.h MINIDUMP_EXCEPTION_INFORMATION without importing C4091.
#pragma pack(push, 4)
struct MiniDumpExceptionInfo {
    DWORD ThreadId;
    PEXCEPTION_POINTERS ExceptionPointers;
    BOOL ClientPointers;
};
#pragma pack(pop)
using MiniDumpWriteDumpFn = BOOL(WINAPI*)(HANDLE, DWORD, HANDLE, ULONG,
                                          MiniDumpExceptionInfo*, void*, void*);
struct WinProcMemCounters {
    DWORD cb;
    DWORD PageFaultCount;
    SIZE_T PeakWorkingSetSize;
    SIZE_T WorkingSetSize;
    SIZE_T QuotaPeakPagedPoolUsage;
    SIZE_T QuotaPagedPoolUsage;
    SIZE_T QuotaPeakNonPagedPoolUsage;
    SIZE_T QuotaNonPagedPoolUsage;
    SIZE_T PagefileUsage;
    SIZE_T PeakPagefileUsage;
};
using GetProcMemInfoFn = BOOL(WINAPI*)(HANDLE, WinProcMemCounters*, DWORD);
HMODULE g_dbgHelp = nullptr;
HMODULE g_psapi = nullptr;
MiniDumpWriteDumpFn g_miniDumpWriteDump = nullptr;
GetProcMemInfoFn g_getProcMemInfo = nullptr;
LPTOP_LEVEL_EXCEPTION_FILTER g_prevFilter = nullptr;
using WinSigHandler = void (*)(int);
WinSigHandler g_prevAbrt = nullptr;
#else
constexpr std::size_t kAltStackBytes = 65536;
alignas(16) std::uint8_t g_altStack[kAltStackBytes]{};
stack_t g_prevAltStack{};
bool g_altStackInstalled = false;

struct SavedSig {
    int sig;
    struct sigaction prev;
    bool active;
};
SavedSig g_savedSigs[] = {
    {SIGSEGV, {}, false},
    {SIGABRT, {}, false},
    {SIGFPE,  {}, false},
    {SIGILL,  {}, false},
    {SIGBUS,  {}, false},
};
#endif

struct SafeBuf {
    char* data;
    std::size_t cap;
    std::size_t len;

    void put(char c) {
        if (len + 1 < cap) {
            data[len++] = c;
            data[len] = '\0';
        }
    }

    void str(const char* s) {
        if (!s) s = "(null)";
        while (*s && len + 1 < cap) {
            data[len++] = *s++;
        }
        if (cap > 0) data[len < cap ? len : cap - 1] = '\0';
    }

    void u64(std::uint64_t v) {
        char tmp[24];
        std::size_t n = 0;
        if (v == 0) {
            put('0');
            return;
        }
        while (v > 0 && n < sizeof tmp) {
            tmp[n++] = static_cast<char>('0' + (v % 10));
            v /= 10;
        }
        while (n > 0) put(tmp[--n]);
    }

    void i64(std::int64_t v) {
        if (v < 0) {
            put('-');
            const std::uint64_t uv =
                static_cast<std::uint64_t>(-(v + 1)) + 1ULL;
            u64(uv);
        } else {
            u64(static_cast<std::uint64_t>(v));
        }
    }

    void dec2(std::uint32_t v) {
        put(static_cast<char>('0' + ((v / 10u) % 10u)));
        put(static_cast<char>('0' + (v % 10u)));
    }

    void dec3(std::uint32_t v) {
        put(static_cast<char>('0' + ((v / 100u) % 10u)));
        put(static_cast<char>('0' + ((v / 10u) % 10u)));
        put(static_cast<char>('0' + (v % 10u)));
    }

    void dec4(std::uint32_t v) {
        put(static_cast<char>('0' + ((v / 1000u) % 10u)));
        put(static_cast<char>('0' + ((v / 100u) % 10u)));
        put(static_cast<char>('0' + ((v / 10u) % 10u)));
        put(static_cast<char>('0' + (v % 10u)));
    }

    void hex64(std::uint64_t v, int minDigits = 16) {
        static constexpr char kHex[] = "0123456789abcdef";
        str("0x");
        char tmp[16];
        int n = 0;
        if (v == 0) {
            tmp[n++] = '0';
        } else {
            while (v > 0 && n < 16) {
                tmp[n++] = kHex[v & 0xFULL];
                v >>= 4;
            }
        }
        for (int pad = n; pad < minDigits; ++pad) put('0');
        while (n > 0) put(tmp[--n]);
    }

    void hex32(std::uint32_t v) { hex64(v, 8); }
};

void copy_cstr_bounded(char* dst, std::size_t cap, const char* src) {
    if (cap == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    std::size_t i = 0;
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

std::uint64_t current_tid_safe() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(GetCurrentThreadId());
#else
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pthread_self()));
#endif
}

std::uint64_t monotonic_ms_safe() {
#ifdef _WIN32
    return static_cast<std::uint64_t>(GetTickCount64());
#else
    struct timespec ts{};
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0) {
        return static_cast<std::uint64_t>(ts.tv_sec) * 1000ull +
               static_cast<std::uint64_t>(ts.tv_nsec) / 1000000ull;
    }
    return 0ull;
#endif
}

void sleep_ms_safe(std::uint32_t ms) {
#ifdef _WIN32
    Sleep(static_cast<DWORD>(ms));
#else
    struct timespec req{};
    req.tv_sec = static_cast<time_t>(ms / 1000u);
    req.tv_nsec = static_cast<long>((ms % 1000u) * 1000000u);
    nanosleep(&req, nullptr);
#endif
}

bool begin_crash_report() {
    const std::uint64_t self = current_tid_safe();
    if (g_inCrash.exchange(1, std::memory_order_acq_rel) == 0) {
        g_crashDone.store(false, std::memory_order_release);
        g_crashTid.store(self, std::memory_order_release);
        return true;
    }
    for (int spin = 0; spin < 1000; ++spin) {
        const std::uint64_t owner = g_crashTid.load(std::memory_order_acquire);
        if (owner != 0) {
            if (owner == self) return false;
            break;
        }
        if (g_crashDone.load(std::memory_order_acquire)) return false;
    }
    for (int wait = 0; wait < 200; ++wait) {
        if (g_crashDone.load(std::memory_order_acquire)) break;
        sleep_ms_safe(10);
    }
    return false;
}

void end_crash_report() {
    g_crashDone.store(true, std::memory_order_release);
}

std::string parent_dir_utf8(const char* path) {
    if (!path) return {};
    const char* lastSep = nullptr;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') lastSep = p;
    }
    if (!lastSep || lastSep == path) return {};
#ifdef _WIN32
    if (lastSep - path == 2 && path[1] == ':')
        return std::string(path, 3);
#endif
    return std::string(path, static_cast<std::size_t>(lastSep - path));
}

#ifdef _WIN32
bool make_dump_path_w(const wchar_t* logPath, wchar_t* out, std::size_t cap) {
    if (!logPath || logPath[0] == L'\0' || cap < 6) return false;
    std::size_t len = 0;
    while (logPath[len] != L'\0' && len + 1 < cap) {
        out[len] = logPath[len];
        ++len;
    }
    if (logPath[len] != L'\0') return false;
    auto eq_ci = [](wchar_t a, wchar_t b) {
        return a == b || (a >= L'A' && a <= L'Z' && (a + 32) == b);
    };
    if (len >= 4 && out[len - 4] == L'.' && eq_ci(out[len - 3], L'l') &&
        eq_ci(out[len - 2], L'o') && eq_ci(out[len - 1], L'g')) {
        out[len - 3] = L'd';
        out[len - 2] = L'm';
        out[len - 1] = L'p';
        out[len] = L'\0';
        return true;
    }
    if (len + 4 >= cap) return false;
    out[len++] = L'.';
    out[len++] = L'd';
    out[len++] = L'm';
    out[len++] = L'p';
    out[len] = L'\0';
    return true;
}
#endif

void store_crash_path(const char* pathUtf8) {
    const char* src =
        (pathUtf8 != nullptr && *pathUtf8 != '\0') ? pathUtf8 : kDefaultCrashPath;
    const std::string parent = parent_dir_utf8(src);
    if (!parent.empty()) (void)ensure_directory(parent);

    while (g_pathWriteLock.test_and_set(std::memory_order_acquire)) {
    }
    const int cur = g_activePathSlot.load(std::memory_order_relaxed);
    const int next = 1 - cur;
    CrashPathSlot& dst = g_pathSlots[next];
    copy_cstr_bounded(dst.utf8, kPathCap, src);
    copy_cstr_bounded(dst.logsDirUtf8, kPathCap,
                      parent.empty() ? "." : parent.c_str());
#ifdef _WIN32
    dst.hasWide = false;
    dst.hasDumpWide = false;
    int wlen = MultiByteToWideChar(
        CP_UTF8, MB_ERR_INVALID_CHARS, dst.utf8, -1, dst.wide,
        static_cast<int>(kPathCap));
    if (wlen <= 0) {
        wlen = MultiByteToWideChar(
            CP_ACP, 0, dst.utf8, -1, dst.wide, static_cast<int>(kPathCap));
    }
    if (wlen > 0) {
        dst.hasWide = true;
        dst.hasDumpWide = make_dump_path_w(dst.wide, dst.dumpWide, kPathCap);
    }

    dst.hasFallbackWide = false;
    dst.hasFallbackDumpWide = false;
    static constexpr wchar_t kLeafW[] = L"gigahrush2_crash.log";
    constexpr std::size_t kLeafLen = (sizeof kLeafW / sizeof kLeafW[0]) - 1;
    const DWORD tlen = GetTempPathW(static_cast<DWORD>(kPathCap), dst.fallbackWide);
    if (tlen > 0 && static_cast<std::size_t>(tlen) + kLeafLen + 1 < kPathCap) {
        std::memcpy(dst.fallbackWide + tlen, kLeafW,
                    (kLeafLen + 1) * sizeof(wchar_t));
        dst.hasFallbackWide = true;
        dst.hasFallbackDumpWide =
            make_dump_path_w(dst.fallbackWide, dst.fallbackDumpWide, kPathCap);
    }
#else
    const char* tmpDir = std::getenv("TMPDIR");
    if (!tmpDir || *tmpDir == '\0') tmpDir = "/tmp";
    copy_cstr_bounded(dst.fallbackUtf8, kPathCap, tmpDir);
    const std::size_t tlen = std::strlen(dst.fallbackUtf8);
    if (tlen > 0 && dst.fallbackUtf8[tlen - 1] != '/' && tlen + 1 < kPathCap) {
        dst.fallbackUtf8[tlen] = '/';
        dst.fallbackUtf8[tlen + 1] = '\0';
    }
    const std::size_t curLen = std::strlen(dst.fallbackUtf8);
    copy_cstr_bounded(dst.fallbackUtf8 + curLen, kPathCap - curLen,
                      "gigahrush2_crash.log");
#endif
    g_activePathSlot.store(next, std::memory_order_release);
    g_pathWriteLock.clear(std::memory_order_release);
}

void write_common_header(SafeBuf& b) {
    const CrashPathSlot& pathSlot =
        g_pathSlots[g_activePathSlot.load(std::memory_order_acquire)];
    b.str("=== GIGAHRUSH 2 CRASH REPORT ===\n");
    b.str("steam_bugreport: attach this log (and .dmp next to it if present) to your bug report\n");
    b.str("report_path: ");
    b.str(pathSlot.utf8[0] ? pathSlot.utf8 : kDefaultCrashPath);
    b.put('\n');
    b.str("logs_dir: ");
    b.str(pathSlot.logsDirUtf8[0] ? pathSlot.logsDirUtf8 : ".");
    b.put('\n');
    b.str("build: ");
    b.str(g_buildVersion[0] ? g_buildVersion : "gigahrush2");
    b.str(" (");
    b.str(g_buildKind[0] ? g_buildKind : "unknown");
    b.str(") compiled ");
    b.str(g_buildDate[0] ? g_buildDate : "?");
    b.put(' ');
    b.str(g_buildTime[0] ? g_buildTime : "?");
#ifdef _WIN32
#if defined(_M_X64)
    b.str(" [Windows x64]\n");
#elif defined(_M_ARM64)
    b.str(" [Windows arm64]\n");
#else
    b.str(" [Windows]\n");
#endif
#elif defined(__APPLE__)
#if defined(__aarch64__)
    b.str(" [macOS arm64]\n");
#else
    b.str(" [macOS x86_64]\n");
#endif
#elif defined(__linux__)
    b.str(" [Linux]\n");
#else
    b.str(" [POSIX]\n");
#endif

    b.str("context: phase=");
    const char* phase = g_ctxPhase.load(std::memory_order_relaxed);
    b.str(phase ? phase : "?");
    b.str(" floor=");
    b.i64(g_ctxFloor.load(std::memory_order_relaxed));
    b.str(" floor_seed=");
    b.hex32(g_ctxFloorSeed.load(std::memory_order_relaxed));
    b.str(" sim_tick=");
    b.u64(g_ctxTick.load(std::memory_order_relaxed));
    b.str(" save_slot=");
    b.i64(g_ctxSlot.load(std::memory_order_relaxed));
    const std::uint64_t t0 = g_installTimeMs.load(std::memory_order_relaxed);
    const std::uint64_t tNow = monotonic_ms_safe();
    if (t0 > 0 && tNow >= t0) {
        b.str(" uptime_sec=");
        b.u64((tNow - t0) / 1000ull);
    }
    b.put('\n');

#ifdef _WIN32
    b.str("memory:");
    if (g_getProcMemInfo) {
        WinProcMemCounters pmc{};
        pmc.cb = sizeof(pmc);
        if (g_getProcMemInfo(GetCurrentProcess(), &pmc, sizeof(pmc))) {
            b.str(" rss=");
            b.u64(static_cast<std::uint64_t>(pmc.WorkingSetSize) /
                  (1024ull * 1024ull));
            b.str("MiB peak_rss=");
            b.u64(static_cast<std::uint64_t>(pmc.PeakWorkingSetSize) /
                  (1024ull * 1024ull));
            b.str("MiB commit=");
            b.u64(static_cast<std::uint64_t>(pmc.PagefileUsage) /
                  (1024ull * 1024ull));
            b.str("MiB");
        }
    }
    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        b.str(" system_avail=");
        b.u64(static_cast<std::uint64_t>(ms.ullAvailPhys) /
              (1024ull * 1024ull));
        b.str("/");
        b.u64(static_cast<std::uint64_t>(ms.ullTotalPhys) /
              (1024ull * 1024ull));
        b.str("MiB load=");
        b.u64(static_cast<std::uint64_t>(ms.dwMemoryLoad));
        b.put('%');
    }
    b.put('\n');
#else
    const std::uint64_t totalRam =
        g_posixTotalRamMib.load(std::memory_order_relaxed);
    if (totalRam > 0) {
        b.str("memory: system_total=");
        b.u64(totalRam);
        b.str("MiB\n");
    }
#endif

    if (g_hasGpu.load(std::memory_order_acquire)) {
        b.str("gpu: ");
        b.str(g_gpuName);
        b.str(" driver=");
        b.hex32(g_gpuDriverVer);
        b.str(" api=");
        b.hex32(g_gpuApiVer);
        b.put('\n');
    }
}

void append_breadcrumbs(SafeBuf& b) {
    struct CrumbRef {
        std::uint32_t seq;
        std::uint32_t idx;
    };
    CrumbRef order[kCrumbCap]{};
    std::size_t count = 0;
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(kCrumbCap); ++i) {
        const std::uint32_t st = g_crumbs[i].state.load(std::memory_order_acquire);
        if (st == 0u || (st & 1u) != 0u) continue;
        order[count++] = CrumbRef{st >> 1, i};
    }
    if (count == 0) return;
    for (std::size_t i = 1; i < count; ++i) {
        const CrumbRef key = order[i];
        std::size_t j = i;
        while (j > 0 && order[j - 1].seq > key.seq) {
            order[j] = order[j - 1];
            --j;
        }
        order[j] = key;
    }
    b.str("breadcrumbs:\n");
    for (std::size_t i = 0; i < count; ++i) {
        const CrashCrumb& c = g_crumbs[order[i].idx];
        const std::uint32_t st = c.state.load(std::memory_order_acquire);
        if ((st & 1u) != 0u || (st >> 1) != order[i].seq) continue;
        b.str("  [t=");
        b.u64(c.tick);
        b.str("] ");
        b.str(c.tag);
        b.str(": ");
        b.str(c.msg);
        b.put('\n');
    }
}

#ifdef _WIN32

const char* win_exception_name(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION:         return "EXCEPTION_ACCESS_VIOLATION";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "EXCEPTION_ARRAY_BOUNDS_EXCEEDED";
    case EXCEPTION_BREAKPOINT:               return "EXCEPTION_BREAKPOINT";
    case EXCEPTION_DATATYPE_MISALIGNMENT:    return "EXCEPTION_DATATYPE_MISALIGNMENT";
    case EXCEPTION_FLT_DENORMAL_OPERAND:     return "EXCEPTION_FLT_DENORMAL_OPERAND";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "EXCEPTION_FLT_DIVIDE_BY_ZERO";
    case EXCEPTION_FLT_INEXACT_RESULT:       return "EXCEPTION_FLT_INEXACT_RESULT";
    case EXCEPTION_FLT_INVALID_OPERATION:    return "EXCEPTION_FLT_INVALID_OPERATION";
    case EXCEPTION_FLT_OVERFLOW:             return "EXCEPTION_FLT_OVERFLOW";
    case EXCEPTION_FLT_STACK_CHECK:          return "EXCEPTION_FLT_STACK_CHECK";
    case EXCEPTION_FLT_UNDERFLOW:            return "EXCEPTION_FLT_UNDERFLOW";
    case EXCEPTION_ILLEGAL_INSTRUCTION:      return "EXCEPTION_ILLEGAL_INSTRUCTION";
    case EXCEPTION_IN_PAGE_ERROR:            return "EXCEPTION_IN_PAGE_ERROR";
    case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "EXCEPTION_INT_DIVIDE_BY_ZERO";
    case EXCEPTION_INT_OVERFLOW:             return "EXCEPTION_INT_OVERFLOW";
    case EXCEPTION_INVALID_DISPOSITION:      return "EXCEPTION_INVALID_DISPOSITION";
    case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "EXCEPTION_NONCONTINUABLE_EXCEPTION";
    case EXCEPTION_PRIV_INSTRUCTION:         return "EXCEPTION_PRIV_INSTRUCTION";
    case EXCEPTION_SINGLE_STEP:              return "EXCEPTION_SINGLE_STEP";
    case EXCEPTION_STACK_OVERFLOW:           return "EXCEPTION_STACK_OVERFLOW";
    case 0xE06D7363UL:                       return "CPP_UNHANDLED_EXCEPTION";
    default:                                 return "UNKNOWN_EXCEPTION";
    }
}

void append_win_module_offset(SafeBuf& b, std::uintptr_t addr) {
    if (addr == 0) return;
    HMODULE mod = nullptr;
    const LPCWSTR addrPtr = reinterpret_cast<LPCWSTR>(addr);
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            addrPtr, &mod) ||
        mod == nullptr) {
        return;
    }
    wchar_t modPathW[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(mod, modPathW, MAX_PATH);
    if (n == 0) return;

    const wchar_t* baseW = modPathW;
    for (DWORD i = 0; i < n; ++i) {
        if (modPathW[i] == L'\\' || modPathW[i] == L'/')
            baseW = &modPathW[i + 1];
    }
    char modUtf8[260]{};
    const int utf8Len = WideCharToMultiByte(
        CP_UTF8, 0, baseW, -1, modUtf8, static_cast<int>(sizeof modUtf8),
        nullptr, nullptr);
    if (utf8Len <= 0) return;

    const std::uintptr_t modBase = reinterpret_cast<std::uintptr_t>(mod);
    const std::uintptr_t rva = (addr >= modBase) ? (addr - modBase) : 0;
    b.str(" (");
    b.str(modUtf8);
    b.str(" + ");
    b.hex64(static_cast<std::uint64_t>(rva), 1);
    b.put(')');
}

void append_win_time(SafeBuf& b) {
    SYSTEMTIME st{};
    GetSystemTime(&st);
    b.str("time_utc: ");
    b.dec4(st.wYear);
    b.put('-');
    b.dec2(st.wMonth);
    b.put('-');
    b.dec2(st.wDay);
    b.put(' ');
    b.dec2(st.wHour);
    b.put(':');
    b.dec2(st.wMinute);
    b.put(':');
    b.dec2(st.wSecond);
    b.put('.');
    b.dec3(st.wMilliseconds);
    b.put('\n');
}

void append_win_backtrace(SafeBuf& b, ULONG skipFrames, USHORT maxFrames = 48u) {
    void* frames[48]{};
    const USHORT cap = maxFrames < 48u ? maxFrames : static_cast<USHORT>(48u);
    const USHORT captured = CaptureStackBackTrace(
        skipFrames, static_cast<ULONG>(cap), frames, nullptr);
    b.str("stack_frames: ");
    b.u64(captured);
    b.put('\n');
    for (USHORT i = 0; i < captured; ++i) {
        const std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(frames[i]);
        b.str("  #");
        b.dec2(static_cast<std::uint32_t>(i));
        b.put(' ');
        b.hex64(static_cast<std::uint64_t>(addr));
        append_win_module_offset(b, addr);
        b.put('\n');
    }
}

void write_all_win(HANDLE h, const char* buf, std::size_t len) {
    std::size_t off = 0;
    while (off < len) {
        const DWORD chunk = static_cast<DWORD>(len - off);
        DWORD written = 0;
        if (!WriteFile(h, buf + off, chunk, &written, nullptr) || written == 0)
            break;
        off += static_cast<std::size_t>(written);
    }
}

void write_win_report(const char* buf, std::size_t len) {
    const CrashPathSlot& slot =
        g_pathSlots[g_activePathSlot.load(std::memory_order_acquire)];
    HANDLE hFile = INVALID_HANDLE_VALUE;
    if (slot.hasWide) {
        hFile = CreateFileW(slot.wide, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (hFile == INVALID_HANDLE_VALUE && slot.hasFallbackWide) {
        hFile = CreateFileW(slot.fallbackWide, GENERIC_WRITE, FILE_SHARE_READ,
                            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (hFile != INVALID_HANDLE_VALUE) {
        write_all_win(hFile, buf, len);
        FlushFileBuffers(hFile);
        CloseHandle(hFile);
    }

    HANDLE hErr = GetStdHandle(STD_ERROR_HANDLE);
    if (hErr != INVALID_HANDLE_VALUE && hErr != nullptr) {
        write_all_win(hErr, buf, len);
    }
}

void write_win_minidump(EXCEPTION_POINTERS* ep) {
    if (!g_miniDumpWriteDump) return;
    const CrashPathSlot& slot =
        g_pathSlots[g_activePathSlot.load(std::memory_order_acquire)];
    const wchar_t* target = nullptr;
    HANDLE hDump = INVALID_HANDLE_VALUE;
    if (slot.hasDumpWide) {
        target = slot.dumpWide;
        hDump = CreateFileW(target, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (hDump == INVALID_HANDLE_VALUE && slot.hasFallbackDumpWide) {
        target = slot.fallbackDumpWide;
        hDump = CreateFileW(target, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (hDump == INVALID_HANDLE_VALUE) return;

    MiniDumpExceptionInfo mei{};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;
    // MiniDumpWithThreadInfo (0x1000) keeps dumps compact without touching potentially corrupt heap pointers.
    const BOOL ok = g_miniDumpWriteDump(
        GetCurrentProcess(), GetCurrentProcessId(), hDump, 0x00001000u,
        ep ? &mei : nullptr, nullptr, nullptr);
    if (ok) FlushFileBuffers(hDump);
    CloseHandle(hDump);
    if (!ok && target) DeleteFileW(target);
}

LONG WINAPI win_exception_filter(EXCEPTION_POINTERS* ep) {
    if (!begin_crash_report())
        return EXCEPTION_EXECUTE_HANDLER;

    SafeBuf b{g_reportBuf, sizeof g_reportBuf, 0};
    write_common_header(b);
    append_win_time(b);

    std::uintptr_t faultAddr = 0;
    if (ep && ep->ExceptionRecord) {
        const EXCEPTION_RECORD* er = ep->ExceptionRecord;
        faultAddr = reinterpret_cast<std::uintptr_t>(er->ExceptionAddress);
        b.str("exception: ");
        b.str(win_exception_name(er->ExceptionCode));
        b.str(" (code=");
        b.hex32(static_cast<std::uint32_t>(er->ExceptionCode));
        b.str(")\n");
        b.str("address: ");
        b.hex64(static_cast<std::uint64_t>(faultAddr));
        b.put('\n');

        if ((er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION ||
             er->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
            er->NumberParameters >= 2) {
            const ULONG_PTR kind = er->ExceptionInformation[0];
            b.str("access: ");
            b.str(kind == 0 ? "read" : (kind == 1 ? "write" : "execute"));
            b.str(" at ");
            b.hex64(static_cast<std::uint64_t>(er->ExceptionInformation[1]));
            b.put('\n');
        }
    }

    if (ep && ep->ContextRecord) {
        const CONTEXT* ctx = ep->ContextRecord;
#if defined(_M_X64)
        b.str("regs: rip=");
        b.hex64(ctx->Rip);
        b.str(" rsp=");
        b.hex64(ctx->Rsp);
        b.str(" rbp=");
        b.hex64(ctx->Rbp);
        b.put('\n');
#elif defined(_M_ARM64)
        b.str("regs: pc=");
        b.hex64(ctx->Pc);
        b.str(" sp=");
        b.hex64(ctx->Sp);
        b.str(" lr=");
        b.hex64(ctx->Lr);
        b.put('\n');
#elif defined(_M_IX86)
        b.str("regs: eip=");
        b.hex32(ctx->Eip);
        b.str(" esp=");
        b.hex32(ctx->Esp);
        b.str(" ebp=");
        b.hex32(ctx->Ebp);
        b.put('\n');
#endif
    }

    if (faultAddr != 0) {
        b.str("fault_module:");
        append_win_module_offset(b, faultAddr);
        b.put('\n');
    }

    const bool stackOverflow =
        ep && ep->ExceptionRecord &&
        ep->ExceptionRecord->ExceptionCode == EXCEPTION_STACK_OVERFLOW;
    append_win_backtrace(b, 0, stackOverflow ? 16u : 48u);
    append_breadcrumbs(b);
    write_win_report(b.data, b.len);
    // MiniDumpWriteDump on an exhausted stack can re-fault inside dbghelp; text report is already flushed.
    if (!stackOverflow) write_win_minidump(ep);
    end_crash_report();

    if (g_prevFilter) return g_prevFilter(ep);
    return EXCEPTION_EXECUTE_HANDLER;
}

void win_abort_handler(int sig) {
    if (!begin_crash_report()) {
        _set_abort_behavior(0, _WRITE_ABORT_MSG);
        std::signal(sig, SIG_DFL);
        std::raise(sig);
        return;
    }

    SafeBuf b{g_reportBuf, sizeof g_reportBuf, 0};
    write_common_header(b);
    append_win_time(b);
    b.str("signal: SIGABRT (");
    b.i64(sig);
    b.str(")\n");
    append_win_backtrace(b, 1);
    append_breadcrumbs(b);
    write_win_report(b.data, b.len);
    write_win_minidump(nullptr);
    end_crash_report();

    _set_abort_behavior(0, _WRITE_ABORT_MSG);
    std::signal(sig, SIG_DFL);
    std::raise(sig);
}

#else

const char* posix_signal_name(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGABRT: return "SIGABRT";
    case SIGFPE:  return "SIGFPE";
    case SIGILL:  return "SIGILL";
    case SIGBUS:  return "SIGBUS";
    default:      return "UNKNOWN_SIGNAL";
    }
}

void write_all_fd(int fd, const char* buf, std::size_t len) {
    std::size_t off = 0;
    while (off < len) {
        const ssize_t n = ::write(fd, buf + off, len - off);
        if (n > 0) {
            off += static_cast<std::size_t>(n);
        } else if (n < 0 && errno == EINTR) {
            continue;
        } else {
            break;
        }
    }
}

void append_posix_time(SafeBuf& b) {
    struct timespec ts{};
    if (clock_gettime(CLOCK_REALTIME, &ts) == 0) {
        b.str("epoch_sec: ");
        b.i64(static_cast<std::int64_t>(ts.tv_sec));
        b.put('\n');
    }
}

void write_posix_report(const char* buf, std::size_t len,
                        void* const* frames, int nFrames, int skipFrames) {
    const CrashPathSlot& slot =
        g_pathSlots[g_activePathSlot.load(std::memory_order_acquire)];
    const char* path = (slot.utf8[0] != '\0') ? slot.utf8 : kDefaultCrashPath;
    int fd = ::open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        const char* fb = (slot.fallbackUtf8[0] != '\0')
                             ? slot.fallbackUtf8
                             : "/tmp/gigahrush2_crash.log";
        fd = ::open(fb, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    }
    if (fd >= 0) {
        write_all_fd(fd, buf, len);
#if defined(__APPLE__) || defined(__linux__)
        if (frames && nFrames > skipFrames) {
            static constexpr char kSymHdr[] = "--- symbols ---\n";
            write_all_fd(fd, kSymHdr, sizeof(kSymHdr) - 1);
            backtrace_symbols_fd(frames + skipFrames, nFrames - skipFrames, fd);
        }
#endif
        ::close(fd);
    }

    write_all_fd(STDERR_FILENO, buf, len);
#if defined(__APPLE__) || defined(__linux__)
    if (frames && nFrames > skipFrames) {
        backtrace_symbols_fd(frames + skipFrames, nFrames - skipFrames, STDERR_FILENO);
    }
#endif
}

void posix_signal_handler(int sig, siginfo_t* info, void* /*uctx*/) {
    if (begin_crash_report()) {
        SafeBuf b{g_reportBuf, sizeof g_reportBuf, 0};
        write_common_header(b);
        append_posix_time(b);

        b.str("signal: ");
        b.str(posix_signal_name(sig));
        b.str(" (");
        b.i64(sig);
        b.str(")\n");
        if (info) {
            b.str("si_code: ");
            b.i64(info->si_code);
            b.str(" si_addr: ");
            b.hex64(static_cast<std::uint64_t>(
                reinterpret_cast<std::uintptr_t>(info->si_addr)));
            b.put('\n');
        }

#if defined(__APPLE__) || defined(__linux__)
        void* frames[48]{};
        const int nFrames = backtrace(
            frames, static_cast<int>(sizeof frames / sizeof frames[0]));
        b.str("stack_frames: ");
        b.i64(nFrames);
        b.put('\n');
        for (int i = 0; i < nFrames; ++i) {
            const std::uintptr_t addr =
                reinterpret_cast<std::uintptr_t>(frames[i]);
            b.str("  #");
            b.dec2(static_cast<std::uint32_t>(i));
            b.put(' ');
            b.hex64(static_cast<std::uint64_t>(addr));
            b.put('\n');
        }
        append_breadcrumbs(b);
        write_posix_report(b.data, b.len, frames, nFrames, 0);
#else
        append_breadcrumbs(b);
        write_posix_report(b.data, b.len, nullptr, 0, 0);
#endif
        end_crash_report();
    }

    struct sigaction dfl{};
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    sigaction(sig, &dfl, nullptr);
    sigset_t unblk;
    sigemptyset(&unblk);
    sigaddset(&unblk, sig);
    pthread_sigmask(SIG_UNBLOCK, &unblk, nullptr);
    raise(sig);
}

#endif

void write_reason_report(const char* kind, const char* reason, int skipFrames) {
    SafeBuf b{g_reportBuf, sizeof g_reportBuf, 0};
    write_common_header(b);
#ifdef _WIN32
    append_win_time(b);
#else
    append_posix_time(b);
#endif
    b.str(kind ? kind : "fatal: ");
    b.str(reason ? reason : "unknown");
    b.put('\n');
#ifdef _WIN32
    append_win_backtrace(b, static_cast<ULONG>(skipFrames));
    append_breadcrumbs(b);
    write_win_report(b.data, b.len);
    write_win_minidump(nullptr);
#else
#if defined(__APPLE__) || defined(__linux__)
    void* frames[48]{};
    const int nFrames = backtrace(
        frames, static_cast<int>(sizeof frames / sizeof frames[0]));
    b.str("stack_frames: ");
    b.i64(nFrames > skipFrames ? nFrames - skipFrames : 0);
    b.put('\n');
    for (int i = skipFrames; i < nFrames; ++i) {
        const std::uintptr_t addr = reinterpret_cast<std::uintptr_t>(frames[i]);
        b.str("  #");
        b.dec2(static_cast<std::uint32_t>(i - skipFrames));
        b.put(' ');
        b.hex64(static_cast<std::uint64_t>(addr));
        b.put('\n');
    }
    append_breadcrumbs(b);
    write_posix_report(b.data, b.len, frames, nFrames, skipFrames);
#else
    append_breadcrumbs(b);
    write_posix_report(b.data, b.len, nullptr, 0, skipFrames);
#endif
#endif
}

[[noreturn]] void crash_terminate_handler() {
    if (begin_crash_report()) {
        write_reason_report("terminate: ", "std::terminate (unhandled exception)", 1);
        end_crash_report();
    }
#ifdef _WIN32
    _set_abort_behavior(0, _WRITE_ABORT_MSG);
#endif
    std::signal(SIGABRT, SIG_DFL);
    std::abort();
}

}

void crash_log_install(const char* crashLogPathUtf8,
                       const CrashBuildInfo& build) {
    copy_cstr_bounded(g_buildVersion, sizeof g_buildVersion,
                      build.version ? build.version : "gigahrush2");
    copy_cstr_bounded(g_buildKind, sizeof g_buildKind,
                      build.buildKind ? build.buildKind : "unknown");
    copy_cstr_bounded(g_buildDate, sizeof g_buildDate,
                      build.buildDate ? build.buildDate : "?");
    copy_cstr_bounded(g_buildTime, sizeof g_buildTime,
                      build.buildTime ? build.buildTime : "?");
    store_crash_path(crashLogPathUtf8);

    if (g_installed.exchange(true, std::memory_order_acq_rel)) return;
    g_installTimeMs.store(monotonic_ms_safe(), std::memory_order_relaxed);
    g_crumbSeq.store(0u, std::memory_order_relaxed);
    for (CrashCrumb& c : g_crumbs) c.state.store(0u, std::memory_order_relaxed);
    g_inCrash.store(0, std::memory_order_release);
    g_crashTid.store(0, std::memory_order_release);
    g_crashDone.store(false, std::memory_order_release);
    g_prevTerminate = std::set_terminate(&crash_terminate_handler);

#ifdef _WIN32
    if (!g_dbgHelp) {
        g_dbgHelp = LoadLibraryW(L"dbghelp.dll");
        if (g_dbgHelp) {
            g_miniDumpWriteDump = reinterpret_cast<MiniDumpWriteDumpFn>(
                reinterpret_cast<void*>(
                    GetProcAddress(g_dbgHelp, "MiniDumpWriteDump")));
        }
    }
    if (!g_getProcMemInfo) {
        HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
        if (k32) {
            g_getProcMemInfo = reinterpret_cast<GetProcMemInfoFn>(
                reinterpret_cast<void*>(
                    GetProcAddress(k32, "K32GetProcessMemoryInfo")));
        }
        if (!g_getProcMemInfo && !g_psapi) {
            g_psapi = LoadLibraryW(L"psapi.dll");
            if (g_psapi) {
                g_getProcMemInfo = reinterpret_cast<GetProcMemInfoFn>(
                    reinterpret_cast<void*>(
                        GetProcAddress(g_psapi, "GetProcessMemoryInfo")));
            }
        }
    }
    ULONG guarantee = 32768;
    SetThreadStackGuarantee(&guarantee);
    g_prevFilter = SetUnhandledExceptionFilter(&win_exception_filter);
    g_prevAbrt = std::signal(SIGABRT, &win_abort_handler);
#else
#if defined(_SC_PHYS_PAGES) && defined(_SC_PAGESIZE)
    {
        const long pages = sysconf(_SC_PHYS_PAGES);
        const long pageSz = sysconf(_SC_PAGESIZE);
        if (pages > 0 && pageSz > 0) {
            const std::uint64_t mib =
                (static_cast<std::uint64_t>(pages) *
                 static_cast<std::uint64_t>(pageSz)) /
                (1024ull * 1024ull);
            g_posixTotalRamMib.store(mib, std::memory_order_relaxed);
        }
    }
#endif
#if defined(__APPLE__) || defined(__linux__)
    // Pre-warm libgcc_s / unwinder on normal thread before any signal fault.
    void* warm[2]{};
    const int warmN = backtrace(warm, 2);
    (void)warmN;
#endif
    stack_t ss{};
    ss.ss_sp = g_altStack;
    ss.ss_size = kAltStackBytes;
    ss.ss_flags = 0;
    if (sigaltstack(&ss, &g_prevAltStack) == 0) {
        g_altStackInstalled = true;
    }

    struct sigaction sa{};
    sa.sa_sigaction = &posix_signal_handler;
    sigemptyset(&sa.sa_mask);
    for (const SavedSig& s : g_savedSigs) sigaddset(&sa.sa_mask, s.sig);
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    if (g_altStackInstalled) sa.sa_flags |= SA_ONSTACK;

    for (SavedSig& s : g_savedSigs) {
        if (sigaction(s.sig, &sa, &s.prev) == 0) s.active = true;
    }
#endif
}

void crash_log_set_path(const char* crashLogPathUtf8) {
    store_crash_path(crashLogPathUtf8);
}

void crash_log_set_context(int floorNumber,
                           std::uint64_t simTick,
                           int saveSlot,
                           const char* phaseLiteral) {
    g_ctxFloor.store(floorNumber, std::memory_order_relaxed);
    g_ctxTick.store(simTick, std::memory_order_relaxed);
    g_ctxSlot.store(saveSlot, std::memory_order_relaxed);
    g_ctxPhase.store(phaseLiteral ? phaseLiteral : "unknown",
                     std::memory_order_relaxed);
}

void crash_log_set_floor_seed(std::uint32_t floorSeed) {
    g_ctxFloorSeed.store(floorSeed, std::memory_order_relaxed);
}

void crash_log_set_gpu(const char* deviceName,
                       std::uint32_t driverVersion,
                       std::uint32_t apiVersion) {
    g_hasGpu.store(false, std::memory_order_release);
    copy_cstr_bounded(g_gpuName, sizeof g_gpuName,
                      deviceName ? deviceName : "unknown");
    g_gpuDriverVer = driverVersion;
    g_gpuApiVer = apiVersion;
    g_hasGpu.store(true, std::memory_order_release);
}

void crash_log_breadcrumb(const char* tag, const char* msg) {
    const std::uint32_t seq = g_crumbSeq.fetch_add(1u, std::memory_order_relaxed) & 0x3FFFFFFFu;
    CrashCrumb& c = g_crumbs[seq % kCrumbCap];
    c.state.store((seq << 1) | 1u, std::memory_order_release);
    c.tick = g_ctxTick.load(std::memory_order_relaxed);
    copy_cstr_bounded(c.tag, sizeof c.tag, tag ? tag : "");
    copy_cstr_bounded(c.msg, sizeof c.msg, msg ? msg : "");
    c.state.store((seq + 1u) << 1, std::memory_order_release);
}

void crash_log_write_fatal(const char* reason) {
    if (!begin_crash_report()) return;
    write_reason_report("fatal: ", reason, 1);
    end_crash_report();
    g_crashTid.store(0, std::memory_order_release);
    g_inCrash.store(0, std::memory_order_release);
}

const char* crash_log_path() {
    const CrashPathSlot& slot =
        g_pathSlots[g_activePathSlot.load(std::memory_order_acquire)];
    return (slot.utf8[0] != '\0') ? slot.utf8 : kDefaultCrashPath;
}

void crash_log_uninstall() {
    if (!g_installed.exchange(false, std::memory_order_acq_rel)) return;
    std::set_terminate(g_prevTerminate);
    g_prevTerminate = nullptr;
#ifdef _WIN32
    SetUnhandledExceptionFilter(g_prevFilter);
    g_prevFilter = nullptr;
    if (g_prevAbrt != SIG_ERR) {
        std::signal(SIGABRT, g_prevAbrt);
        g_prevAbrt = nullptr;
    }
    g_miniDumpWriteDump = nullptr;
    if (g_dbgHelp) {
        FreeLibrary(g_dbgHelp);
        g_dbgHelp = nullptr;
    }
    g_getProcMemInfo = nullptr;
    if (g_psapi) {
        FreeLibrary(g_psapi);
        g_psapi = nullptr;
    }
#else
    for (SavedSig& s : g_savedSigs) {
        if (s.active) {
            sigaction(s.sig, &s.prev, nullptr);
            s.active = false;
        }
    }
    if (g_altStackInstalled) {
        sigaltstack(&g_prevAltStack, nullptr);
        g_altStackInstalled = false;
    }
#endif
    g_crashTid.store(0, std::memory_order_release);
    g_crashDone.store(false, std::memory_order_release);
    g_inCrash.store(0, std::memory_order_release);
}

}
