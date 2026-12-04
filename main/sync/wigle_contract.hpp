#pragma once

#include "warhog/device/json_fields.hpp"
#include "warhog/upload_receipt.hpp"
#include <cstring>
#include <string>

// The public WiGLE schema and its official Android response model are the
// contract, not an HTTP status alone. https://api.wigle.net/swagger.json
namespace warhog::wigle {

constexpr size_t MaxResponseBytes = 16 * 1024;
inline cJSON* parse(const std::string& text) {
    return json::parseObject(text, MaxResponseBytes);
}

enum class Result { Unknown, Rejected, Accepted };
struct UploadReceipt {
    Result result = Result::Unknown;
    std::string transaction;
};

inline UploadReceipt uploadReceipt(int httpStatus, bool bodyComplete,
                                   const std::string& text) {
    UploadReceipt receipt;
    // A gateway/request timeout remains ambiguous even though 408 is a 4xx.
    if (httpStatus >= 400 && httpStatus < 500 && httpStatus != 408) {
        receipt.result = Result::Rejected;
        return receipt;
    }
    if (httpStatus != 200 || !bodyComplete) return receipt;
    cJSON* doc = parse(text);
    const cJSON* success = json::uniqueField(doc, "success");
    if (cJSON_IsFalse(success)) receipt.result = Result::Rejected;
    if (cJSON_IsTrue(success)) {
        const cJSON* results = json::uniqueField(doc, "results");
        const cJSON* ids = json::uniqueField(results, "transids");
        // One plain CSV is uploaded per request; multiple transaction entries
        // cannot be safely assigned to this local file.
        if (cJSON_IsArray(ids) && cJSON_GetArraySize(ids) == 1) {
            const cJSON* id = json::uniqueField(cJSON_GetArrayItem(ids, 0), "transId");
            if (cJSON_IsString(id) && id->valuestring && Receipt::validTransaction(id->valuestring)) {
                receipt.result = Result::Accepted;
                receipt.transaction = id->valuestring;
            }
        }
    }
    cJSON_Delete(doc);
    return receipt;
}

// Return a terminal state only for one unambiguous exact transaction match.
// D=processed, E=rejected. Pending/unknown results keep the durable P receipt.
inline char terminalState(const cJSON* document, const std::string& transaction) {
    if (!Receipt::validTransaction(transaction) ||
        !cJSON_IsTrue(json::uniqueField(document, "success"))) return 0;
    const cJSON* rows = json::uniqueField(document, "results");
    if (!cJSON_IsArray(rows)) return 0;
    unsigned matches = 0;
    char terminal = 0;
    for (const cJSON* row = rows->child; row; row = row->next) {
        const cJSON* id = json::uniqueField(row, "transid");
        const cJSON* state = json::uniqueField(row, "status");
        // Do not discard an ambiguous row and then treat a second row as the
        // sole match. A duplicate transid field could conceal this same ID.
        if (!cJSON_IsString(id) || !id->valuestring ||
            !cJSON_IsString(state) || !state->valuestring) return 0;
        if (transaction != id->valuestring) continue;
        ++matches;
        if (std::strcmp(state->valuestring, "D") == 0 || std::strcmp(state->valuestring, "E") == 0) {
            terminal = state->valuestring[0];
        }
    }
    return matches == 1 ? terminal : 0;
}

} // namespace warhog::wigle
