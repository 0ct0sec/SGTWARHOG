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
}
