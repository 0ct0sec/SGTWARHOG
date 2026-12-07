#include "warhog/spectrum.hpp"

#include <algorithm>
#include <cmath>

namespace warhog::spectrum {
namespace {
constexpr float Tau = 6.2831853071795864769f;
constexpr float FullScale = 512.0f;
constexpr int SweepEndInsetMHz = 5;
constexpr int SweepMaxStepMHz = 6;
constexpr int SweepHalfWidthKHz = 6250;

int signed10(uint32_t value) {
    return static_cast<int>((value & 1023u) ^ 512u) - 512;
}

float dbfs(float power) {
    return 10.0f * std::log10(std::max(power, 1.0e-12f));
}

Peak measurePeak(const float *power, unsigned count, unsigned peak, float binHz) {
    const float level = dbfs(power[peak]);
    const float left = dbfs(power[(peak + count - 1) % count]);
    const float right = dbfs(power[(peak + 1) % count]);
    const float curvature = left + right - 2.0f * level;
    float bin = static_cast<float>(peak);
    // Three-point log-power interpolation for an isolated spectral maximum.
    if (curvature < -0.001f)
        bin += std::clamp(0.5f * (left - right) / curvature, -0.5f, 0.5f);
    if (bin >= count / 2.0f)
        bin -= count;
    return {bin * binHz, level};
}
} // namespace

void Sweep::reset(bool highBand) {
    highBand_ = highBand;
    dwell_ = 0;
    passes_ = 0;
    std::fill_n(columns_, Columns, SweepColumn{});
    misses_ = 0;
    scanFront_ = -1;
}

int Sweep::dwellCount() const {
    const int distance = highMHz() - lowMHz() - 2 * SweepEndInsetMHz;
    return 1 + (distance + SweepMaxStepMHz - 1) / SweepMaxStepMHz;
}

int Sweep::centerMHz() const {
    const int distance = highMHz() - lowMHz() - 2 * SweepEndInsetMHz;
    const int intervals = dwellCount() - 1;
    return lowMHz() + SweepEndInsetMHz + (dwell_ * distance + intervals / 2) / intervals;
}

void Sweep::advance(const Dwell *dwell) {
    if (completedPassVisible()) {
        misses_ = 0;
        scanFront_ = -1;
    }

    constexpr int limit = SweepHalfWidthKHz * FftSize / (RateMHz * 1000);
    // Keep frequencies in units of 1/FftSize MHz through masking and binning.
    const int center = (centerMHz() - lowMHz()) * FftSize;
    const int width = (highMHz() - lowMHz()) * FftSize;
    const auto columnAt = [width](int offset) { return std::min(Columns - 1, offset * Columns / width); };
    const int nextFront = columnAt(center + limit * RateMHz);
    // Retire old measurements as their columns come into range, even on a miss.
    // The overlap behind the front already contains this pass's maxima.
    std::fill(columns_ + (scanFront_ + 1), columns_ + (nextFront + 1), SweepColumn{});
    scanFront_ = nextFront;
    if (dwell) {
        const int lowKHz = lowMHz() * 1000;
        for (int bin = -limit; bin <= limit; ++bin) {
            const int offset = center + bin * RateMHz;
            if (std::abs(bin) <= 1 || offset < 0 || offset > width)
                continue;
            const int dest = columnAt(offset);
            const float power = (*dwell)[bin < 0 ? bin + FftSize : bin];
            auto &sample = columns_[dest];
            // Empty columns always accept their first bin, including digital silence.
            if (!sample.frequencyKHz || power > strongest_[dest]) {
                strongest_[dest] = power;
                sample.frequencyKHz = lowKHz + (offset * 1000 + FftSize / 2) / FftSize;
                sample.dbfs = static_cast<int8_t>(std::lround(dbfs(power)));
            }
        }
    } else {
        ++misses_;
    }

    if (++dwell_ == dwellCount()) {
        dwell_ = 0;
        ++passes_;
    }
}

int Sweep::strongestColumn() const {
    int peak = -1;
    for (int i = 0; i < Columns; ++i) {
        if (columns_[i].dbfs > FloorDbfs && (peak < 0 || strongest_[i] > strongest_[peak]))
            peak = i;
    }
    return peak;
}

int Sweep::peakNear(int tapped) const {
    if (tapped < 0 || tapped >= Columns || !column(tapped).frequencyKHz)
        return -1;
    constexpr int radius = 5;
    int lo = tapped, hi = tapped;
    while (lo > std::max(0, tapped - radius) && column(lo - 1).frequencyKHz)
        --lo;
    while (hi < std::min(Columns - 1, tapped + radius) && column(hi + 1).frequencyKHz)
        ++hi;

    int best = -1;
    for (int start = lo; start <= hi;) {
        // Rounded levels can form a flat-topped peak. Check both flanks of
        // the entire plateau, even when one falls outside the tap radius.
        const int level = column(start).dbfs;
        int left = start, right = start;
        while (left > 0 && column(left - 1).frequencyKHz && column(left - 1).dbfs == level)
            --left;
        while (right + 1 < Columns && column(right + 1).frequencyKHz && column(right + 1).dbfs == level)
            ++right;
        const bool haveLeft = left > 0 && column(left - 1).frequencyKHz;
        const bool haveRight = right + 1 < Columns && column(right + 1).frequencyKHz;
        const bool isPeak = level > FloorDbfs && (haveLeft || haveRight) &&
                            (!haveLeft || column(left - 1).dbfs < level) &&
                            (!haveRight || column(right + 1).dbfs < level);
        if (isPeak) {
            const int candidate = std::clamp(tapped, left, right);
            const int distance = std::abs(candidate - tapped);
            if (best < 0 || distance < std::abs(best - tapped) ||
                (distance == std::abs(best - tapped) && level > column(best).dbfs))
                best = candidate;
        }
        start = right + 1;
    }
    return best;
}

float Processor::cosine(unsigned phase) const {
    phase %= MaxSamples;
    if (phase > MaxSamples / 2)
        phase = MaxSamples - phase;
    if (phase > MaxSamples / 4)
        return -cosineQuarter_[MaxSamples / 2 - phase];
    return cosineQuarter_[phase];
}

void Processor::fft(unsigned count) {
    // Bit reversal, followed by radix-2 butterflies of increasing length.
    for (unsigned i = 1, j = 0; i < count; ++i) {
        unsigned bit = count >> 1;
        while (j & bit) {
            j ^= bit;
            bit >>= 1;
        }
        j ^= bit;
        if (i < j) {
            std::swap(real_[i], real_[j]);
            std::swap(imag_[i], imag_[j]);
        }
    }
    for (unsigned length = 2; length <= count; length *= 2) {
        const unsigned half = length / 2;
        const unsigned step = MaxSamples / length;
        for (unsigned j = 0; j < half; ++j) {
            const float wr = cosine(j * step);
            const float wi = cosine(j * step + MaxSamples / 4); // -sin(theta)
            for (unsigned a = j; a < count; a += length) {
                const unsigned b = a + half;
                const float tr = wr * real_[b] - wi * imag_[b];
                const float ti = wr * imag_[b] + wi * real_[b];
                real_[b] = real_[a] - tr;
                imag_[b] = imag_[a] - ti;
                real_[a] += tr;
                imag_[a] += ti;
            }
        }
    }
}

void Processor::findPeaks(unsigned count, Frame &out) {
    out.peakCount = 0;
    if (!out.hasPeak) {
        out.medianDbfs = FloorDbfs;
        return;
    }

    // Use the retired FFT imaginary workspace for the median and candidate list.
    std::copy_n(real_, count, imag_);
    float *middle = imag_ + count / 2;
    std::nth_element(imag_, middle, imag_ + count);
    const float lower = *std::max_element(imag_, middle);
    const float upper = *middle;
    out.medianDbfs = dbfs(0.5f * (lower + upper));
    const float threshold = std::max(1.0e-12f, 24.0f * upper);
    const unsigned mask = count - 1;
    for (unsigned k = 0; k < count; ++k) {
        const float p = real_[k];
        imag_[k] = 0;
        if (p <= threshold || p < real_[(k - 1) & mask] || p <= real_[(k + 1) & mask])
            continue;
        // Reference two flanks in linear power, omitting the main lobe. This
        // keeps a bright broadband plateau from qualifying on level alone.
        float reference = 0;
        for (unsigned d = 4; d <= 12; ++d)
            reference += real_[(k - d) & mask] + real_[(k + d) & mask];
        if (p > (16.0f / 18.0f) * reference)
            imag_[k] = p;
    }

    // Suppress across the periodic FFT boundary as well. Keep markers at
    // least one Hann null-to-null width and two display columns apart.
    const unsigned separation = std::max(4u, 2 * count / Columns);
    while (out.peakCount < MaxPeaks) {
        const unsigned k = static_cast<unsigned>(std::max_element(imag_, imag_ + count) - imag_);
        if (imag_[k] == 0)
            break;
        out.peaks[out.peakCount++] = measurePeak(real_, count, k, out.binHz);
        for (unsigned d = 0; d < separation; ++d) {
            imag_[(k - d) & mask] = 0;
            imag_[(k + d) & mask] = 0;
        }
    }
}

void Processor::computePower(const uint32_t *words, unsigned count, Frame *metadata) {
    if (!tableReady_) {
        for (unsigned i = 0; i < MaxSamples / 4; ++i)
            cosineQuarter_[i] = std::cos(Tau * i / MaxSamples);
        cosineQuarter_[MaxSamples / 4] = 0;
        tableReady_ = true;
    }

    int sumI = 0, sumQ = 0;
    uint32_t sumSquares = 0;
    bool clipped = false, gainChanged = false;
    const auto gainIndex = static_cast<uint8_t>(words[count / 2] >> 20);
    for (unsigned i = 0; i < count; ++i) {
        const int inPhase = signed10(words[i]);
        const int quadrature = signed10(words[i] >> 10);
        real_[i] = inPhase;
        imag_[i] = quadrature;
        sumI += inPhase;
        sumQ += quadrature;
        if (metadata) sumSquares += static_cast<unsigned>(inPhase * inPhase + quadrature * quadrature);
        clipped |= inPhase == -512 || inPhase == 511 || quadrature == -512 || quadrature == 511;
        gainChanged |= static_cast<uint8_t>(words[i] >> 20) != gainIndex;
    }
    if (metadata) {
        // Integer centering preserves a 1-LSB change on a large DC offset.
        // With <=1024 signed 10-bit samples all three products fit int64.
        const int64_t ac = int64_t(count) * sumSquares - int64_t(sumI) * sumI - int64_t(sumQ) * sumQ;
        const float scale = count * FullScale;
        metadata->acDbfs = dbfs(static_cast<float>(ac) / (scale * scale));
        metadata->clipped = clipped;
        metadata->gainChanged = gainChanged;
        metadata->gainIndex = gainIndex;
    }
    const float meanI = static_cast<float>(sumI) / count;
    const float meanQ = static_cast<float>(sumQ) / count;
    for (unsigned i = 0; i < count; ++i) {
        const float window = 0.5f * (1.0f - cosine(i * (MaxSamples / count)));
        real_[i] = (real_[i] - meanI) * window;
        imag_[i] = (imag_[i] - meanQ) * window;
    }
    fft(count);
    // Coherent gain is 1/2. A complex sinusoid of magnitude 512 is 0 dBFS.
    const float scale = 2.0f / (count * FullScale);
    const float powerScale = scale * scale;
    for (unsigned i = 0; i < count; ++i)
        real_[i] = (real_[i] * real_[i] + imag_[i] * imag_[i]) * powerScale;
}

bool Processor::processSweep(const uint32_t *words, unsigned count, Sweep::Dwell &out) {
    if (!words || count != out.size())
        return false;
    computePower(words, count, nullptr);
    std::copy_n(real_, count, out.begin());
    return true;
}

bool Processor::process(const uint32_t *words, unsigned count, unsigned rateHz, Frame &out) {
    if (!words || !rateHz || (count != 256 && count != 512 && count != 1024))
        return false;
    computePower(words, count, &out);
    out.binHz = static_cast<float>(rateHz) / count;
    out.rbwHz = 1.5f * out.binHz; // Equivalent noise bandwidth of the periodic Hann.
    const unsigned peak = static_cast<unsigned>(std::max_element(real_, real_ + count) - real_);
    for (unsigned column = 0; column < Columns; ++column) {
        const unsigned width = count / Columns;
        const unsigned first = (column * width + count / 2) % count;
        const float *start = real_ + first;
        const float *strongest = std::max_element(start, start + width);
        out.dbfs[column] = static_cast<int8_t>(std::lround(dbfs(*strongest)));
        out.binInColumn[column] = static_cast<uint8_t>(strongest - start);
    }
    const Peak strongest = measurePeak(real_, count, peak, out.binHz);
    out.peakDbfs = strongest.dbfs;
    out.hasPeak = out.peakDbfs > FloorDbfs;
    out.peakOffsetHz = out.hasPeak ? strongest.offsetHz : 0;
    findPeaks(count, out);
    return true;
}

} // namespace warhog::spectrum
