#pragma once

#include <array>
#include <cstdint>

namespace warhog::spectrum {

constexpr int Columns = 256;
constexpr int FloorDbfs = -120;
constexpr int MaxPeaks = 3;

struct Peak {
    float offsetHz, dbfs;
};

struct Frame {
    // Mean unwindowed |I+jQ - mean(I+jQ)|², relative to 512² ADC units.
    float acDbfs;
    // Maximum FFT-bin level in each column, starting at -Fs/2. DC is column 128.
    int8_t dbfs[Columns];
    // Index of that maximum within its column (0..3, lowest index wins ties).
    uint8_t binInColumn[Columns];
    // Median linear power of all native FFT bins, expressed in dBFS.
    float medianDbfs;
    float peakDbfs, peakOffsetHz, binHz, rbwHz;
    bool clipped, hasPeak;
    uint8_t gainIndex; // Hardware gain index of the middle sample.
    bool gainChanged;  // At least two gain indices occurred in this capture.
    unsigned peakCount;
    Peak peaks[MaxPeaks]; // Separated narrow local maxima, strongest first.
};

struct SweepColumn {
    int frequencyKHz = 0; // Absolute frequency of the winning native bin. Zero means unobserved.
    int8_t dbfs = FloorDbfs;
};

class Sweep {
  public:
    static constexpr int RateMHz = 20, FilterMHz = 20, FftSize = 512;
    using Dwell = std::array<float, FftSize>; // Linear bin powers in FFT order, DC at index zero.
    void reset(bool highBand);
    int lowMHz() const { return highBand_ ? 5150 : 2400; }
    int highMHz() const { return highBand_ ? 5895 : 2483; }
    int dwellCount() const;
    int dwellIndex() const { return dwell_; } // Zero-based index of the next dwell.
    int centerMHz() const;
    unsigned passes() const { return passes_; }
    // Submit one dwell at centerMHz() with the profile above. A null dwell marks a miss.
    void advance(const Dwell *dwell);
    // Pass and dwell counts follow the scan front. Columns ahead retain the preceding pass.
    unsigned visiblePass() const { return completedPassVisible() ? passes_ : passes_ + 1; }
    int attemptedDwells() const { return completedPassVisible() ? dwellCount() : dwell_; }
    int scanFrontColumn() const { return scanFront_; } // Last attempted passband edge, or -1 before scanning.
    const SweepColumn &column(int index) const { return columns_[index]; }
    int missedDwells() const { return misses_; }
    int strongestColumn() const; // Strongest displayed bin, including ahead of the scan front.
    int peakNear(int column) const; // Nearby peak in this measured segment, or -1.

  private:
    SweepColumn columns_[Columns]{};
    float strongest_[Columns]{}; // Unrounded power of each displayed column's winning bin.
    int misses_ = 0, scanFront_ = -1;
    bool highBand_ = false;
    int dwell_ = 0;
    unsigned passes_ = 0;
    bool completedPassVisible() const { return passes_ && dwell_ == 0; }
};

class Processor {
  public:
    // One packed signed 10-bit I/Q pair per word (I at bit 0, Q at bit 10,
    // gain at bit 20). A positive complex exponential maps above center.
    // Returns false on invalid inputs and leaves out untouched. Use one instance
    // per worker; its FFT workspace is owned by the instance.
    bool process(const uint32_t *words, unsigned count, unsigned rateHz, Frame &out);
    bool processSweep(const uint32_t *words, unsigned count, Sweep::Dwell &out);

  private:
    static constexpr unsigned MaxSamples = 1024;
    float real_[MaxSamples], imag_[MaxSamples];
    float cosineQuarter_[MaxSamples / 4 + 1];
    bool tableReady_ = false;
    float cosine(unsigned phase) const;
    void fft(unsigned count);
    void computePower(const uint32_t *words, unsigned count, Frame *metadata);
    void findPeaks(unsigned count, Frame &out);
};

} // namespace warhog::spectrum
