#pragma once

#include "cJSON.h"
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

namespace warhog::json {
// Bound recursion before cJSON allocates a tree. The configuration and WiGLE
// schemas fit within eight nested objects/arrays. cJSON exposes C strings,
// so reject decoded NULs before they can truncate a field name or value.
inline cJSON* parseObject(const std::string& text, size_t maxBytes) {
    if (text.empty() || text.size() > maxBytes)
        return nullptr;
    bool inString = false;
    unsigned depth = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (!c)
            return nullptr;
        if (inString) {
            if (c == '\\' && i + 1 < text.size()) {
                if (text[++i] == 'u') {
                    // cJSON also decodes a malformed hex quartet as a NUL.
                    const auto digits = std::string_view(text).substr(i + 1, 4);
                    if (digits.size() != 4 || digits == "0000" ||
                        digits.find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos)
                        return nullptr;
                    i += 4;
                }
            } else if (c == '"') {
                inString = false;
            } else if (static_cast<unsigned char>(c) < 0x20) {
                return nullptr;
            }
        } else if (c == '"') {
            inString = true;
        } else if (c == '{' || c == '[') {
            if (++depth > 8)
                return nullptr;
        } else if (c == '}' || c == ']') {
            if (!depth)
                return nullptr;
            --depth;
        }
    }
    if (inString || depth)
        return nullptr;
    const char* end = nullptr;
    cJSON* root = cJSON_ParseWithLengthOpts(text.c_str(), text.size() + 1, &end, true);
    if (!cJSON_IsObject(root) || end != text.c_str() + text.size()) {
        cJSON_Delete(root);
        return nullptr;
    }
    return root;
}

inline const cJSON* uniqueField(const cJSON* object, const char* name) {
    if (!cJSON_IsObject(object)) return nullptr;
    const cJSON* found = nullptr;
    for (const cJSON* item = object->child; item; item = item->next) {
        if (item->string && std::strcmp(item->string, name) == 0) {
            if (found) return nullptr;
            found = item;
        }
    }
    return found;
}

inline bool unsignedInteger(const cJSON* value, unsigned minimum, unsigned maximum, unsigned& out) {
    if (!cJSON_IsNumber(value) || !std::isfinite(value->valuedouble) ||
        value->valuedouble < minimum || value->valuedouble > maximum ||
        std::floor(value->valuedouble) != value->valuedouble) return false;
    out = static_cast<unsigned>(value->valuedouble);
    return true;
}
} // namespace warhog::json
