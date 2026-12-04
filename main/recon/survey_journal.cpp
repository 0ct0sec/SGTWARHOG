#include "runtime.hpp"
#include "warhog/journal_store.hpp"
#include "warhog/survey_engine.hpp"
#include <algorithm>

namespace warhog::recon {
void Runtime::surveyActivity(bool radioReady, bool paused) {
    Lock l(modelMutex);
    model.radioReady = radioReady;
    model.activity = !radioReady ? ui::Activity::RadioError
                     : paused    ? ui::Activity::Paused
                                 : ui::Activity::Surveying;
    model.scanning = radioReady && !paused;
    model.uploadBusy = false;
}
void Runtime::networkProgress(const char *message) {
    Lock l(modelMutex);
    copyText(model.uploadStatus, message);
}
ExportOutcome Runtime::runExport(Store &store, uint64_t lastSequence, ExportReport &report,
                                 bool manual) {
    const auto outcome =
        store.exportBatches(lastSequence, &report) ? report.outcome : ExportOutcome::Failed;
    Lock l(modelMutex);
    if (!model.reducedMotion) {
        auto &feedback = manual ? model.manualExport : model.backgroundExport;
        if (!manual)
            ++feedback.attempt;
        feedback.outcome = outcome;
        feedback.updatedMs = nowMs();
    }
    return outcome;
}
bool Runtime::exportCsv(Store &store, uint64_t lastSequence, bool manual) {
    ExportReport report;
    const auto outcome = runExport(store, lastSequence, report, manual);
    char written[32];
    const char *message = "JOURNAL EMPTY / NO CSV";
    switch (outcome) {
    case ExportOutcome::Failed:
        status(store.error().c_str());
        networkProgress(store.error().c_str());
        return false;
    case ExportOutcome::Written:
        snprintf(written, sizeof(written), "%zu CSV FILE%s SAVED", report.filesWritten,
                 report.filesWritten == 1 ? "" : "S");
        message = written;
        break;
    case ExportOutcome::UpToDate:
        message = "CSV FILES UP TO DATE";
        break;
    case ExportOutcome::NoEligibleRows:
        message = "NO NEW ROWS WITH GPS AND UTC";
        break;
    case ExportOutcome::EmptyJournal:
        break;
    }
    if (manual)
        status(message);
    networkProgress(message);
    return true;
}
void Runtime::updateModel(const SurveyEngine &engine, const Store &store) {
    const auto &p = engine.progress();
    Lock l(modelMutex);
    model.storageReady = store.ready();
    model.journalCountsValid = store.journalLoaded();
    model.ledgerFull = engine.ledgerFull();
    model.level = p.level();
    model.levelPercent = p.levelPercent();
    model.networks24 = p.totalNetworks - p.networks5G;
    model.networks5 = p.networks5G;
    model.geotagged = p.geoNetworks;
    model.observations = uint32_t(std::min(engine.observationCount(), uint64_t(UINT32_MAX)));
    model.reincarnations = uint16_t(std::min(p.reincarnations, uint32_t(UINT16_MAX)));
    model.achievements = p.achievements;
    model.unlockedCosmetics = p.cosmetics;
    model.selectedCosmetic = p.selectedCosmetic;
    copyText(model.title, p.title());
    copyText(model.storageStatus, store.ready()           ? "SD JOURNAL OK"
                                  : store.error().empty() ? "INSERT SD AND REBOOT"
                                                          : store.error().c_str());
}
void Runtime::receiptCounts(const Store &store) {
    std::vector<UploadBatch> queue;
    const bool readable = store.uploadQueue(queue);
    uint32_t pending = 0, processing = 0, review = 0, done = 0;
    for (const auto &item : queue) {
        const auto &r = item.receipt;
        if (r.state == 'D')
            ++done;
        else if (r.state == 'N')
            ++pending;
        else if (r.state == 'P')
            ++processing;
        else
            ++review;
    }
    Lock l(modelMutex);
    model.queuedFiles = pending;
    model.processingFiles = processing;
    model.reviewFiles = review;
    model.uploadedFiles = done;
    model.receiptCountsValid = readable;
    if (!readable)
        copyText(model.uploadStatus, "SD EXPORTS UNAVAILABLE");
}
} // namespace warhog::recon
