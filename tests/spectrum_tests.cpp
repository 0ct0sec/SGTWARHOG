#include "warhog/spectrum.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <complex>
#include <cstdint>

using namespace warhog::spectrum;

namespace {
constexpr double Tau = 6.2831853071795864769;
constexpr unsigned Rate = 20000000;

uint32_t pack(int i, int q, unsigned gain = 37) {
    assert(i >= -512 && i <= 511 && q >= -512 && q <= 511 && gain <= 255);
    // Nonzero high status bits must never enter the gain or either sample.
    return (i & 1023u) | ((q & 1023u) << 10) | (gain << 20) | 0xf0000000u;
}

void near(float actual, double expected, double tolerance) {
    assert(std::abs(actual - expected) <= tolerance);
}

void tones(Processor &dsp) {
    std::array<uint32_t, 1024> words{};
    for (unsigned n : {256u, 512u, 1024u}) {
        for (double tone : {-63.0, 37.0, -41.29, 47.40}) {
            for (unsigned i = 0; i < n; ++i) {
                const auto sample = std::polar(256.0, Tau * tone * i / n);
                words[i] = pack(75 + std::lround(sample.real()), -11 + std::lround(sample.imag()));
            }
            Frame out{};
            assert(dsp.process(words.data(), n, Rate, out));
            assert(out.hasPeak && !out.clipped && out.gainIndex == 37 && !out.gainChanged);
            near(out.binHz, double(Rate) / n, 0.01);
            near(out.rbwHz, 1.5 * Rate / n, 0.01);
            near(out.peakOffsetHz / out.binHz, tone, 0.025);
            // The readout is the measured strongest bin, including Hann scalloping.
            near(out.peakDbfs, -6.0206, tone == std::round(tone) ? 0.02 : 1.0);
            const int peakBin = static_cast<int>(std::round(tone)) + n / 2;
            near(out.dbfs[peakBin * Columns / n], out.peakDbfs, 0.51);
            assert(out.binInColumn[peakBin * Columns / n] == peakBin % (n / Columns));
            assert(out.dbfs[(n - peakBin) * Columns / n] < -55);
        }
    }
}

template<unsigned n>
void compareReferenceDft(Processor &dsp) {
    // Compare every displayed column against a double-precision direct DFT of
    // quantized broadband input, including the bins folded into each pixel.
    std::array<std::complex<double>, n> samples;
    std::array<uint32_t, n> words;
    uint32_t random = 0x45535043;
    auto noise = [&]() {
        random = random * 1664525u + 1013904223u;
        return static_cast<int>(random >> 25) - 64;
    };
    std::complex<double> mean{};
    for (unsigned i = 0; i < n; ++i) {
        const int inPhase = noise() + 41, quadrature = noise() - 16;
        samples[i] = {double(inPhase), double(quadrature)};
        mean += samples[i] / double(n);
        words[i] = pack(inPhase, quadrature);
    }
    for (unsigned i = 0; i < n; ++i)
        samples[i] = (samples[i] - mean) * (0.5 - 0.5 * std::cos(Tau * i / n));
    Frame out{};
    assert(dsp.process(words.data(), n, Rate, out));
    assert(out.hasPeak);
    if (n == 512)
        assert(out.peakCount == 0); // This seeded burst has a maximum, no lines.
    std::array<double, n> binPower;
    for (int col = 0; col < Columns; ++col) {
        const unsigned first = col * (n / Columns);
        for (unsigned j = 0; j < n / Columns; ++j) {
            const int bin = (col - Columns / 2) * int(n / Columns) + int(j);
            std::complex<double> sum{};
            for (unsigned t = 0; t < n; ++t)
                sum += samples[t] * std::polar(1.0, -Tau * bin * t / n);
            binPower[first + j] = std::norm(sum * (2.0 / (512.0 * n)));
        }
        const auto begin = binPower.begin() + first;
        const auto strongest = std::max_element(begin, begin + n / Columns);
        near(out.dbfs[col], 10.0 * std::log10(*strongest), 0.501);
        assert(out.binInColumn[col] == strongest - begin);
    }
    std::sort(binPower.begin(), binPower.end());
    near(out.medianDbfs, 10.0 * std::log10((binPower[n / 2 - 1] + binPower[n / 2]) / 2), .001);
}

void nyquistEdges(Processor &dsp) {
    std::array<uint32_t, 1024> words;
    for (unsigned n : {256u, 512u, 1024u}) {
        const double half = n / 2.0;
        for (double bin : {-half, -half + 0.25, half - 0.25, half - 1.0}) {
            for (unsigned i = 0; i < n; ++i) {
                const auto tone = std::polar(256.0, Tau * bin * i / n);
                words[i] = pack(std::lround(tone.real()), std::lround(tone.imag()));
            }
            Frame out{};
            assert(dsp.process(words.data(), n, Rate, out));
            near(out.peakOffsetHz / out.binHz, bin, 0.025);
            // A tone just below +Fs/2 peaks in native bin -Fs/2.
            const unsigned shiftedBin = (std::lround(bin) + n / 2) % n;
            const unsigned width = n / Columns;
            assert(out.binInColumn[shiftedBin / width] == shiftedBin % width);
            near(out.dbfs[shiftedBin / width], out.peakDbfs, 0.51);
        }
    }
}

void peakCandidates(Processor &dsp) {
    std::array<uint32_t, 1024> words;
    const std::array<double, 4> bins = {27.3, -66.17, 94.1, -109.0};
    const std::array<double, 4> amplitude = {192, 104, 60, 24};
    for (unsigned n : {256u, 512u, 1024u}) {
        for (unsigned tones : {2u, 4u}) {
            uint32_t seed = 123;
            auto dither = [&]() {
                seed = seed * 1664525u + 1013904223u;
                return static_cast<int>(seed >> 27) - 16;
            };
            for (unsigned i = 0; i < n; ++i) {
                std::complex<double> signal{double(dither()), double(dither())};
                for (unsigned j = 0; j < tones; ++j)
                    signal += std::polar(amplitude[j], Tau * bins[j] * i / n);
                words[i] = pack(std::lround(signal.real()), std::lround(signal.imag()));
            }
            Frame out{};
            assert(dsp.process(words.data(), n, Rate, out));
            assert(out.peakCount == std::min<unsigned>(tones, MaxPeaks));
            for (unsigned j = 0; j < out.peakCount; ++j) {
                near(out.peaks[j].offsetHz / out.binHz, bins[j], .06);
                near(out.peaks[j].dbfs, 20 * std::log10(amplitude[j] / 512.), 1.0);
            }
        }
    }
    // A close doublet straddling the Nyquist seam shares a marker. Two FFT
    // bins at this resolution also fall within the same display pixel.
    for (unsigned i = 0; i < words.size(); ++i) {
        const auto signal = std::polar(160.0, Tau * 511.0 * i / words.size()) +
                            std::polar(140.0, Tau * -511.0 * i / words.size());
        words[i] = pack(std::lround(signal.real()), std::lround(signal.imag()));
    }
    Frame out{};
    assert(dsp.process(words.data(), words.size(), Rate, out));
    unsigned seamPeaks = 0;
    for (unsigned j = 0; j < out.peakCount; ++j)
        seamPeaks += std::abs(out.peaks[j].offsetHz / out.binHz) > 505;
    assert(seamPeaks == 1);
}

void silenceClippingAndErrors(Processor &dsp) {
    std::array<uint32_t, 1024> words{};
    Frame out{};
    for (uint32_t constant : {pack(0, 0), pack(23, -502), pack(-512, 511)}) {
        words.fill(constant);
        assert(dsp.process(words.data(), words.size(), 40000000, out));
        assert(!out.hasPeak && out.peakDbfs == FloorDbfs && out.peakOffsetHz == 0 && out.peakCount == 0);
        assert(out.medianDbfs == FloorDbfs);
        assert(std::all_of(out.dbfs, out.dbfs + Columns, [](int db) { return db == FloorDbfs; }));
        assert(std::all_of(out.binInColumn, out.binInColumn + Columns, [](int i) { return i == 0; }));
        assert(out.clipped == (constant == pack(-512, 511)));
    }
    for (uint32_t rail : {pack(-512, 0), pack(511, 0), pack(0, -512), pack(0, 511)}) {
        words.fill(pack(0, 0));
        words[101] = rail;
        words[128] = pack(0, 0, 182);
        assert(dsp.process(words.data(), 256, Rate, out));
        assert(out.clipped && out.hasPeak && out.gainChanged && out.gainIndex == 182);
        assert(out.peakCount == 0); // Broadband impulse has near-flat power.
    }
    Frame sentinel = out;
    assert(!dsp.process(nullptr, 256, Rate, out));
    assert(!dsp.process(words.data(), 256, 0, out));
    for (unsigned n : {0u, 64u, 128u, 255u, 384u, 768u, 1023u, 1025u, 2048u})
        assert(!dsp.process(words.data(), n, Rate, out));
    assert(std::equal(sentinel.dbfs, sentinel.dbfs + Columns, out.dbfs));
    assert(std::equal(sentinel.binInColumn, sentinel.binInColumn + Columns, out.binInColumn));
    assert(out.medianDbfs == sentinel.medianDbfs);
    assert(out.gainIndex == sentinel.gainIndex && out.peakDbfs == sentinel.peakDbfs);
}

void sweepCoverage() {
    Sweep::Dwell constant;
    constant.fill(1.0e-8f);
    Sweep sweep;
    for (bool high : {false, true}) {
        sweep.reset(high);
        assert(sweep.lowMHz() == (high ? 5150 : 2400) && sweep.highMHz() == (high ? 5895 : 2483));
        assert(sweep.dwellCount() == (high ? 124 : 14));
        assert(sweep.centerMHz() == sweep.lowMHz() + 5 && sweep.passes() == 0);
        assert(sweep.visiblePass() == 1 && sweep.attemptedDwells() == 0 && sweep.scanFrontColumn() == -1);
        assert(sweep.peakNear(0) == -1 && sweep.peakNear(-1) == -1 && sweep.peakNear(Columns) == -1);
        int previous = 0;
        for (int i = 0; i < sweep.dwellCount(); ++i) {
            assert(sweep.dwellIndex() == i);
            const int center = sweep.centerMHz();
            assert(!i || (center > previous && center - previous <= 6));
            previous = center;
            sweep.advance(&constant);
            assert(sweep.visiblePass() == 1 && sweep.attemptedDwells() == i + 1);
            const int front = sweep.scanFrontColumn();
            assert(front >= 0 && front < Columns && sweep.column(front).frequencyKHz);
            if (front < Columns - 1)
                assert(!sweep.column(front + 1).frequencyKHz);
            if (i == 0)
                assert(sweep.column(0).frequencyKHz && !sweep.column(Columns - 1).frequencyKHz);
        }
        assert(previous == sweep.highMHz() - 5);
        assert(sweep.passes() == 1 && sweep.dwellIndex() == 0 && !sweep.missedDwells());
        const int widthKHz = (sweep.highMHz() - sweep.lowMHz()) * 1000;
        for (int col = 0; col < Columns; ++col) {
            const auto &sample = sweep.column(col);
            const int offsetKHz = sample.frequencyKHz - sweep.lowMHz() * 1000;
            assert(offsetKHz >= 0 && offsetKHz <= widthKHz);
            const double columnKHz = double(widthKHz) / Columns;
            // The index uses the exact bin frequency; the reported kHz is rounded.
            assert(offsetKHz >= col * columnKHz - 0.5 && offsetKHz <= (col + 1) * columnKHz + 0.5);
            assert(sample.dbfs == -80 && sweep.peakNear(col) == -1);
        }

        // A miss clears the reached frequencies and leaves the rest of the trace in place.
        sweep.advance(nullptr);
        assert(sweep.visiblePass() == 2 && sweep.attemptedDwells() == 1 && sweep.missedDwells() == 1);
        assert(sweep.scanFrontColumn() == (high ? 3 : 34));
        assert(sweep.strongestColumn() == sweep.scanFrontColumn() + 1); // Equal power picks the lower column.
        for (int col = 0; col < Columns; ++col)
            assert(bool(sweep.column(col).frequencyKHz) == (col > sweep.scanFrontColumn()));
        while (sweep.passes() == 1)
            sweep.advance(&constant);
        assert(sweep.visiblePass() == 2 && sweep.attemptedDwells() == sweep.dwellCount());
        assert(sweep.scanFrontColumn() == Columns - 1);
        assert(!sweep.column(0).frequencyKHz && sweep.peakNear(0) == -1);
        assert(sweep.column(Columns - 1).frequencyKHz && sweep.missedDwells() == 1);
        while (sweep.passes() == 2)
            sweep.advance(nullptr);
        assert(sweep.visiblePass() == 3 && sweep.scanFrontColumn() == Columns - 1);
        assert(sweep.missedDwells() == sweep.dwellCount() && sweep.strongestColumn() == -1);
        for (int col = 0; col < Columns; ++col)
            assert(!sweep.column(col).frequencyKHz);
    }
}

void rollingSweepPeaks() {
    Sweep sweep;
    Sweep::Dwell dwell{};
    dwell[32] = 0.5f; // First tuning, 2406.250 MHz.
    sweep.advance(&dwell);
    while (sweep.dwellIndex() + 1 < sweep.dwellCount())
        sweep.advance(nullptr);
    dwell[32] = 0.130f; // Last tuning, 2479.250 MHz.
    sweep.advance(&dwell);
    constexpr int low = 19, high = 244;
    assert(sweep.strongestColumn() == low && sweep.column(high).frequencyKHz == 2479250);

    // The refreshed low peak falls to the same rounded level as the retained high peak.
    dwell[32] = 0.125f;
    dwell[128] = 0.120f;
    sweep.advance(&dwell);
    assert(sweep.column(low).dbfs == -9 && sweep.column(high).dbfs == -9);
    assert(sweep.peakNear(low) == low && sweep.peakNear(high) == high && sweep.strongestColumn() == high);
    dwell.fill(0.f);
    sweep.advance(&dwell);
    assert(sweep.column(30).frequencyKHz == 2410000 && sweep.column(30).dbfs == -9); // Current-pass overlap.

    // The high peak stays tappable right up to the dwell that replaces it with a gap.
    while (sweep.scanFrontColumn() < high) {
        assert(sweep.strongestColumn() == high && sweep.peakNear(high) == high);
        sweep.advance(nullptr);
    }
    assert(!sweep.column(high).frequencyKHz && sweep.peakNear(high) == -1 && sweep.strongestColumn() == low);
    sweep.reset(true);
    assert(sweep.scanFrontColumn() == -1 && sweep.strongestColumn() == -1 && !sweep.column(low).frequencyKHz);
}

void sweptTones(Processor &dsp) {
    Sweep sweep;
    Sweep::Dwell dwell{};
    std::array<uint32_t, Sweep::FftSize> words;
    for (bool high : {false, true}) {
        sweep.reset(high);
        const int lowKHz = 1000 * sweep.lowMHz(), highKHz = 1000 * sweep.highMHz();
        for (int toneKHz : {lowKHz, lowKHz + 5000, (lowKHz + highKHz) / 2 + 250, highKHz}) {
            sweep.reset(high);
            while (!sweep.passes()) {
                const int offsetKHz = toneKHz - sweep.centerMHz() * 1000;
                for (unsigned t = 0; t < words.size(); ++t) {
                    // A stronger receiver spur near the FFT edge must never enter the stitched view.
                    auto signal = std::polar(260.0, Tau * 8750 * t / 20000);
                    if (std::abs(offsetKHz) < 10000)
                        signal += std::polar(160.0, Tau * offsetKHz * t / 20000);
                    words[t] = pack(std::lround(signal.real()), std::lround(signal.imag()));
                }
                assert(dsp.processSweep(words.data(), words.size(), dwell));
                sweep.advance(&dwell);
            }
            int peak = 0;
            for (int col = 1; col < Columns; ++col)
                if (sweep.column(col).dbfs > sweep.column(peak).dbfs)
                    peak = col;
            const auto &sample = sweep.column(peak);
            assert(std::abs(sample.frequencyKHz - toneKHz) <= 20); // Half a native bin.
            assert(sample.dbfs >= -12 && sample.dbfs <= -10);
            assert(sweep.peakNear(peak) == peak);
            assert(sweep.peakNear(peak == Columns - 1 ? peak - 1 : peak + 1) == peak);
        }
    }
}

void nearbySweepPeaks() {
    Sweep sweep;
    Sweep::Dwell dwell;
    dwell.fill(1.0e-10f);
    // At 2405 MHz, these native bins land in panorama columns 19, 23, 24.
    dwell[32] = 0.00316f;
    dwell[64] = dwell[72] = 0.0631f;
    sweep.advance(&dwell);
    assert(sweep.peakNear(19) == 19); // A weaker peak under the finger stays selected.
    assert(sweep.peakNear(20) == 19);
    assert(sweep.peakNear(21) == 23); // Equal distance chooses the stronger peak.
    assert(sweep.peakNear(24) == 24); // Keep the touched bin on a rounded plateau.
    assert(sweep.peakNear(30) == -1); // Outside the snap radius.
    assert(sweep.peakNear(35) == -1); // No samples from the next dwell yet.
}

void sweepBinBoundaries(Processor &dsp) {
    Sweep sweep;
    Sweep::Dwell dwell{};
    std::array<uint32_t, Sweep::FftSize> words;
    auto tone = [&](int bin) {
        for (unsigned t = 0; t < words.size(); ++t) {
            const auto sample = std::polar(256.0, Tau * bin * t / words.size());
            words[t] = pack(std::lround(sample.real()), std::lround(sample.imag()));
        }
        assert(dsp.processSweep(words.data(), words.size(), dwell));
    };
    // A trace pixel groups bins 46 and 47, but they straddle two panorama columns.
    // Hann windowing puts half the tone amplitude in the immediate neighbour.
    tone(47);
    sweep.advance(&dwell);
    assert(sweep.column(20).frequencyKHz == 2406797 && sweep.column(20).dbfs == -12);
    assert(sweep.column(21).frequencyKHz == 2406836 && sweep.column(21).dbfs == -6);

    for (bool high : {false, true}) {
        sweep.reset(high);
        while (sweep.dwellIndex() + 1 < sweep.dwellCount())
            sweep.advance(nullptr);
        // The stronger bin immediately outside the upper band edge shares its
        // trace pixel with the valid edge bin. Only the edge bin enters the panorama.
        tone(129);
        sweep.advance(&dwell);
        assert(sweep.column(Columns - 1).frequencyKHz == sweep.highMHz() * 1000);
        assert(sweep.column(Columns - 1).dbfs == -12);
    }

    sweep.reset(false);
    dwell.fill(0.f);
    dwell[32] = 0.120f;
    dwell[33] = 0.125f; // Both display -9 dBFS. Keep the stronger bin's frequency.
    dwell[64] = 0.130f; // Another panorama column also displays -9 dBFS and wins overall.
    sweep.advance(&dwell);
    assert(sweep.column(19).frequencyKHz == 2406289 && sweep.column(19).dbfs == -9);
    assert(sweep.strongestColumn() == 23 && sweep.column(23).dbfs == -9);
    while (!sweep.passes())
        sweep.advance(nullptr);
    assert(sweep.strongestColumn() == 23);
    dwell[32] = 1.f;
    sweep.advance(&dwell);
    assert(sweep.strongestColumn() == 19 && sweep.peakNear(19) == 19);
    while (sweep.passes() == 1)
        sweep.advance(nullptr);
    assert(sweep.strongestColumn() == 19 && sweep.column(19).dbfs == 0);
    const auto saved = dwell;
    assert(!dsp.processSweep(nullptr, words.size(), dwell));
    assert(!dsp.processSweep(words.data(), 256, dwell) && saved == dwell);
}
} // namespace

int main() {
    Processor dsp;
    tones(dsp);
    compareReferenceDft<256>(dsp);
    compareReferenceDft<512>(dsp);
    compareReferenceDft<1024>(dsp);
    nyquistEdges(dsp);
    peakCandidates(dsp);
    silenceClippingAndErrors(dsp);
    sweepCoverage();
    rollingSweepPeaks();
    sweptTones(dsp);
    nearbySweepPeaks();
    sweepBinBoundaries(dsp);
}
