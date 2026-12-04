#include "sarge_internal.hpp"
#include <algorithm>
#include <cstring>
#include <iterator>

namespace warhog::ui {
using namespace sarge;

// Queues a line. A stronger wish replaces the weakest when the queue is full.
void Sarge::request(Topic topic, uint8_t priority, uint32_t patienceMs, Discovery discovery) {
    if (still_) return;
    Wish* slot = nullptr;
    for (uint8_t i = 0; i < wishCount_; ++i) if (wishes_[i].topic == topic) slot = &wishes_[i];
    if (!slot) {
        if (wishCount_ < 4) slot = &wishes_[wishCount_++];
        else {
            slot = &wishes_[0];
            for (auto& wish : wishes_) if (wish.priority < slot->priority) slot = &wish;
            if (slot->priority > priority) return;
        }
    }
    *slot = Wish{topic, priority, patienceMs, discovery};
}
Topic Sarge::ambientTopic() {
    if (loading_) return Topic::Loading;
    if (fault_ && chance(35)) return Topic::RadioFault;
    if (noJournal_ && chance(25)) return Topic::SdFault;
    // Read the same snapshot as the panel when a small-talk slot opens, even on the road.
    // Each eligible subject gets one place, so a busy receipt list cannot crowd out the GPS.
    const bool calm = !fault_ && !noJournal_ && !busy_ && !syncing_ &&
                      seen_.batteryBand != 1 && seen_.batteryBand != 2;
    if (calm) {
        // A familiar beacon can supply ordinary small talk. It never wakes him or queues a balloon per AP.
        if (familiarLeftMs_ && chance(quiet_ ? 45 : 30)) {
            familiarLeftMs_ = 0;
            return Topic::KnownUnchanged;
        }
        Topic choices[] = {receiptTopic_, positionTopic_, recordingVoltage_ ? Topic::VoltageLog : Topic::Count,
                           facts_.runtimeMinutes < 0 ? Topic::Count :
                           usingPackEstimate_ ? Topic::PackEstimate : Topic::RateEstimate};
        const auto end = std::remove(std::begin(choices), std::end(choices), Topic::Count);
        const int count = static_cast<int>(end - std::begin(choices));
        if (count && chance(35)) return choices[random(0, count - 1)];
    }
    if (traveling_) return chance(65) ? (kph_ > 50.0f ? Topic::Fast : Topic::Move) : Topic::Idle;
    if (paused_ && chance(40)) return Topic::Paused;
    if (quiet_ && chance(35)) return Topic::Quiet;
    if (scanning_ && noFixMs_ > 300000 && chance(12)) return Topic::NoGps;
    // A passing remark while idle, in the slot an ordinary piece of small talk would take.
    if (careHint_ != Topic::Count && calm && chance(20)) return careHint_;
    const int roll = random(0, 99);
    if (roll < 8) return static_cast<Topic>(static_cast<int>(Topic::BiomeBoard) + biomes_[2]);
    if (roll < 15) return Topic::Lore;
    if (roll < 38 && scanning_) return Topic::Scan;
    return Topic::Idle;
}
void Sarge::hush() {
    speaking_ = false;
    reportingManualExport_ = false;
    beat_[0] = 0;
    beatLength_ = shown_ = 0;
    breathMs_ = 0;
    linePriority_ = 0;
    mouthRestMs_ = static_cast<uint32_t>(random(2500, 5500));
    if (seated_) {
        seated_ = false;
        if (!asleep_ && !script_) standing_ = true;
    }
}
bool Sarge::nextBeat(bool first) {
    if (!line_[lineAt_]) return false;
    size_t end = lineAt_;
    while (line_[end] && line_[end] != '|') ++end;
    const size_t length = std::min<size_t>(end - lineAt_, BeatCapacity - 1);
    std::memcpy(beat_, line_ + lineAt_, length);
    beat_[length] = 0;
    beatLength_ = static_cast<uint16_t>(length);
    shown_ = 0;
    beatMs_ = 0;
    // He takes a breath between beats, and a longer one before the last. A dream just drifts on.
    breathMs_ = 0;
    if (!first) {
        const bool punchline = !line_[end];
        breathMs_ = voice_ == Voice::Think ? 320u : punchline ? 420u : 170u;
        // The deadpan: one slow blink before the punchline.
        if (punchline && !asleep_ && !noBlink_) { blinkMs_ = 190; blinkInMs_ = std::max<uint32_t>(blinkInMs_, 900); }
    }
    // Long enough to read, and no longer.
    holdMs_ = std::clamp<uint32_t>(static_cast<uint32_t>(650 + 46 * length), 1100, 3400);
    lineAt_ = static_cast<uint16_t>(line_[end] ? end + 1 : end);
    speaking_ = true;
    if (voice_ != Voice::Think && first) squashV_ += 0.45f;
    // He sits to make room for a tall balloon.
    if (tallBeat() && !script_ && !traveling_ && !asleep_ && grounded_) { standing_ = false; seated_ = true; }
    return true;
}
// A balloon he has to sit down for: three rows, or two at double size. A fedora or a crown stands
// where the second row would go, so in one of those two rows are tall already, and so is a single
// row at double size.
bool Sarge::tallBeat() const {
    const bool headwear = headwearHeight(cosmetic_) > 0;
    Wrap block;
    if (voice_ == Voice::Shout && wrap(beat_, beatLength_, (viewWidth_ - 16) / 12, block) && block.rows <= 2)
        return block.rows == 2 || headwear;
    return wrap(beat_, beatLength_, std::clamp((viewWidth_ - 12) / 6, 8, 26), block) && block.rows >= (headwear ? 2 : 3);
}
// False for a line that quotes a value he does not have.
bool Sarge::known(const char* pattern, const Facts& facts) const {
    for (const char* at = pattern; at && *at; ++at) {
        if (*at != '%' || !*++at) continue;
        const bool unknown = (*at == 'h' && !facts.scanChannel) || (*at == 'c' && !facts.channel) ||
                             (*at == 's' && !facts.satellites) || (*at == 'b' && facts.battery < 0) ||
                             (*at == 'e' && facts.runtimeMinutes < 0) ||
                             ((*at == 'k' || *at == 'm') && !facts.kph) || (*at == 'p' && !facts.rank[0]) ||
                             (*at == 'a' && !facts.analyser) || (*at == 'r' && !facts.rssi) ||
                             (*at == 't' && (facts.time[0] < '0' || facts.time[0] > '9'));
        if (unknown) return false;
    }
    return true;
}
bool Sarge::sayText(const char* pattern, Topic topic, Voice voice, const Facts& facts) {
    if (!known(pattern, facts)) return false;
    // Expanded apart from the line on display, which stays up if this one does not fit.
    char* const expanded = scratch_;
    const size_t length = expand(pattern, facts, expanded, sizeof(scratch_));
    if (!length || still_) return false;
    // Every beat has to fit the narrowest window, whichever page is showing.
    for (size_t at = 0; at < length;) {
        size_t end = at;
        while (end < length && expanded[end] != '|') ++end;
        Wrap block;
        if (end - at >= static_cast<size_t>(BeatCapacity) || !wrap(expanded + at, end - at, BeatColumns, block)) return false;
        at = end + 1;
    }
    std::memcpy(line_, expanded, length + 1);
    lineAt_ = 0;
    topic_ = topic;
    reportingManualExport_ = false;
    voice_ = voice;
    speaking_ = false;
    return nextBeat(true);
}
bool Sarge::say(Topic topic, bool allowRepeat, const Facts& facts) {
    if (still_ || !started_) return false;
    const int history = static_cast<int>(std::size(recent_));
    const auto ageOf = [&](size_t i) {
        // Search back from the newest entry: the same line can be in the history twice.
        int age = 0;
        while (age < history && recent_[(recentAt_ + history - 1 - age) % history] != i + 1) ++age;
        return age;
    };
    size_t chosen = LineCount;
    int freshCount = 0, oldestAge = -1;
    for (size_t i = 0; i < LineCount; ++i) {
        if (Lines[i].topic != topic || !known(Lines[i].text, facts)) continue;
        const int age = ageOf(i);
        if (age == history) {
            ++freshCount;
        } else if (allowRepeat && age > oldestAge) {
            oldestAge = age;
            chosen = i;
        }
    }
    if (freshCount) {
        int skip = random(0, freshCount - 1);
        for (size_t i = 0; i < LineCount; ++i) {
            if (Lines[i].topic != topic || !known(Lines[i].text, facts) || ageOf(i) != history) continue;
            if (!skip--) { chosen = i; break; }
        }
    }
    if (chosen == LineCount || !sayText(Lines[chosen].text, topic, Lines[chosen].voice, facts)) return false;
    recent_[recentAt_] = static_cast<uint16_t>(chosen + 1);
    recentAt_ = static_cast<uint8_t>((recentAt_ + 1) % history);
    return true;
}
void Sarge::speech(uint32_t stepMs) {
    for (uint8_t i = 0; i < wishCount_;) {
        const auto topic = wishes_[i].topic;
        const bool stale = (topic == Topic::Sync && !syncing_) || (topic == Topic::SyncDone && syncing_) ||
                           (topic == Topic::DeadReckoning && positionTopic_ != topic) ||
                           (topic == Topic::Quiet && !quiet_);
        if (!stale && wishes_[i].leftMs > stepMs) { wishes_[i].leftMs -= stepMs; ++i; }
        else wishes_[i] = wishes_[--wishCount_];
    }
    int best = -1;
    for (uint8_t i = 0; i < wishCount_; ++i)
        if (best < 0 || wishes_[i].priority > wishes_[best].priority) best = i;
    // He finishes a line. Only important news cuts one short.
    const bool interrupt = best >= 0 && wishes_[best].priority >= 3 && wishes_[best].priority > linePriority_;
    if (speaking_ && !interrupt) {
        if (breathMs_) {
            // The breath ends with the little push that starts the next balloon.
            if (breathMs_ > stepMs) { breathMs_ -= stepMs; return; }
            breathMs_ = 0;
            if (voice_ != Voice::Think) squashV_ += 0.45f;
        }
        beatMs_ += stepMs;
        shown_ = static_cast<uint16_t>(std::min<uint32_t>(beatLength_, beatMs_ / 26u));
        if (shown_ >= beatLength_) {
            if (holdMs_ > stepMs) holdMs_ -= stepMs;
            else if (!nextBeat()) hush();
        }
        return;
    }
    if (mouthRestMs_ > stepMs) mouthRestMs_ -= stepMs;
    else mouthRestMs_ = 0;
    if (exportTopic_ != Topic::Count && windowVisible_ && !fieldRoutine_ && (best < 0 || wishes_[best].priority < 2)) {
        if (asleep_) {
            scriptTopic_ = Topic::Wake;
            start(Gag::Wake);
            runScript(0);
        }
        if (say(exportTopic_, true)) {
            linePriority_ = 2;
            reportingManualExport_ = true;
            toldExport_ = exportAttempt_;
            exportTopic_ = Topic::Count;
        }
        return;
    }
    if (best >= 0) {
        const Wish wish = wishes_[best];
        const bool urgent = wish.priority >= 3;
        if (fieldRoutine_ && !urgent) return;
        const bool dream = wish.topic == Topic::Dream;
        if (dream != asleep_ && !urgent) {
            // A dream needs a sleeper, and a sleeper only dreams.
            wishes_[best] = wishes_[--wishCount_];
        } else if (wish.priority >= 2 || !mouthRestMs_) {
            wishes_[best] = wishes_[--wishCount_];
            bool said;
            if (wish.topic == Topic::Milestone || wish.topic == Topic::Clock) {
                const char*& text = wish.topic == Topic::Milestone ? milestoneText_ : clockText_;
                said = text && sayText(text, wish.topic, Voice::Say, facts_);
                text = nullptr;
            } else if (wish.discovery.ordinal) {
                Facts atCapture = facts_;
                fillDiscoveryFacts(atCapture, wish.discovery);
                said = say(wish.topic, true, atCapture);
            } else said = say(wish.topic, true);
            if (said) linePriority_ = wish.priority;
            return;
        }
    }
    if (speaking_ || mouthRestMs_) return;
    if (chatterMs_ > stepMs) { chatterMs_ -= stepMs; return; }
    chatterMs_ = static_cast<uint32_t>(random(28000, 60000));
    // Small talk waits for a quiet moment, and a line he used lately is not told again yet.
    if (asleep_ || !interruptible()) return;
    say(ambientTopic(), false);
    linePriority_ = 0;
}
} // namespace warhog::ui
