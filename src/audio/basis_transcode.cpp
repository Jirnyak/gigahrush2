#include "audio/basis_transcode.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace giga::audio {

namespace {

// 1024 samples = 21.3 ms: the analysis window of the basis probes the owner judged by ear
constexpr int kWin = 1024;
constexpr int kHalfWin = kWin / 2;
constexpr int kBins = kWin / 2 + 1;
static_assert((kWin & (kWin - 1)) == 0 && kWin % kBasisHop == 0);
constexpr double kBinHz = static_cast<double>(kAudioSampleRate) / kWin;
// the Hann main lobe spans two bins each side; the third covers the interpolated offset
constexpr int kLobeBins = 3;
constexpr double kSineLoHz = 20.0;
constexpr double kSineHiHz = 20000.0;
// -100 dBFS: under the 16-bit floor, no slot is spent on dither
constexpr double kSineFloor = 1e-5;
constexpr double kTrackRel = 0.04;
constexpr double kTrackAbsHz = 25.0;
constexpr double kTwoPiD = 6.283185307179586476925;

struct Fft {
    double cosT[kWin / 2];
    double sinT[kWin / 2];
    std::uint16_t rev[kWin];

    Fft() {
        for (int k = 0; k < kWin / 2; ++k) {
            cosT[k] = std::cos(kTwoPiD * k / kWin);
            sinT[k] = -std::sin(kTwoPiD * k / kWin);
        }
        int bits = 0;
        while ((1 << bits) < kWin) ++bits;
        for (int i = 0; i < kWin; ++i) {
            int r = 0;
            for (int b = 0; b < bits; ++b) r |= ((i >> b) & 1) << (bits - 1 - b);
            rev[i] = static_cast<std::uint16_t>(r);
        }
    }

    void run(double* re, double* im) const {
        for (int i = 0; i < kWin; ++i) {
            const int j = rev[i];
            if (j > i) {
                std::swap(re[i], re[j]);
                std::swap(im[i], im[j]);
            }
        }
        for (int len = 2; len <= kWin; len <<= 1) {
            const int half = len >> 1;
            const int step = kWin / len;
            for (int s = 0; s < kWin; s += len) {
                for (int k = 0; k < half; ++k) {
                    const double wr = cosT[k * step];
                    const double wi = sinT[k * step];
                    const int a = s + k;
                    const int b = a + half;
                    const double tr = re[b] * wr - im[b] * wi;
                    const double ti = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - tr;
                    im[b] = im[a] - ti;
                    re[a] += tr;
                    im[a] += ti;
                }
            }
        }
    }
};

struct Peak {
    double freq;
    double amp;
    int bin;
};

double band_overlap(int bin, double lo, double hi) {
    const double a = std::max((bin - 0.5) * kBinHz, lo);
    const double b = std::min((bin + 0.5) * kBinHz, hi);
    return b > a ? (b - a) / kBinHz : 0.0;
}

}

BasisTranscodeStats basis_transcode(const float* pcm, std::size_t samples,
                                    std::vector<BasisFrame>& out) {
    BasisTranscodeStats stats;
    if (samples == 0 || !pcm) return stats;

    const Fft fft;
    double win[kWin];
    double winSq = 0.0;
    for (int n = 0; n < kWin; ++n) {
        win[n] = 0.5 - 0.5 * std::cos(kTwoPiD * n / kWin);
        winSq += win[n] * win[n];
    }
    const double ampScale = 2.0 / (0.5 * kWin);
    const double bandScale = 2.0 / (static_cast<double>(kWin) * winSq);

    const double ratio = std::pow(static_cast<double>(kBasisBandHiHz) / kBasisBandLoHz,
                                  1.0 / kBasisBands);
    double bandLo[kBasisBands];
    double bandHi[kBasisBands];
    int bandFirst[kBasisBands];
    int bandLast[kBasisBands];
    for (int b = 0; b < kBasisBands; ++b) {
        bandLo[b] = kBasisBandLoHz * std::pow(ratio, b);
        bandHi[b] = bandLo[b] * ratio;
        bandFirst[b] = std::max(0, static_cast<int>(std::floor(bandLo[b] / kBinHz - 0.5)));
        bandLast[b] = std::min(kBins - 1, static_cast<int>(std::ceil(bandHi[b] / kBinHz + 0.5)));
    }
    const int loBin = std::max(1, static_cast<int>(std::ceil(kSineLoHz / kBinHz)));
    const int hiBin = std::min(kBins - 2, static_cast<int>(std::floor(kSineHiHz / kBinHz)));

    const std::size_t lastFrame = (samples + kHalfWin - 1) / kBasisHop;
    const std::size_t frames = lastFrame + 2;
    const std::size_t base = out.size();
    out.resize(base + frames);

    double re[kWin];
    double im[kWin];
    double mag[kBins];
    double pw[kBins];
    Peak peaks[kBins];
    bool claimed[kBins];
    double trackFreq[kClipSlots]{};
    double trackAmp[kClipSlots]{};
    bool wasFree[kClipSlots];
    int order[kClipSlots];

    for (std::size_t k = 0; k < frames; ++k) {
        const std::ptrdiff_t start = static_cast<std::ptrdiff_t>(k * kBasisHop) - kHalfWin;
        for (int n = 0; n < kWin; ++n) {
            const std::ptrdiff_t idx = start + n;
            const double x = idx >= 0 && static_cast<std::size_t>(idx) < samples
                                 ? static_cast<double>(pcm[idx])
                                 : 0.0;
            re[n] = x * win[n];
            im[n] = 0.0;
        }
        fft.run(re, im);
        for (int b = 0; b < kBins; ++b) {
            pw[b] = re[b] * re[b] + im[b] * im[b];
            mag[b] = std::sqrt(pw[b]);
        }

        int np = 0;
        for (int b = loBin; b <= hiBin; ++b) {
            if (mag[b] > mag[b - 1] && mag[b] >= mag[b + 1])
                peaks[np++] = Peak{0.0, mag[b], b};
        }
        const auto louder = [](const Peak& a, const Peak& b) { return a.amp > b.amp; };
        const int keep = std::min(np, kBasisSines);
        std::partial_sort(peaks, peaks + keep, peaks + np, louder);
        np = 0;
        for (int i = 0; i < keep; ++i) {
            const int b = peaks[i].bin;
            const double la = std::log(mag[b - 1] + 1e-30);
            const double lb = std::log(mag[b] + 1e-30);
            const double lc = std::log(mag[b + 1] + 1e-30);
            const double den = la - 2.0 * lb + lc;
            const double p = std::fabs(den) > 1e-12 ? 0.5 * (la - lc) / den : 0.0;
            const double amp = std::exp(lb - 0.25 * (la - lc) * p) * ampScale;
            if (!(amp >= kSineFloor)) continue;
            peaks[np++] = Peak{(b + p) * kBinHz, amp, b};
        }
        std::fill(claimed, claimed + np, false);

        BasisFrame& f = out[base + k];
        int live = 0;
        for (int s = 0; s < kClipSlots; ++s) {
            wasFree[s] = !(trackAmp[s] > 0.0);
            f.freq[s] = static_cast<float>(trackFreq[s]);
            f.amp[s] = 0.0f;
            if (!wasFree[s]) order[live++] = s;
        }
        std::sort(order, order + live,
                  [&](int a, int b) { return trackAmp[a] > trackAmp[b]; });
        for (int i = 0; i < live; ++i) {
            const int s = order[i];
            const double tol = std::max(kTrackRel * trackFreq[s], kTrackAbsHz);
            int best = -1;
            double bestD = tol;
            for (int j = 0; j < np; ++j) {
                const double d = std::fabs(peaks[j].freq - trackFreq[s]);
                if (!claimed[j] && d < bestD) {
                    bestD = d;
                    best = j;
                }
            }
            if (best < 0) {
                trackAmp[s] = 0.0;
                continue;
            }
            claimed[best] = true;
            f.freq[s] = static_cast<float>(0.5 * (trackFreq[s] + peaks[best].freq));
            f.amp[s] = static_cast<float>(peaks[best].amp);
            trackFreq[s] = peaks[best].freq;
            trackAmp[s] = peaks[best].amp;
        }
        int slot = 0;
        for (int j = 0; j < np; ++j) {
            if (claimed[j]) continue;
            while (slot < kClipSlots && !wasFree[slot]) ++slot;
            if (slot == kClipSlots) {
                ++stats.droppedPeaks;
                continue;
            }
            claimed[j] = true;
            f.freq[slot] = static_cast<float>(peaks[j].freq);
            f.amp[slot] = static_cast<float>(peaks[j].amp);
            trackFreq[slot] = peaks[j].freq;
            trackAmp[slot] = peaks[j].amp;
            ++slot;
        }

        for (int j = 0; j < np; ++j) {
            if (!claimed[j]) continue;
            const int lo = std::max(0, peaks[j].bin - kLobeBins);
            const int hi = std::min(kBins - 1, peaks[j].bin + kLobeBins);
            for (int b = lo; b <= hi; ++b) pw[b] = 0.0;
        }
        for (int band = 0; band < kBasisBands; ++band) {
            double e = 0.0;
            for (int b = bandFirst[band]; b <= bandLast[band]; ++b)
                e += pw[b] * band_overlap(b, bandLo[band], bandHi[band]);
            f.band[band] = static_cast<float>(std::sqrt(e * bandScale));
        }
    }
    stats.frames = static_cast<std::uint32_t>(frames);
    return stats;
}

} // namespace giga::audio
