#pragma once

#include <cstdint>

namespace giga::app {

struct CpuidAvx2Report {
    bool isX86 = false;
    bool hasLeaf7 = false;
    bool hasXsave = false;
    bool hasOsXsave = false;
    bool hasXcr0Avx = false;
    bool hasAvx = false;
    bool hasAvx2 = false;
    bool hasFma = false;
    bool hasBmi1 = false;
    bool hasBmi2 = false;
    bool supported = true;
};

CpuidAvx2Report cpuid_probe_avx2() noexcept;
void cpuid_require_avx2() noexcept;

}
