#pragma once

#include "warhog/device/burst_pose.hpp"
#include "warhog/signal_plot.hpp"
#include <cmath>

namespace warhog {

// The survey, display and pose tasks take the model lock before using this session.
// Register one focused scan at a time. Its RSSI becomes directional only when IMU
// samples cover the blocking radio call from before its start to its end. The pose task
// reads every 16 ms, so a reading up to 40 ms before the end closes the bracket: the
// listens can then follow one another without each waiting for the next reading.
class VisionSession {
public:
    signal::Tracker tracker;
    signal::Pose pose;

    // The IMU reference outlives a visit to the target list, so the pose is left as it is.
    void setPlotting(bool enabled) {
        if (enabled == plotting_) return;
        plotting_ = enabled;
        ++generation_;
        pending_ = collecting_ = false;
        tracker.resetDirection();
    }

    struct Focus {
        ScanObservation target;
        uint32_t generation;
    };
    bool begin(uint64_t start, Focus& focus) {
        const auto* target = tracker.selected();
        if (!plotting_ || !target) return false;
        // A delayed display frame must never hold up the survey.
        if (pending_) finishPending({});
        focus = {*target, generation_};
        first_ = last_ = pose;
        history_.push(pose);
        start_ = start;
        stable_ = pose.valid && pose.ms <= start && start - pose.ms <= MaxPoseGap;
        collecting_ = true;
        return true;
    }

    void end(const Focus& focus, uint64_t endMs, const ScanObservation* observation) {
        if (!collecting_ || focus.generation != generation_) return;
        if (!observation || observation->bssid != focus.target.bssid ||
            observation->channel != focus.target.channel || endMs < start_) {
            collecting_ = false;
            return;
        }
        observation_ = *observation;
        end_ = endMs;
        pending_ = true;
        if (!stable_ || end_ - start_ > MaxDwellMs) finishPending({});
        else if (last_.ms + BracketSlackMs >= end_) finishPending(last_);
    }

    void sample(const signal::Pose& reading) {
        if (pose.valid && (!reading.valid || pose.epoch != reading.epoch))
            tracker.resetDirection();
        pose = reading;
        if (!collecting_) return;
        history_.push(reading);
        stable_ = stable_ && reading.valid && reading.epoch == first_.epoch &&
                  reading.ms >= last_.ms && reading.ms - last_.ms <= MaxPoseGap &&
                  std::abs(std::remainder(reading.yawDeg - first_.yawDeg, 360.0f)) <= 8 &&
                  std::abs(reading.pitchDeg - first_.pitchDeg) <= 8;
        last_ = reading;
        if (pending_ && (!stable_ || reading.ms + BracketSlackMs >= end_))
            finishPending(stable_ ? reading : signal::Pose{});
    }

private:
    static constexpr uint64_t MaxPoseGap = 100, MaxDwellMs = 220, BracketSlackMs = 40;
    bool plotting_ = false, collecting_ = false, pending_ = false, stable_ = false;
    uint32_t generation_ = 0;
    uint64_t start_ = 0, end_ = 0;
    signal::Pose first_{}, last_{};
    PoseHistory history_;
    ScanObservation observation_{};

    void finishPending(signal::Pose bracket) {
        const auto mid = start_ + (end_ - start_) / 2;
        if (bracket.valid) {
            // The walking fit compares like attitudes. Use yaw, tilt and position
            // from the same instant even when a step falls within the radio dwell.
            const auto capture = history_.at(mid);
            if (capture.valid) bracket = capture;
            else {
                // A short stable dwell can close on slack before its midpoint is
                // surrounded. It still supplies angular evidence for the turn fit.
                bracket.yawDeg = first_.yawDeg + std::remainder(bracket.yawDeg - first_.yawDeg, 360.0f) / 2;
                bracket.pitchDeg = (bracket.pitchDeg + first_.pitchDeg) / 2;
                bracket.position = {};
                bracket.ms = mid;
            }
        }
        tracker.focus(observation_, mid, bracket);
        pending_ = collecting_ = false;
    }
};
} // namespace warhog
