#include "DdsBridgeC.h"
#include "DdsBridge.h"

#include <cstring>
#include <new>
#include <string>

namespace {
struct Handle {
  sdv::dds_bridge::Bridge bridge;
  std::string pending;
};
}

extern "C" {
DdsBridgeHandle DdsBridgeCreate(void) { return new (std::nothrow) Handle(); }
void DdsBridgeDestroy(DdsBridgeHandle handle) { delete static_cast<Handle*>(handle); }
int DdsBridgeStart(DdsBridgeHandle handle, uint32_t domain) {
  if (!handle) return -1;
  std::string error;
  return static_cast<Handle*>(handle)->bridge.start(domain, error) ? 0 : -2;
}
int DdsBridgeSubscribe(DdsBridgeHandle handle, const char* topic_utf8) {
  if (!handle || !topic_utf8) return -1;
  auto* state = static_cast<Handle*>(handle);
  state->pending.clear();
  std::string error;
  return state->bridge.subscribe(topic_utf8, error) ? 0 : -2;
}
int DdsBridgeAddTopic(DdsBridgeHandle handle, const char* topic_utf8) {
  if (!handle || !topic_utf8) return -1;
  std::string error;
  return static_cast<Handle*>(handle)->bridge.add_topic(topic_utf8, error) ? 0 : -2;
}
int DdsBridgeRemoveTopic(DdsBridgeHandle handle, const char* topic_utf8) {
  if (!handle || !topic_utf8) return -1;
  auto* state = static_cast<Handle*>(handle);
  if (state->pending.find(std::string("\"topic\":\"") + topic_utf8 + "\"") != std::string::npos)
    state->pending.clear();
  return state->bridge.remove_topic(topic_utf8) ? 0 : -2;
}
uint32_t DdsBridgeSubscriptionCount(DdsBridgeHandle handle) {
  return handle ? static_cast<Handle*>(handle)->bridge.subscription_count() : 0;
}
void DdsBridgeUnsubscribe(DdsBridgeHandle handle) {
  if (!handle) return;
  auto* state = static_cast<Handle*>(handle);
  state->bridge.unsubscribe();
  state->pending.clear();
}
int DdsBridgeNextRecord(DdsBridgeHandle handle, char* output, uint32_t capacity) {
  if (!handle) return -1;
  auto* state = static_cast<Handle*>(handle);
  if (state->pending.empty()) {
    sdv::dds_bridge::Record record;
    if (!state->bridge.try_pop(record)) return 0;
    state->pending = std::move(record.json);
  }
  if (capacity < state->pending.size() + 1)
    return -static_cast<int>(state->pending.size() + 1);
  if (!output) return -1;
  std::memcpy(output, state->pending.data(), state->pending.size());
  output[state->pending.size()] = 0;
  const auto size = static_cast<int>(state->pending.size());
  state->pending.clear();
  return size;
}
}
