#pragma once

#include "cJSON.h"
#include <cmath>
#include <cstring>

namespace warhog::json {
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
