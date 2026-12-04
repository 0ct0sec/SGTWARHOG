#include "sarge_internal.hpp"
#include "warhog/progression.hpp"
#include "warhog/ui_model.hpp"
#include <algorithm>
#include <cstdio>

namespace warhog::ui {
using namespace sarge;

namespace {
constexpr uint32_t FamiliarMemoryMs = 35000;
// A new network this strong is in his face, and one this weak he has to strain for.
constexpr int NearDbm = -40, FaintDbm = -88;
Topic careHint(const Model& model) {
    if (model.careReady) {
        const auto action = model.care.recommendedAction(1);
        if (action == CareAction::Feed) return Topic::Peckish;
        if (action == CareAction::Play) return Topic::Restless;
        if (action == CareAction::Nap) return Topic::Tired;
        if (action == CareAction::Scritch) return Topic::WantsScritch;
    }
    return Topic::Count;
}
Topic receiptTopic(const Model& model) {
    if (!model.storageReady || !model.receiptCountsValid) return Topic::Count;
    if (model.reviewFiles) return Topic::ReceiptReview;
    if (model.processingFiles) return Topic::ReceiptProcessing;
    if (model.queuedFiles) return Topic::ReceiptReady;
    if (model.uploadedFiles) return Topic::ReceiptProcessed;
    return Topic::Count;
}
bool exportResultTopic(Topic topic) {
    return topic >= Topic::ExportWritten && topic <= Topic::ExportFailed;
}
Topic exportTopic(ExportOutcome outcome) {
    switch (outcome) {
        case ExportOutcome::Written: return Topic::ExportWritten;
        case ExportOutcome::UpToDate: return Topic::ExportCurrent;
        case ExportOutcome::NoEligibleRows: return Topic::ExportNoEligible;
        case ExportOutcome::EmptyJournal: return Topic::ExportEmpty;
        case ExportOutcome::Failed: return Topic::ExportFailed;
    }
    return Topic::Count;
}
Topic savedObservationTopic(ObservationUpdate reason) {
    switch (reason) {
        case ObservationUpdate::FirstMapped: return Topic::KnownFirstPosition;
        case ObservationUpdate::FirstFused: return Topic::KnownFused;
        case ObservationUpdate::ReceiverMoved: return Topic::KnownMoved;
        case ObservationUpdate::RadioChanged: return Topic::KnownRadioChanged;
        case ObservationUpdate::Untracked: return Topic::ObservationSaved;
        default: return Topic::Count;
    }
}
} // namespace

void Sarge::observeExports(const Model& model, bool baseline) {
    // AAR has no companion window. Keep its latest answer available across a page gap, but
    // never finish reporting the old attempt once the operator requests another.
    const auto& result = model.manualExport;
    if (reportingManualExport_ && (result.attempt != toldExport_ || !result.outcome))
        hush();
    exportAttempt_ = result.attempt;
    if (still_ && result.outcome) toldExport_ = exportAttempt_;
    const bool recentManual = result.attempt && (frameMs_ < result.updatedMs || frameMs_ - result.updatedMs < 30000);
    exportTopic_ = recentManual && result.outcome && frameMs_ >= result.updatedMs && exportAttempt_ != toldExport_
                 ? exportTopic(*result.outcome) : Topic::Count;
    const auto& background = model.backgroundExport;
    const bool finished = background.attempt != backgroundExport_;
    const bool watching = watchedExports_ && windowVisible_ && !baseline && !still_;
    // Drop a superseded background answer and any "exporting" remark left behind the result.
    for (uint8_t i = 0; i < wishCount_;) {
        const auto topic = wishes_[i].topic;
        if ((exportResultTopic(topic) && (finished || recentManual || !watching)) ||
            (topic == Topic::Export && (finished || exportTopic_ != Topic::Count || model.activity != Activity::Exporting)))
            wishes_[i] = wishes_[--wishCount_];
        else ++i;
    }
    if (finished && watching && !recentManual && background.outcome)
        request(exportTopic(*background.outcome), 1, 4000);
    backgroundExport_ = background.attempt;
    watchedExports_ = windowVisible_ && !still_;
}

void sarge::fillDiscoveryFacts(Facts& facts, const Discovery& found) {
    facts.networks = found.ordinal;
    facts.channel = found.channel;
    facts.rssi = found.rssi < 0 ? static_cast<uint8_t>(-found.rssi) : 0;
}

void Sarge::fillFacts(const Model& model) {
    fillDiscoveryFacts(facts_, model.discovery);
    facts_.networks = model.networks24 + model.networks5;
    facts_.uptimeMinutes = static_cast<uint32_t>(std::min<uint64_t>(frameMs_ / 60000u, UINT32_MAX));
    facts_.kph = static_cast<uint16_t>(std::clamp(model.speedKph, 0.0f, 999.0f) + 0.5f);
    facts_.tour = static_cast<uint16_t>(std::min<uint32_t>(model.reincarnations + 1u, 65535u));
    facts_.level = model.level;
    facts_.satellites = model.satellites;
    facts_.scanChannel = model.scanChannel;
    facts_.battery = model.battery.percent;
    facts_.runtimeMinutes = batteryMinutesLeft(model.battery, model.usbHost);
    facts_.analyser = model.spectrumInstalled;
    std::snprintf(rank_, sizeof(rank_), "%.*s", static_cast<int>(sizeof(model.title) - 1), model.title);
    std::snprintf(time_, sizeof(time_), "%.*s", static_cast<int>(sizeof(model.time) - 1), model.time);
    facts_.rank = rank_;
    facts_.time = time_;
}

// Reads his context and turns changes in the model into reactions and lines.
void Sarge::observe(const Model& model, bool quietly) {
    Seen now;
    now.activity = static_cast<uint8_t>(model.activity);
    now.ownerReady = model.ownerReady;
    now.storageReady = model.storageReady;
    now.radioReady = model.radioReady;
    now.gpsFresh = model.gpsFresh;
    now.countsValid = model.journalCountsValid;
    now.ledgerFull = model.ledgerFull;
    now.timeValid = model.timeValid;
    now.usbHost = model.usbHost;
    now.level = model.level;
    now.cosmetic = model.selectedCosmetic;
    now.tour = model.reincarnations;
    now.achievements = model.achievements;
    now.networks = model.networks24 + model.networks5;
    now.discoveries = model.discoveriesThisBoot;
    now.unchanged = model.unchangedThisBoot;
    now.updates = model.updatesThisBoot;
    now.rank = hash(0, 0);
    for (size_t i = 0; i < sizeof(model.title) && model.title[i]; ++i)
        now.rank = hash(static_cast<int32_t>(now.rank), static_cast<unsigned char>(model.title[i]));
    const bool digits = model.time[0] >= '0' && model.time[0] <= '2' && model.time[1] >= '0' &&
                        model.time[1] <= '9' && model.time[3] >= '0' && model.time[3] <= '5' &&
                        model.time[4] >= '0' && model.time[4] <= '9';
    now.minuteOfDay = model.timeValid && digits
        ? static_cast<int16_t>(((model.time[0] - '0') * 10 + model.time[1] - '0') * 60 +
                               (model.time[3] - '0') * 10 + model.time[4] - '0')
        : static_cast<int16_t>(-1);
    const int battery = model.battery.percent;
    // 1 critical, 2 low, 3 recovering, 4 comfortable. 0 is no reading.
    now.batteryBand = battery < 0 || battery > 100 ? 0 : battery <= 7 ? 1 : battery <= 20 ? 2 : battery >= 35 ? 4 : 3;
    const float kph = model.speedKph;
    now.speedBand = kph <= 2.0f ? 0 : kph <= 50.0f ? 1 : kph <= 130.0f ? 2 : 3;
    fillFacts(model);
    const uint32_t minutes = facts_.uptimeMinutes;
    now.uptimeBand = minutes >= 360 ? 5 : minutes >= 180 ? 4 : minutes >= 120 ? 3 : minutes >= 60 ? 2 : minutes >= 30 ? 1 : 0;

    const Activity activity = model.activity;
    loading_ = !model.ownerReady && activity != Activity::RadioError;
    fault_ = activity == Activity::RadioError || (model.ownerReady && !model.radioReady);
    noJournal_ = model.ownerReady && !model.storageReady;
    scanning_ = model.scanning && (activity == Activity::Surveying || activity == Activity::Retrying);
    paused_ = activity == Activity::Paused;
    busy_ = activity == Activity::Exporting || activity == Activity::Saving;
    syncing_ = activity == Activity::Synchronizing || model.uploadBusy;
    gpsFresh_ = model.gpsFresh;
    const Topic previousPosition = positionTopic_;
    positionTopic_ = Topic::Count;
    if (model.gpsFresh && model.gpsLink == GpsLink::Ready) {
        if (model.fixSource == FixSource::Fused) positionTopic_ = Topic::FusedFix;
        if (model.fixSource == FixSource::DeadReckoning) positionTopic_ = Topic::DeadReckoning;
    }
    // The logger publishes its state asynchronously. A new USB connection pauses it.
    recordingVoltage_ = model.recordingVoltage && model.battery.millivolts && !model.usbHost;
    usingPackEstimate_ = model.usingPackEstimate;
    careHint_ = careHint(model);
    receiptTopic_ = receiptTopic(model);
    kph_ = still_ ? 0.0f : std::clamp(kph, 0.0f, 999.0f);
    cosmetic_ = model.journalCountsValid ? model.selectedCosmetic : 0;

    const Seen before = seen_;
    seen_ = now;
    if (quietly || still_ || !scanning_) familiarLeftMs_ = 0;
    else if (now.unchanged != before.unchanged) familiarLeftMs_ = FamiliarMemoryMs;
    if (quietly || still_) return;

    if (now.activity != before.activity) {
        stir();
        const Activity was = static_cast<Activity>(before.activity);
        if (activity == Activity::Paused) request(Topic::Paused, 2);
        else if (was == Activity::Paused && activity == Activity::Surveying) request(Topic::Resumed, 2);
        else if (activity == Activity::Synchronizing) request(Topic::Sync, 2);
        else if (activity == Activity::RadioError) request(Topic::RadioFault, 3);
        else if (was == Activity::Synchronizing) request(Topic::SyncDone, 2, 6000);
        else if (activity == Activity::Retrying && chance(50)) request(Topic::Retry, 1, 4000);
        else if (activity == Activity::Exporting && chance(35)) request(Topic::Export, 1, 3000);
        else if (activity == Activity::Saving && chance(40)) request(Topic::Saving, 1, 3000);
    }
    if (now.ownerReady && !now.storageReady && (before.storageReady || !before.ownerReady)) {
        request(Topic::SdFault, 3);
        feel(Mood::Sad, 20000);
    }
    if (now.ledgerFull && !before.ledgerFull) request(Topic::LedgerFull, 3);

    const bool career = now.countsValid && before.countsValid;
    const bool discovered = now.discoveries > before.discoveries;
    Topic captureTopic = Topic::Count;
    if (discovered) {
        const auto& found = model.discovery;
        const uint32_t added = now.discoveries - before.discoveries;
        stir();
        sinceFind_ = 0; quietMs_ = 0;
        if (burstMs_ >= 20000 || !burst_) { burstMs_ = 0; burst_ = 0; }
        burst_ = static_cast<uint8_t>(std::min<uint32_t>(burst_ + added, 50));
        // How loud it was decides how he takes it. Zero is a strength nobody measured.
        const int dbm = found.rssi;
        const bool loud = dbm < 0 && dbm >= NearDbm, faint = dbm <= FaintDbm;
        if (asleep_ && !fieldRoutine_) { scriptTopic_ = Topic::Wake; start(Gag::WakeStartled); }
        else if (sinceAlert_ > 3500 && interruptible() && !traveling_) {
            sinceAlert_ = 0;
            start(loud ? Gag::AlertNear : faint ? Gag::AlertFaint : Gag::Alert);
        } else emit(Bang);
        Topic topic = Topic::Found;
        const uint8_t channel = found.channel;
        if (found.ordinal == added) topic = Topic::FoundFirst;
        else if (burst_ >= 6) { topic = Topic::FoundMany; burst_ = 0; }
        else if (chance(45)) {
            if (found.hidden) topic = Topic::FoundHidden;
            else if (loud) topic = Topic::FoundStrong;
            else if (faint) topic = Topic::FoundWeak;
            else if (channel >= 52 && channel <= 144) topic = Topic::FoundDfs;
            else if (channel > 14) topic = Topic::FoundFive;
            else if (channel >= 2 && channel <= 13 && channel != 6 && channel != 11) topic = Topic::FoundOdd;
        }
        if (topic == Topic::Found && chance(35))
            topic = found.positioned ? Topic::FoundWithPosition : Topic::FoundWithoutPosition;
        if (topic == Topic::FoundFirst) request(topic, 3, 12000, found);
        else captureTopic = topic;
    } else if (now.updates != before.updates && scanning_ && !fault_ && !noJournal_ && !asleep_) {
        captureTopic = savedObservationTopic(model.lastUpdate);
    }
    // One remark budget for durable captures, however many APs a dwell returns.
    if (captureTopic != Topic::Count && sinceCaptureLine_ > captureLineGapMs_ && (!discovered || chance(65))) {
        if (!discovered && captureTopic != Topic::KnownFused && chance(25)) captureTopic = Topic::ObservationSaved;
        sinceCaptureLine_ = 0;
        captureLineGapMs_ = static_cast<uint32_t>(random(30000, 70000));
        // An update can earn an award of its own. Leave time to finish the award's balloon.
        request(captureTopic, 2, discovered ? 4000 : 12000, discovered ? model.discovery : Discovery{});
    }
    if (career && now.networks > before.networks) {
        for (size_t i = 0; i < MilestoneCount; ++i) {
            if (before.networks < Milestones[i].networks && now.networks >= Milestones[i].networks) {
                milestoneText_ = Milestones[i].text;
                request(Topic::Milestone, 3);
            }
        }
    }
    bool cheer = false, promoted = false;
    if (career && now.level > before.level) {
        cheer = true;
        promoted = now.rank != before.rank;
        request(promoted ? Topic::NewRank : Topic::LevelUp, 3);
    }
    const uint64_t earned = now.achievements & ~before.achievements;
    if (career && earned) {
        cheer = true;
        promoted = false;
        // The first saved fused fix on a familiar network explains its own award.
        // Progress and the observation can arrive in the same frame or in successive ones.
        const Topic award = (earned & FusedTrail) && model.lastUpdate == ObservationUpdate::FirstFused
                            ? Topic::KnownFused : Topic::Award;
        if (award == Topic::KnownFused && speaking_ && topic_ == award) linePriority_ = 3;
        else request(award, 3);
    }
    if (career && now.tour > before.tour) { cheer = true; promoted = false; request(Topic::Rebirth, 3); }
    // A level is cheered. A new rank on its own is received at attention.
    if (cheer && !fieldRoutine_) { stir(); start(promoted ? Gag::Salute : Gag::Cheer); }
    if (career && now.cosmetic != before.cosmetic && now.cosmetic < 8)
        request(static_cast<Topic>(static_cast<int>(Topic::LookClassic) + now.cosmetic), 2);

    if (now.gpsFresh != before.gpsFresh && sinceGpsLine_ > 45000 && chance(60)) {
        sinceGpsLine_ = 0;
        request(now.gpsFresh ? Topic::GpsBack : Topic::GpsLost, 1, 8000);
    }
    if (positionTopic_ == Topic::DeadReckoning && previousPosition != positionTopic_ && chance(50))
        request(Topic::DeadReckoning, 1, 8000);
    if (now.timeValid && !before.timeValid && chance(60)) request(Topic::ClockSet, 1, 8000);
    if (now.usbHost && !before.usbHost && sinceUsbLine_ > 60000 && chance(70)) {
        sinceUsbLine_ = 0;
        request(Topic::Usb, 1, 8000);
    }
    if (now.minuteOfDay >= 0 && before.minuteOfDay >= 0 && now.minuteOfDay != before.minuteOfDay) {
        for (size_t i = 0; i < ClockLineCount; ++i) {
            if (ClockLines[i].hour * 60 + ClockLines[i].minute == now.minuteOfDay) {
                clockText_ = ClockLines[i].text;
                request(Topic::Clock, 2, 20000);
            }
        }
    }
    // Each warning is given once. A reading that hovers at a threshold does not repeat it.
    if (now.batteryBand == 4) {
        if (lowWarned_) request(Topic::PowerBack, 2);
        lowWarned_ = criticalWarned_ = false;
    } else if (now.batteryBand == 3) criticalWarned_ = false;
    else if (now.batteryBand == 1 && !criticalWarned_) {
        criticalWarned_ = lowWarned_ = true;
        request(Topic::CriticalBattery, 3);
    } else if (now.batteryBand == 2 && !lowWarned_) {
        lowWarned_ = true;
        request(Topic::LowBattery, 3);
    }
    if (now.speedBand != before.speedBand) {
        if (now.speedBand > before.speedBand) {
            stir();
            if (now.speedBand == 3) request(Topic::Ludicrous, 2, 6000);
            else if (now.speedBand == 2) request(Topic::Fast, 2, 6000);
            else if (sinceMoveLine_ > 40000) { sinceMoveLine_ = 0; request(Topic::Move, 2, 6000); }
        } else if (!now.speedBand && movedMs_ > 20000 && chance(70)) request(Topic::Stop, 2, 6000);
        if (!now.speedBand) said88_ = false;
    }
    // 88 miles an hour.
    if (kph >= 141.0f && kph < 142.5f && !said88_) { said88_ = true; request(Topic::EightyEight, 3, 5000); }
    if (now.uptimeBand > before.uptimeBand)
        request(static_cast<Topic>(static_cast<int>(Topic::Uptime30) + now.uptimeBand - 1), 1, 30000);
}
} // namespace warhog::ui
