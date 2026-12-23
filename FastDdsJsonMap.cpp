#include "FastDdsJsonMap.h"

#include <nlohmann/json.hpp>

#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <new>
#include <string>

namespace {
using Json = nlohmann::json;
using FieldMap = std::map<std::string, std::string>;
struct ParsedRecord {
  FieldMap fields;
  FieldMap enum_names;
  std::string topic;
  std::string receive_time;
};

std::string scalar_text(const Json& value) {
  return value.is_string() ? value.get<std::string>() : value.dump();
}

void flatten(const Json& value, const std::string& path, ParsedRecord& record) {
  if (value.is_object()) {
    const auto name = value.find("name");
    const auto number = value.find("value");
    if (!path.empty() && name != value.end() && name->is_string() &&
        number != value.end() && number->is_number() && value.size() == 2) {
      const auto enum_name = name->get<std::string>();
      const auto enum_value = number->dump();
      record.fields[path] = enum_value;
      record.enum_names[path] = enum_name;
      return;
    }
    if (value.empty() && !path.empty()) record.fields[path] = "{}";
    for (auto item = value.begin(); item != value.end(); ++item)
      flatten(item.value(), path.empty() ? item.key() : path + "::" + item.key(), record);
  } else if (value.is_array()) {
    if (value.empty() && !path.empty()) record.fields[path] = "[]";
    for (size_t i = 0; i < value.size(); ++i)
      flatten(value[i], path + "[" + std::to_string(i) + "]", record);
  } else if (!path.empty()) {
    record.fields[path] = scalar_text(value);
  }
}

uint32_t copy_text(const std::string& value, char* output, uint32_t capacity) {
  if (value.size() >= std::numeric_limits<uint32_t>::max()) return 0;
  const auto required = static_cast<uint32_t>(value.size() + 1);
  if (output && capacity >= required) std::memcpy(output, value.c_str(), required);
  return required;
}

ParsedRecord* checked(FastDdsJsonMapHandle handle) {
  return static_cast<ParsedRecord*>(handle);
}

}  // namespace

extern "C" FastDdsJsonMapHandle FastDdsJsonMapCreate(const char* json_utf8) {
  if (!json_utf8) return nullptr;
  try {
    const auto parsed = Json::parse(json_utf8);
    if (!parsed.is_object()) return nullptr;
    const Json& payload = parsed.contains("data") ? parsed["data"] : parsed;
    auto* record = new ParsedRecord();
    if (parsed.contains("data")) {
      if (parsed.contains("topic") && parsed["topic"].is_string())
        record->topic = parsed["topic"].get<std::string>();
      if (parsed.contains("receive_time") && parsed["receive_time"].is_string())
        record->receive_time = parsed["receive_time"].get<std::string>();
    }
    if (payload.is_object()) flatten(payload, "", *record);
    return record;
  } catch (...) {
    return nullptr;
  }
}

extern "C" void FastDdsJsonMapDestroy(FastDdsJsonMapHandle handle) {
  delete checked(handle);
}

extern "C" uint32_t FastDdsJsonMapCount(FastDdsJsonMapHandle handle) {
  const auto* record = checked(handle);
  return record && record->fields.size() <= std::numeric_limits<uint32_t>::max()
      ? static_cast<uint32_t>(record->fields.size()) : 0;
}

extern "C" uint32_t FastDdsJsonMapKey(
    FastDdsJsonMapHandle handle, uint32_t index, char* output, uint32_t capacity) {
  const auto* record = checked(handle);
  if (!record || index >= record->fields.size()) return 0;
  auto item = record->fields.begin();
  std::advance(item, index);
  return copy_text(item->first, output, capacity);
}

extern "C" uint32_t FastDdsJsonMapValue(
    FastDdsJsonMapHandle handle, uint32_t index, char* output, uint32_t capacity) {
  const auto* record = checked(handle);
  if (!record || index >= record->fields.size()) return 0;
  auto item = record->fields.begin();
  std::advance(item, index);
  return copy_text(item->second, output, capacity);
}

extern "C" uint32_t FastDdsJsonMapEnumName(
    FastDdsJsonMapHandle handle, uint32_t index, char* output, uint32_t capacity) {
  const auto* record = checked(handle);
  if (!record || index >= record->fields.size()) return 0;
  auto item = record->fields.begin();
  std::advance(item, index);
  const auto name = record->enum_names.find(item->first);
  return name == record->enum_names.end() ? 0 : copy_text(name->second, output, capacity);
}

extern "C" uint32_t FastDdsJsonMapFind(
    FastDdsJsonMapHandle handle, const char* key_utf8, char* output, uint32_t capacity) {
  const auto* record = checked(handle);
  if (!record || !key_utf8) return 0;
  const auto item = record->fields.find(key_utf8);
  return item == record->fields.end() ? 0 : copy_text(item->second, output, capacity);
}

extern "C" uint32_t FastDdsJsonMapTopic(
    FastDdsJsonMapHandle handle, char* output, uint32_t capacity) {
  const auto* record = checked(handle);
  return record && !record->topic.empty() ? copy_text(record->topic, output, capacity) : 0;
}

extern "C" uint32_t FastDdsJsonMapReceiveTime(
    FastDdsJsonMapHandle handle, char* output, uint32_t capacity) {
  const auto* record = checked(handle);
  return record && !record->receive_time.empty()
      ? copy_text(record->receive_time, output, capacity) : 0;
}
