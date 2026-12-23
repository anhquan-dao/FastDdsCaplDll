#include "DdsBridge.h"
#include "FallbackFieldCatalog.h"
#include "FastDdsJsonMap.h"
#include <cdll.h>
#include <VIA.h>
#include <VIA_CDLL.h>

#include <cstdint>
#include <cstring>
#include <iterator>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace {
std::mutex mutex;
sdv::dds_bridge::Bridge bridge;
std::string pending;
FastDdsJsonMapHandle field_map = nullptr;
std::vector<sdv::dds_bridge::WriterInfo> writer_snapshot;

int32_t copy_text(const std::string& value, uint32_t capacity, uint8_t* output) {
  const auto required = static_cast<int32_t>(value.size() + 1);
  if (output && capacity >= static_cast<uint32_t>(required))
    std::memcpy(output, value.c_str(), required);
  return required;
}
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsStart(int32_t domain) {
  if (domain < 0 || domain > 232) return -1;
  std::lock_guard<std::mutex> lock(mutex);
  std::string error;
  return bridge.start(static_cast<std::uint32_t>(domain), error) ? 0 : -2;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsSelectTopic(uint32_t length,
                                                  const uint8_t* topic) {
  if (!topic || !length || length > 1024) return -1;
  std::lock_guard<std::mutex> lock(mutex);
  pending.clear();
  std::string error;
  return bridge.subscribe(std::string(reinterpret_cast<const char*>(topic), length),
                          error) ? 0 : -2;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsAddTopic(uint32_t length,
                                               const uint8_t* topic) {
  if (!topic || !length || length > 1024) return -1;
  std::lock_guard<std::mutex> lock(mutex);
  std::string error;
  return bridge.add_topic(std::string(reinterpret_cast<const char*>(topic), length),
                          error) ? 0 : -2;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsRemoveTopic(uint32_t length,
                                                  const uint8_t* topic) {
  if (!topic || !length || length > 1024) return -1;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string name(reinterpret_cast<const char*>(topic), length);
  if (pending.find("\"topic\":\"" + name + "\"") != std::string::npos)
    pending.clear();
  return bridge.remove_topic(name) ? 0 : -2;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsSubscriptionCount() {
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<int32_t>(bridge.subscription_count());
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsDiscardRecord() {
  std::lock_guard<std::mutex> lock(mutex);
  if (pending.empty()) return 0;
  pending.clear();
  return 1;
}

void CAPLEXPORT CAPLPASCAL FastDdsUnsubscribe() {
  std::lock_guard<std::mutex> lock(mutex);
  bridge.unsubscribe();
  pending.clear();
}

void CAPLEXPORT CAPLPASCAL FastDdsStop() {
  std::lock_guard<std::mutex> lock(mutex);
  bridge.stop();
  pending.clear();
  writer_snapshot.clear();
  FastDdsJsonMapDestroy(field_map);
  field_map = nullptr;
}

// 0: no record; >0: bytes copied; negative: required buffer capacity.
// A too-small buffer does not consume the record.
int32_t CAPLEXPORT CAPLPASCAL FastDdsNextRecord(uint32_t capacity,
                                                 uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  if (pending.empty()) {
    sdv::dds_bridge::Record record;
    if (!bridge.try_pop(record)) return 0;
    pending = std::move(record.json);
  }
  if (capacity < pending.size() + 1) return -static_cast<int32_t>(pending.size() + 1);
  if (!output) return -1;
  std::memcpy(output, pending.data(), pending.size());
  output[pending.size()] = 0;
  const auto size = static_cast<int32_t>(pending.size());
  pending.clear();
  return size;
}

// CAPL cannot call the standalone C ABI directly; keep one map for the
// current record and expose indexed field access through the CAPL DLL table.
int32_t CAPLEXPORT CAPLPASCAL FastDdsJsonParse(uint32_t length,
                                               const uint8_t* json) {
  std::lock_guard<std::mutex> lock(mutex);
  FastDdsJsonMapDestroy(field_map);
  field_map = nullptr;
  if (!json || !length || length > 32768) return -1;
  const std::string record(reinterpret_cast<const char*>(json), length);
  // Status records have no DDS payload fields to display.
  if (record.find("\"data\":") == std::string::npos) return 0;
  field_map = FastDdsJsonMapCreate(record.c_str());
  return field_map ? static_cast<int32_t>(FastDdsJsonMapCount(field_map)) : -2;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsJsonKey(uint32_t index,
                                             uint32_t capacity,
                                             uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<int32_t>(FastDdsJsonMapKey(
      field_map, index, reinterpret_cast<char*>(output), capacity));
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsJsonValue(uint32_t index,
                                               uint32_t capacity,
                                               uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<int32_t>(FastDdsJsonMapValue(
      field_map, index, reinterpret_cast<char*>(output), capacity));
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsJsonEnumName(uint32_t index,
                                                  uint32_t capacity,
                                                  uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<int32_t>(FastDdsJsonMapEnumName(
      field_map, index, reinterpret_cast<char*>(output), capacity));
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsJsonTopic(uint32_t capacity, uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<int32_t>(FastDdsJsonMapTopic(
      field_map, reinterpret_cast<char*>(output), capacity));
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsJsonReceiveTime(uint32_t capacity, uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return static_cast<int32_t>(FastDdsJsonMapReceiveTime(
      field_map, reinterpret_cast<char*>(output), capacity));
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsTopicCount() {
  return static_cast<int32_t>(sdv::dds_bridge::Bridge::defined_topic_count());
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsTopicName(uint32_t index,
                                                uint32_t capacity, uint8_t* output) {
  std::string name, type;
  if (!sdv::dds_bridge::Bridge::defined_topic(index, name, type)) return 0;
  return copy_text(name, capacity, output);
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsTopicType(uint32_t index,
                                                uint32_t capacity, uint8_t* output) {
  std::string name, type;
  if (!sdv::dds_bridge::Bridge::defined_topic(index, name, type)) return 0;
  return copy_text(type, capacity, output);
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsTopicFieldCount(uint32_t topic_index) {
  if (topic_index >= std::size(kFallbackTopicFields)) return -1;
  return static_cast<int32_t>(kFallbackTopicFields[topic_index].count);
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsTopicFieldName(uint32_t topic_index,
                                                     uint32_t field_index,
                                                     uint32_t capacity,
                                                     uint8_t* output) {
  if (topic_index >= std::size(kFallbackTopicFields) ||
      field_index >= kFallbackTopicFields[topic_index].count) return 0;
  return copy_text(kFallbackFieldNames[kFallbackTopicFields[topic_index].start + field_index],
                   capacity, output);
}

// Count distinct discovered writer GUIDs for one XML-defined topic.
// The IP filter matches a writer's advertised IPv4 unicast locator.
int32_t CAPLEXPORT CAPLPASCAL FastDdsTopicWriterCount(uint32_t topic_index,
                                                      uint32_t ip_length,
                                                      const uint8_t* ip) {
  std::string name, type;
  if (!sdv::dds_bridge::Bridge::defined_topic(topic_index, name, type)) return -1;
  if (ip_length > 64 || (ip_length && !ip)) return -2;
  std::lock_guard<std::mutex> lock(mutex);
  const auto writers = bridge.discovered_writers(ip_length
      ? std::string(reinterpret_cast<const char*>(ip), ip_length) : std::string());
  std::set<std::string> guids;
  for (const auto& writer : writers)
    if (writer.topic == name) guids.insert(writer.guid);
  return static_cast<int32_t>(guids.size());
}

// Taking a snapshot keeps indices stable while discovery callbacks update the core.
// Empty IP selects all writers; nonempty IP matches an advertised unicast IP.
int32_t CAPLEXPORT CAPLPASCAL FastDdsWriterCount(uint32_t ip_length,
                                                  const uint8_t* ip) {
  if (ip_length > 64 || (ip_length && !ip)) return -1;
  std::lock_guard<std::mutex> lock(mutex);
  writer_snapshot = bridge.discovered_writers(ip_length
      ? std::string(reinterpret_cast<const char*>(ip), ip_length) : std::string());
  return static_cast<int32_t>(writer_snapshot.size());
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsWriterTopic(uint32_t index,
                                                  uint32_t capacity, uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return index < writer_snapshot.size() ? copy_text(writer_snapshot[index].topic, capacity, output) : 0;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsWriterType(uint32_t index,
                                                 uint32_t capacity, uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return index < writer_snapshot.size() ? copy_text(writer_snapshot[index].type, capacity, output) : 0;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsWriterGuid(uint32_t index,
                                                 uint32_t capacity, uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return index < writer_snapshot.size() ? copy_text(writer_snapshot[index].guid, capacity, output) : 0;
}

int32_t CAPLEXPORT CAPLPASCAL FastDdsWriterIp(uint32_t index,
                                               uint32_t capacity, uint8_t* output) {
  std::lock_guard<std::mutex> lock(mutex);
  return index < writer_snapshot.size() ? copy_text(writer_snapshot[index].ip, capacity, output) : 0;
}

CAPL_DLL_INFO4 g_table[] = {
  {CDLL_VERSION_NAME, (CAPL_FARCALL)CDLL_VERSION, "", "", CAPL_DLL_CDECL, 0xabcd, CDLL_EXPORT},
  {"FastDdsStart", (CAPL_FARCALL)FastDdsStart, "Fast DDS", "Start DDS domain", 'L', 1, "L", "", {"domain"}},
  {"FastDdsSelectTopic", (CAPL_FARCALL)FastDdsSelectTopic, "Fast DDS", "Select DDS topic", 'L', 2, "DB", "\000\001", {"length", "topic"}},
  {"FastDdsAddTopic", (CAPL_FARCALL)FastDdsAddTopic, "Fast DDS", "Add monitored DDS topic", 'L', 2, "DB", "\000\001", {"length", "topic"}},
  {"FastDdsRemoveTopic", (CAPL_FARCALL)FastDdsRemoveTopic, "Fast DDS", "Remove monitored DDS topic", 'L', 2, "DB", "\000\001", {"length", "topic"}},
  {"FastDdsSubscriptionCount", (CAPL_FARCALL)FastDdsSubscriptionCount, "Fast DDS", "Count monitored DDS topics", 'L', 0, "", "", {""}},
  {"FastDdsDiscardRecord", (CAPL_FARCALL)FastDdsDiscardRecord, "Fast DDS", "Discard oversized pending record", 'L', 0, "", "", {""}},
  {"FastDdsUnsubscribe", (CAPL_FARCALL)FastDdsUnsubscribe, "Fast DDS", "Close current reader", 'V', 0, "", "", {""}},
  {"FastDdsStop", (CAPL_FARCALL)FastDdsStop, "Fast DDS", "Stop DDS", 'V', 0, "", "", {""}},
  {"FastDdsNextRecord", (CAPL_FARCALL)FastDdsNextRecord, "Fast DDS", "Copy complete JSON record", 'L', 2, "DB", "\000\001", {"capacity", "output"}},
  {"FastDdsJsonParse", (CAPL_FARCALL)FastDdsJsonParse, "Fast DDS", "Flatten DDS record fields", 'L', 2, "DB", "\000\001", {"length", "json"}},
  {"FastDdsJsonKey", (CAPL_FARCALL)FastDdsJsonKey, "Fast DDS", "Copy flattened field key", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsJsonValue", (CAPL_FARCALL)FastDdsJsonValue, "Fast DDS", "Copy flattened field value", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsJsonEnumName", (CAPL_FARCALL)FastDdsJsonEnumName, "Fast DDS", "Copy enum name, or return 0 for non-enum", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsJsonTopic", (CAPL_FARCALL)FastDdsJsonTopic, "Fast DDS", "Copy record topic name", 'L', 2, "DB", "\000\001", {"capacity", "output"}},
  {"FastDdsJsonReceiveTime", (CAPL_FARCALL)FastDdsJsonReceiveTime, "Fast DDS", "Copy local reception time", 'L', 2, "DB", "\000\001", {"capacity", "output"}},
  {"FastDdsTopicCount", (CAPL_FARCALL)FastDdsTopicCount, "Fast DDS", "Count XML-defined topics", 'L', 0, "", "", {""}},
  {"FastDdsTopicName", (CAPL_FARCALL)FastDdsTopicName, "Fast DDS", "Copy XML topic name", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsTopicType", (CAPL_FARCALL)FastDdsTopicType, "Fast DDS", "Copy XML topic type", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsTopicFieldCount", (CAPL_FARCALL)FastDdsTopicFieldCount, "Fast DDS", "Count flattened fields in XML topic", 'L', 1, "D", "\000", {"topicIndex"}},
  {"FastDdsTopicFieldName", (CAPL_FARCALL)FastDdsTopicFieldName, "Fast DDS", "Copy flattened XML field name", 'L', 4, "DDDB", "\000\000\000\001", {"topicIndex", "fieldIndex", "capacity", "output"}},
  {"FastDdsTopicWriterCount", (CAPL_FARCALL)FastDdsTopicWriterCount, "Fast DDS", "Count discovered writers for XML topic", 'L', 3, "DDB", "\000\000\001", {"topicIndex", "ipLength", "ip"}},
  {"FastDdsWriterCount", (CAPL_FARCALL)FastDdsWriterCount, "Fast DDS", "Snapshot discovered writers by IP", 'L', 2, "DB", "\000\001", {"ipLength", "ip"}},
  {"FastDdsWriterTopic", (CAPL_FARCALL)FastDdsWriterTopic, "Fast DDS", "Copy discovered writer topic", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsWriterType", (CAPL_FARCALL)FastDdsWriterType, "Fast DDS", "Copy discovered writer type", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsWriterGuid", (CAPL_FARCALL)FastDdsWriterGuid, "Fast DDS", "Copy discovered writer GUID", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {"FastDdsWriterIp", (CAPL_FARCALL)FastDdsWriterIp, "Fast DDS", "Copy discovered writer IP", 'L', 3, "DDB", "\000\000\001", {"index", "capacity", "output"}},
  {0, 0}
};
CAPLEXPORT CAPL_DLL_INFO4* caplDllTable4 = g_table;

VIACLIENT(void) VIARegisterCDLL(VIACapl* service) { (void)service; }
