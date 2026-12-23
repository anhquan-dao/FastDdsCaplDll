#pragma once

#include <cstdint>
#include <memory>
#include <map>
#include <string>
#include <vector>

namespace sdv::dds_bridge {

struct Record {
  std::uint64_t sequence = 0;
  std::string json;
};

struct WriterInfo {
  std::string topic;
  std::string type;
  std::string guid;
  std::string ip;
};

class Bridge {
 public:
  Bridge();
  ~Bridge();
  Bridge(const Bridge&) = delete;
  Bridge& operator=(const Bridge&) = delete;

  bool start(std::uint32_t domain, std::string& error);
  bool subscribe(const std::string& topic_name, std::string& error);
  bool add_topic(const std::string& topic_name, std::string& error);
  bool remove_topic(const std::string& topic_name);
  std::uint32_t subscription_count() const;
  bool validate_fallback(const std::string& topic_name, std::string& error);
  bool decode_hex(const std::string& topic_name, const std::string& payload_hex,
                  std::string& decoded_json, std::string& error);
  void unsubscribe();
  void stop();
  bool try_pop(Record& record);
  std::uint64_t unread_count() const;
  std::string status() const;
  static std::uint32_t defined_topic_count();
  static bool defined_topic(std::uint32_t index, std::string& name, std::string& type);
  std::vector<WriterInfo> discovered_writers(const std::string& ip) const;

 private:
  explicit Bridge(bool enable_discovery);
  struct Impl;
  std::unique_ptr<Impl> impl_;
  std::map<std::string, std::unique_ptr<Bridge>> extra_bridges_;
  std::uint32_t domain_ = 30;
  std::size_t poll_cursor_ = 0;
  bool discovery_enabled_ = true;
};

}  // namespace sdv::dds_bridge
