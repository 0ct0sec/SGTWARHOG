#include "sync/wigle_client.hpp"
#include "sync/wigle_contract.hpp"
#include "warhog/config.hpp"
#include "warhog/journal_store.hpp"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "mbedtls/base64.h"
#include <algorithm>
#include <climits>
#include <cstdio>

namespace warhog::wigle {
namespace {
std::string auth(const Config &c) {
    auto plain = c.apiName + ":" + c.apiToken;
    unsigned char encoded[512];
    size_t n = 0;
    if (mbedtls_base64_encode(encoded, sizeof(encoded), &n, (const unsigned char *)plain.data(),
                              plain.size()) != 0)
        return {};
    return "Basic " + std::string((char *)encoded, n);
}
std::string response(esp_http_client_handle_t h) {
    std::string out;
    char buf[512];
    int n;
    while ((n = esp_http_client_read(h, buf, sizeof(buf))) > 0) {
        if (out.size() + size_t(n) > MaxResponseBytes)
            return {};
        out.append(buf, size_t(n));
    }
    if (n < 0 || !esp_http_client_is_complete_data_received(h))
        return {};
    return out;
}
bool writeAll(esp_http_client_handle_t h, const char *p, size_t n) {
    while (n) {
        int sent = esp_http_client_write(h, p, int(std::min(n, size_t(4096))));
        if (sent <= 0)
            return false;
        p += sent;
        n -= sent;
    }
    return true;
}
struct Http {
    esp_http_client_handle_t h = nullptr;
    Http(const char *url, const std::string &authorization) {
        esp_http_client_config_t cfg{};
        cfg.url = url;
        cfg.crt_bundle_attach = esp_crt_bundle_attach;
        cfg.timeout_ms = 15000;
        cfg.disable_auto_redirect = true;
        cfg.buffer_size = 2048;
        cfg.buffer_size_tx = 1024;
        h = esp_http_client_init(&cfg);
        if (h && (esp_http_client_set_header(h, "Authorization", authorization.c_str()) != ESP_OK ||
                  esp_http_client_set_header(h, "Accept", "application/json") != ESP_OK)) {
            esp_http_client_cleanup(h);
            h = nullptr;
        }
    }
    ~Http() {
        if (h)
            esp_http_client_cleanup(h);
    }
};
bool upload(const Config &c, Store &store, const Batch &b, std::string &message,
            const NetworkObserver &observer) {
    const auto authorization = auth(c);
    if (authorization.empty()) {
        message = "CREDENTIAL FORMAT ERROR";
        return false;
    }
    std::string start;
    // Official schema: donate is optional, and 'on' is the opt-in value.
    if (c.donate)
        start = "------SGTWARHOGboundary1\r\nContent-Disposition: form-data; "
                "name=\"donate\"\r\n\r\non\r\n";
    start +=
        "------SGTWARHOGboundary1\r\nContent-Disposition: form-data; name=\"file\"; filename=\"" +
        b.name() + "\"\r\nContent-Type: text/csv\r\n\r\n";
    const std::string end = "\r\n------SGTWARHOGboundary1--\r\n";
    if (b.bytes > size_t(INT_MAX) - start.size() - end.size()) {
        message = "CSV TOO LARGE FOR UPLOAD";
        return false;
    }
    Http http("https://api.wigle.net/api/v2/file/upload", authorization);
    if (!http.h || esp_http_client_set_method(http.h, HTTP_METHOD_POST) != ESP_OK ||
        esp_http_client_set_header(http.h, "Content-Type",
                                   "multipart/form-data; boundary=----SGTWARHOGboundary1") != ESP_OK) {
        message = "UPLOAD SETUP FAILED / RETRY";
        return false;
    }
    FILE *f = fopen(store.path(b).c_str(), "rb");
    if (!f) {
        message = "CSV READ FAILED";
        return false;
    }
    // Opening the connection can send headers. Reserve the CSV immediately
    // before that call so local setup failures keep it eligible for the next sync.
    if (!store.beginUpload(b)) {
        fclose(f);
        message = store.error();
        return false;
    }
    bool ok = esp_http_client_open(http.h, int(start.size() + b.bytes + end.size())) == ESP_OK;
    if (ok)
        ok = writeAll(http.h, start.data(), start.size());
    char buf[2048];
    size_t n, total = 0;
    while (ok && (n = fread(buf, 1, sizeof(buf), f))) {
        ok = writeAll(http.h, buf, n);
        total += n;
    }
    if (ferror(f) || total != b.bytes)
        ok = false;
    fclose(f);
    if (ok)
        ok = writeAll(http.h, end.data(), end.size());
    int status = 0;
    std::string body;
    if (ok) {
        observer.report("WAITING FOR UPLOAD RECEIPT");
        ok = esp_http_client_fetch_headers(http.h) >= 0;
        if (ok) {
            status = esp_http_client_get_status_code(http.h);
            body = response(http.h);
        }
    }
    const auto decision = uploadReceipt(status, ok && !body.empty(), body);
    Receipt receipt;
    if (decision.result == Result::Accepted) {
        receipt.state = 'P';
        receipt.transaction = decision.transaction;
        message = "ACCEPTED / PROCESSING";
    } else if (decision.result == Result::Rejected) {
        receipt.state = 'E';
        message = status == 401 || status == 403 ? "WIGLE CREDENTIALS REJECTED"
                  : status == 429                ? "WIGLE RATE LIMITED"
                                                 : "WIGLE REJECTED FILE";
    } else {
        receipt.state = 'U';
        message = "UPLOAD UNKNOWN / CHECK ACCOUNT";
    }
    if (!store.saveReceipt(b, receipt)) {
        message = "RECEIPT SAVE FAILED";
        return false;
    }
    return receipt.state == 'P';
}
bool reconcile(const Config &c, Store &store, std::vector<UploadBatch> &queue, std::string &message,
               const NetworkObserver &observer) {
    if (std::none_of(queue.begin(), queue.end(),
                     [](const UploadBatch &item) { return item.receipt.state == 'P'; }))
        return true;
    message = "ACCEPTED / PROCESSING";
    const auto authorization = auth(c);
    constexpr int pageSize = 10; // Full server rows must fit the 16 KiB body bound.
    for (int start = 0; start < 200; start += pageSize) {
        char progress[40];
        snprintf(progress, sizeof(progress), "CHECKING RECEIPTS / PAGE %d", start / pageSize + 1);
        observer.report(progress);
        // WiGLE 'pageend' is a count from offset, not an ending index.
        char url[160];
        snprintf(url, sizeof(url),
                 "https://api.wigle.net/api/v2/file/transactions?pagestart=%d&pageend=%d", start,
                 pageSize);
        Http http(url, authorization);
        if (!http.h || esp_http_client_open(http.h, 0) != ESP_OK ||
            esp_http_client_fetch_headers(http.h) < 0) {
            message = "RECEIPT CHECK FAILED";
            return false;
        }
        if (esp_http_client_get_status_code(http.h) != 200) {
            message = "RECEIPT CHECK FAILED";
            return false;
        }
        const auto body = response(http.h);
        cJSON *doc = parse(body);
        auto *rows = json::uniqueField(doc, "results");
        if (!cJSON_IsTrue(json::uniqueField(doc, "success")) || !cJSON_IsArray(rows)) {
            cJSON_Delete(doc);
            message = "RECEIPT RESPONSE INVALID";
            return false;
        }
        int count = cJSON_GetArraySize(rows);
        bool unresolved = false;
        for (auto &item : queue) {
            auto &r = item.receipt;
            if (r.state != 'P')
                continue;
            const char terminal = terminalState(doc, r.transaction);
            if (terminal) {
                r.state = terminal;
                if (!store.saveReceipt(item.batch, r)) {
                    message = "RECEIPT SAVE FAILED";
                    cJSON_Delete(doc);
                    return false;
                }
                message =
                    r.state == 'D' ? "WIGLE PROCESSING CONFIRMED" : "WIGLE PROCESSING REJECTED";
            }
            if (r.state == 'P')
                unresolved = true;
        }
        cJSON_Delete(doc);
        if (!unresolved || count < pageSize)
            break;
    }
    return true;
}
} // namespace

SyncResult synchronizeBatches(const Config &c, Store &store, const NetworkObserver &observer) {
    SyncResult out;
    out.message = "NO NEW GEOREFERENCED FILES";
    observer.report("READING UPLOAD RECEIPTS");
    std::vector<UploadBatch> queue;
    if (!store.uploadQueue(queue)) {
        out.message = "SD BATCH READ FAILED";
        return out;
    }
    if (!store.preserveUploadHistory(queue)) {
        out.message = store.error();
        return out;
    }
    if (!reconcile(c, store, queue, out.message, observer))
        return out;
    unsigned accepted = 0;
    bool needsReview = false;
    for (const auto &item : queue) {
        if (item.receipt.state == 'N') {
            if (accepted >= 4)
                continue;
            char progress[40];
            snprintf(progress, sizeof(progress), "UPLOADING CSV / FILE %u", accepted + 1);
            observer.report(progress);
            if (!upload(c, store, item.batch, out.message, observer))
                return out;
            ++accepted;
        } else if (item.receipt.state == 'S' || item.receipt.state == 'U' ||
                   item.receipt.state == 'E')
            needsReview = true;
    }
    if (needsReview)
        out.message = accepted ? "ACCEPTED / REVIEW RECEIPTS" : "RECEIPTS NEED ACCOUNT REVIEW";
    return out;
}
} // namespace warhog::wigle
