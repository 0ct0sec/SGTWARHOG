#pragma once

#include "warhog/device/json_fields.hpp"
#include <cstring>
#include <string>

// The public WiGLE schema and its official Android response model are the
// contract, not an HTTP status alone. https://api.wigle.net/swagger.json
namespace warhog::wigle {

inline cJSON* parse(const std::string& text) {
    // cJSON exposes strings as C strings; reject encoded NUL instead of
    // accepting a truncated transaction identity or configuration value.
    if (text.empty() || text.size() > 16384 || text.find("\\u0000") != std::string::npos) return nullptr;
    const char* end = nullptr;
    cJSON* doc = cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, &end, true);
    if (!doc || end != text.c_str() + text.size() || !cJSON_IsObject(doc)) {
        cJSON_Delete(doc);
        return nullptr;
    }
    return doc;
}

inline bool validTransaction(const char* id) {
    // The durable receipt format reserves "-" for an absent transaction.
    if (!id || !*id || std::strcmp(id, "-") == 0 || std::strlen(id) > 90) return false;
    for (; *id; ++id) {
        if (!((*id >= 'a' && *id <= 'z') || (*id >= 'A' && *id <= 'Z') ||
              (*id >= '0' && *id <= '9') || *id == '-' || *id == '_')) return false;
    }
    return true;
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
            if (cJSON_IsString(id) && validTransaction(id->valuestring)) {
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
    if (!validTransaction(transaction.c_str()) ||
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
