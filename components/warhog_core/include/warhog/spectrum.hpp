#pragma once

#include <cstdint>

namespace warhog::spectrum {

constexpr int Columns = 256;
constexpr int FloorDbfs = -120;
constexpr int MaxPeaks = 3;

struct Peak {
    float offsetHz, dbfs;
};

struct Frame {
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

class Processor {
  public:
    // One packed signed 10-bit I/Q pair per word (I at bit 0, Q at bit 10,
    // gain at bit 20). A positive complex exponential maps above center.
    // Returns false on invalid inputs and leaves out untouched. Use one instance
    // per worker; its FFT workspace is owned by the instance.
    bool process(const uint32_t *words, unsigned count, unsigned rateHz, Frame &out);

  private:
    static constexpr unsigned MaxSamples = 1024;
    float real_[MaxSamples], imag_[MaxSamples];
    float cosineQuarter_[MaxSamples / 4 + 1];
    bool tableReady_ = false;
    float cosine(unsigned phase) const;
    void fft(unsigned count);
    void findPeaks(unsigned count, Frame &out);
};

} // namespace warhog::spectrum
