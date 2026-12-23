#pragma once

#include <stdint.h>

#ifdef _WIN32
#ifdef FASTDDS_BRIDGE_EXPORTS
#define DDS_BRIDGE_API __declspec(dllexport)
#else
#define DDS_BRIDGE_API __declspec(dllimport)
#endif
#else
#define DDS_BRIDGE_API
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef void* DdsBridgeHandle;

// Returns null only on allocation failure. Pass the same handle to destroy.
DDS_BRIDGE_API DdsBridgeHandle DdsBridgeCreate(void);
DDS_BRIDGE_API void DdsBridgeDestroy(DdsBridgeHandle handle);
DDS_BRIDGE_API int DdsBridgeStart(DdsBridgeHandle handle, uint32_t domain);
DDS_BRIDGE_API int DdsBridgeSubscribe(DdsBridgeHandle handle, const char* topic_utf8);
// Add/remove one topic without disturbing other monitored topics.
DDS_BRIDGE_API int DdsBridgeAddTopic(DdsBridgeHandle handle, const char* topic_utf8);
DDS_BRIDGE_API int DdsBridgeRemoveTopic(DdsBridgeHandle handle, const char* topic_utf8);
DDS_BRIDGE_API uint32_t DdsBridgeSubscriptionCount(DdsBridgeHandle handle);
DDS_BRIDGE_API void DdsBridgeUnsubscribe(DdsBridgeHandle handle);

// 0 means no record; positive means bytes copied; negative means required
// capacity. A too-small buffer leaves the record pending. Output is UTF-8 and
// NUL terminated. Call with a sufficiently large buffer until drained.
DDS_BRIDGE_API int DdsBridgeNextRecord(DdsBridgeHandle handle,
                                       char* output, uint32_t capacity);

#ifdef __cplusplus
}
#endif
