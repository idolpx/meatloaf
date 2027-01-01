// Host stub: http.cpp queries JSON answers, which no test here asks for.
#pragma once
#include <cstddef>

struct cJSON;
inline cJSON *cJSON_ParseWithLength(const char *, size_t) { return nullptr; }
inline void cJSON_Delete(cJSON *) {}
inline bool cJSON_IsString(const cJSON *) { return false; }
inline char *cJSON_GetStringValue(const cJSON *) { return nullptr; }
inline char *cJSON_PrintUnformatted(const cJSON *) { return nullptr; }
