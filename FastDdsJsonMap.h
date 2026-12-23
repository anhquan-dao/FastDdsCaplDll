#pragma once

#include <stdint.h>

#ifdef _WIN32
#ifdef FASTDDS_JSON_MAP_EXPORTS
#define FASTDDS_JSON_MAP_API __declspec(dllexport)
#else
#define FASTDDS_JSON_MAP_API __declspec(dllimport)
#endif
#else
#define FASTDDS_JSON_MAP_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void* FastDdsJsonMapHandle;

// Accepts a complete bridge record or a payload object. Returns null for
// invalid JSON or a non-object root. Strings and keys are UTF-8.
FASTDDS_JSON_MAP_API FastDdsJsonMapHandle FastDdsJsonMapCreate(const char* json_utf8);
FASTDDS_JSON_MAP_API void FastDdsJsonMapDestroy(FastDdsJsonMapHandle handle);
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapCount(FastDdsJsonMapHandle handle);

// Returns required capacity including NUL, or 0 for an invalid handle/index.
// Copies only when capacity is sufficient. Results remain stable until Destroy.
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapKey(
    FastDdsJsonMapHandle handle, uint32_t index, char* output, uint32_t capacity);
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapValue(
    FastDdsJsonMapHandle handle, uint32_t index, char* output, uint32_t capacity);
// Enum fields return the numeric value through Value and the symbolic name
// through EnumName. Returns 0 for a non-enum field.
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapEnumName(
    FastDdsJsonMapHandle handle, uint32_t index, char* output, uint32_t capacity);
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapFind(
    FastDdsJsonMapHandle handle, const char* key_utf8, char* output, uint32_t capacity);
// Bridge-record envelope fields; return 0 when absent. Capacity includes NUL.
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapTopic(
    FastDdsJsonMapHandle handle, char* output, uint32_t capacity);
FASTDDS_JSON_MAP_API uint32_t FastDdsJsonMapReceiveTime(
    FastDdsJsonMapHandle handle, char* output, uint32_t capacity);

#ifdef __cplusplus
}
#endif
