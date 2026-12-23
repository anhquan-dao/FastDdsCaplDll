#include "DdsBridge.h"
#include "FallbackCatalog.h"

#include <fastdds/dds/domain/DomainParticipant.hpp>
#include <fastdds/dds/domain/DomainParticipantFactory.hpp>
#include <fastdds/dds/domain/DomainParticipantListener.hpp>
#include <fastdds/dds/builtin/topic/PublicationBuiltinTopicData.hpp>
#include <fastdds/dds/core/status/IncompatibleQosStatus.hpp>
#include <fastdds/dds/core/status/SubscriptionMatchedStatus.hpp>
#include <fastdds/dds/core/status/SampleRejectedStatus.hpp>
#include <fastdds/dds/core/status/BaseStatus.hpp>
#include <fastdds/dds/subscriber/DataReader.hpp>
#include <fastdds/dds/subscriber/DataReaderListener.hpp>
#include <fastdds/dds/subscriber/SampleInfo.hpp>
#include <fastdds/dds/subscriber/Subscriber.hpp>
#include <fastdds/dds/topic/Topic.hpp>
#include <fastdds/dds/topic/TypeSupport.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicData.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicDataFactory.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicPubSubType.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicType.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicTypeBuilder.hpp>
#include <fastdds/dds/xtypes/dynamic_types/DynamicTypeBuilderFactory.hpp>
#include <fastdds/dds/xtypes/type_representation/TypeObject.hpp>
#include <fastdds/dds/xtypes/utils.hpp>
#include <fastdds/rtps/common/SerializedPayload.hpp>
#include <fastdds/rtps/writer/WriterDiscoveryStatus.hpp>
#include <fastdds/utils/IPLocator.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <deque>
#include <filesystem>
#include <iomanip>
#include <iterator>
#include <mutex>
#include <map>
#include <set>
#include <sstream>
#include <utility>
#ifdef _WIN32
#include <Windows.h>
#endif

namespace fd = eprosima::fastdds::dds;
namespace rtps = eprosima::fastdds::rtps;
namespace xtypes = eprosima::fastdds::dds::xtypes;

namespace sdv::dds_bridge {
namespace {

std::string quote(const std::string& value) {
  std::ostringstream out;
  out << '"';
  for (unsigned char c : value) {
    switch (c) {
      case '"': out << "\\\""; break;
      case '\\': out << "\\\\"; break;
      case '\n': out << "\\n"; break;
      case '\r': out << "\\r"; break;
      case '\t': out << "\\t"; break;
      default:
        if (c < 0x20) {
          out << "\\u" << std::hex << std::setw(4) << std::setfill('0')
              << static_cast<int>(c) << std::dec;
        } else {
          out << static_cast<char>(c);
        }
    }
  }
  out << '"';
  return out.str();
}

std::string now_utc() {
  const auto now = std::chrono::system_clock::now();
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
      now.time_since_epoch()).count() % 1000;
  const auto tt = std::chrono::system_clock::to_time_t(now);
  std::tm tm{};
#ifdef _WIN32
  gmtime_s(&tm, &tt);
#else
  gmtime_r(&tt, &tm);
#endif
  std::ostringstream out;
  out << std::put_time(&tm, "%Y-%m-%dT%H:%M:%S") << '.'
      << std::setw(3) << std::setfill('0') << ms << 'Z';
  return out.str();
}

std::filesystem::path schema_directory() {
#ifdef _WIN32
  HMODULE module = nullptr;
  if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
      GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
      reinterpret_cast<LPCSTR>(&schema_directory), &module)) return {};
  char path[MAX_PATH];
  if (!GetModuleFileNameA(module, path, MAX_PATH)) return {};
  return std::filesystem::path(path).parent_path() / "fallback-schema";
#else
  return std::filesystem::current_path() / "fallback-schema";
#endif
}

fd::DynamicType::_ref_type load_fallback_type(
    const std::string& topic_name, const std::string& discovered_type,
    std::string& error) {
  const auto directory = schema_directory();
  for (const auto& entry : kFallbackTopics) {
    if (entry.topic != topic_name) continue;
    const std::string xml_type = entry.type;
    if (!discovered_type.empty() && discovered_type != xml_type) {
      error = "discovered type " + discovered_type + " differs from XML type " + xml_type;
      return {};
    }
    const auto idl = directory / entry.idl;
    if (!std::filesystem::is_regular_file(idl)) {
      error = "fallback IDL not found: " + idl.string();
      return {};
    }
    fd::DynamicTypeBuilder::_ref_type builder;
    const auto parse_result = fd::DynamicTypeBuilderFactory::get_instance()
        ->for_each_type_w_uri(idl.string(), {},
            [&builder, &xml_type](fd::DynamicTypeBuilder::_ref_type candidate) {
              if (candidate && candidate->get_name() == xml_type) builder = candidate;
              return true;
            });
    if (parse_result != fd::RETCODE_OK || !builder) {
      error = "Fast DDS could not parse generated IDL for " + xml_type;
      return {};
    }
    auto type = builder->build();
    if (!type) error = "Fast DDS could not build XML type " + xml_type;
    else if (type->get_name() != xml_type || type->get_member_count() != entry.members) {
      error = "parsed fallback type is incomplete: " + std::string(type->get_name());
      return {};
    }
    return type;
  }
  error = "topic is not in the fallback XML: " + topic_name;
  return {};
}

}  // namespace

struct Bridge::Impl final : fd::DomainParticipantListener {
  mutable std::mutex mutex;
  std::deque<Record> records;
  std::uint64_t next_sequence = 1;
  std::string selected_topic;
  std::string current_status = "stopped";
  std::uint32_t domain = 30;
  fd::DomainParticipant* participant = nullptr;
  fd::DomainParticipant* discovery_participant = nullptr;
  std::map<std::string, std::vector<WriterInfo>> discovered;
  fd::Subscriber* subscriber = nullptr;
  fd::Topic* topic = nullptr;
  fd::DataReader* reader = nullptr;
  fd::TypeSupport type_support;
  fd::DynamicType::_ref_type dynamic_type;
  std::atomic<int> matched_writers{0};

  void emit(const std::string& json) {
    std::lock_guard<std::mutex> lock(mutex);
    if (records.size() == 1024) {
      records.pop_front();
      current_status = "reader queue overflow";
    }
    records.push_back({next_sequence++, json});
  }

  void status_event(const std::string& event, const std::string& detail) {
    std::string topic_name;
    {
      std::lock_guard<std::mutex> lock(mutex);
      current_status = event + ": " + detail;
      topic_name = selected_topic;
    }
    emit("{\"event\":" + quote(event) + ",\"topic\":" +
         quote(topic_name) + ",\"detail\":" + quote(detail) + "}");
  }

  void on_data_writer_discovery(fd::DomainParticipant* discovered_on,
      rtps::WriterDiscoveryStatus discovery_status, const fd::PublicationBuiltinTopicData& info,
      bool& should_be_ignored) override {
    should_be_ignored = false;
    if (discovered_on == discovery_participant) {
      std::ostringstream guid_stream;
      guid_stream << info.guid;
      std::vector<WriterInfo> endpoints;
      if (discovery_status != rtps::WriterDiscoveryStatus::REMOVED_WRITER &&
          discovery_status != rtps::WriterDiscoveryStatus::IGNORED_WRITER) {
        std::set<std::string> addresses;
        for (const auto& locator : info.remote_locators.unicast) {
          if (locator.kind == LOCATOR_KIND_UDPv4 || locator.kind == LOCATOR_KIND_TCPv4)
            addresses.insert(eprosima::fastdds::rtps::IPLocator::toIPv4string(locator));
        }
        if (addresses.empty()) addresses.insert("");
        for (const auto& address : addresses)
          endpoints.push_back({info.topic_name.to_string(), info.type_name.to_string(),
                               guid_stream.str(), address});
      }
      std::lock_guard<std::mutex> lock(mutex);
      if (endpoints.empty()) discovered.erase(guid_stream.str());
      else discovered[guid_stream.str()] = std::move(endpoints);
      return;
    }
    if (discovered_on != participant || reader ||
        info.topic_name.to_string() != selected_topic) return;

    xtypes::TypeObject remote_type_object;
    const auto type_result = fd::DomainParticipantFactory::get_instance()
        ->type_object_registry().get_type_object(
            info.type_information.type_information.complete()
                .typeid_with_size().type_id(), remote_type_object);
    if (type_result == fd::RETCODE_OK) {
      auto builder = fd::DynamicTypeBuilderFactory::get_instance()
          ->create_type_w_type_object(remote_type_object);
      if (builder) dynamic_type = builder->build();
    } else {
      std::string error;
      dynamic_type = load_fallback_type(selected_topic, info.type_name.to_string(), error);
      if (!dynamic_type) {
        status_event("missing_type_information", error);
        return;
      }
      status_event("static_type_fallback", "loaded XML type " + info.type_name.to_string());
    }
    if (!dynamic_type) {
      status_event("type_error", "could not build discovered DDS type");
      return;
    }
    type_support = fd::TypeSupport(new fd::DynamicPubSubType(dynamic_type));
    if (type_support.register_type(participant) != fd::RETCODE_OK) {
      status_event("type_error", "could not register discovered DDS type");
      return;
    }
    topic = participant->create_topic(selected_topic, type_support.get_type_name(),
                                      fd::TOPIC_QOS_DEFAULT);
    subscriber = participant->create_subscriber(fd::SUBSCRIBER_QOS_DEFAULT);
    if (!topic || !subscriber) {
      status_event("reader_failure", "could not create topic or subscriber");
      return;
    }
    auto qos = fd::DATAREADER_QOS_DEFAULT;
    qos.reliability().kind = fd::RELIABLE_RELIABILITY_QOS;
    qos.durability().kind = fd::TRANSIENT_LOCAL_DURABILITY_QOS;
    qos.history().kind = fd::KEEP_LAST_HISTORY_QOS;
    qos.history().depth = 1;
    reader = subscriber->create_datareader(topic, qos, this);
    if (!reader) {
      status_event("reader_failure", "could not create dynamic reader");
      return;
    }
    status_event("reader_created", matched_writers.load() > 0
        ? "writer matched; waiting for data"
        : "waiting for matched writer and data");
  }

  void on_requested_incompatible_qos(fd::DataReader*,
      const fd::RequestedIncompatibleQosStatus&) override {
    status_event("qos_mismatch", "writer and reader QoS are incompatible");
  }

  void on_subscription_matched(fd::DataReader*,
      const fd::SubscriptionMatchedStatus& status) override {
    matched_writers = status.current_count;
    status_event("subscription_matched", std::to_string(status.current_count));
  }

  void on_sample_rejected(fd::DataReader*,
      const fd::SampleRejectedStatus& status) override {
    status_event("sample_rejected", "total=" + std::to_string(status.total_count) +
        " reason=" + std::to_string(static_cast<int>(status.last_reason)));
  }

  void on_sample_lost(fd::DataReader*,
      const fd::SampleLostStatus& status) override {
    status_event("sample_lost", "total=" + std::to_string(status.total_count));
  }

  void on_data_on_readers(fd::Subscriber* source) override {
    if (source == subscriber) source->notify_datareaders();
  }

  void on_data_available(fd::DataReader* source) override {
    status_event("data_available", "reader callback invoked");
    std::string topic_name;
    { std::lock_guard<std::mutex> lock(mutex); topic_name = selected_topic; }
    auto data = fd::DynamicDataFactory::get_instance()->create_data(dynamic_type);
    if (!data) {
      status_event("reader_failure", "could not allocate DynamicData");
      return;
    }
    fd::SampleInfo info;
    fd::ReturnCode_t take_result;
    unsigned sample_count = 0;
    while ((take_result = source->take_next_sample(&data, &info)) == fd::RETCODE_OK) {
      ++sample_count;
      std::ostringstream payload;
      if (info.valid_data && fd::json_serialize(
              data, fd::DynamicDataJsonFormat::EPROSIMA, payload) != fd::RETCODE_OK) {
        status_event("decode_failure", "DynamicData JSON serialization failed");
        continue;
      }
      emit("{\"topic\":" + quote(topic_name) +
           ",\"receive_time\":" + quote(now_utc()) +
           ",\"valid_data\":" + (info.valid_data ? "true" : "false") +
           ",\"data\":" + (info.valid_data ? payload.str() : "null") + "}");
    }
    if (sample_count == 0)
      status_event("take_failed", "take_next_sample returned " + std::to_string(take_result));
  }

  void destroy_participant() {
    if (!participant) return;
    participant->delete_contained_entities();
    fd::DomainParticipantFactory::get_instance()->delete_participant(participant);
    participant = nullptr;
    subscriber = nullptr;
    topic = nullptr;
    reader = nullptr;
    matched_writers = 0;
    dynamic_type.reset();
    type_support = fd::TypeSupport();
  }
};

Bridge::Bridge() : Bridge(true) {}
Bridge::Bridge(bool enable_discovery)
    : impl_(std::make_unique<Impl>()), discovery_enabled_(enable_discovery) {}
Bridge::~Bridge() { stop(); }

bool Bridge::start(std::uint32_t domain, std::string& error) {
  if (domain > 232) { error = "DDS domain must be between 0 and 232"; return false; }
  stop();
  domain_ = domain;
  impl_->domain = domain;
  if (discovery_enabled_) {
    impl_->discovery_participant = fd::DomainParticipantFactory::get_instance()
        ->create_participant(domain, fd::PARTICIPANT_QOS_DEFAULT, impl_.get());
    if (!impl_->discovery_participant) {
      error = "could not create DDS discovery participant";
      return false;
    }
  }
  impl_->status_event("started", "domain " + std::to_string(domain));
  return true;
}

bool Bridge::subscribe(const std::string& topic_name, std::string& error) {
  if (topic_name.empty()) { error = "topic name is empty"; return false; }
  extra_bridges_.clear();
  poll_cursor_ = 0;
  impl_->destroy_participant();
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->records.clear();
    impl_->selected_topic = topic_name;
  }
  impl_->participant = fd::DomainParticipantFactory::get_instance()
      ->create_participant(impl_->domain, fd::PARTICIPANT_QOS_DEFAULT, impl_.get());
  if (!impl_->participant) {
    error = "could not create DDS participant";
    impl_->status_event("discovery_failure", error);
    return false;
  }
  impl_->status_event("discovering", "waiting for writer; TypeObject or XML fallback will be used");
  return true;
}

bool Bridge::add_topic(const std::string& topic_name, std::string& error) {
  if (topic_name.empty()) { error = "topic name is empty"; return false; }
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->selected_topic == topic_name) return true;
  }
  if (extra_bridges_.find(topic_name) != extra_bridges_.end()) return true;
  if (subscription_count() == 0) return subscribe(topic_name, error);
  std::unique_ptr<Bridge> additional(new Bridge(false));
  if (!additional->start(domain_, error) || !additional->subscribe(topic_name, error))
    return false;
  extra_bridges_.emplace(topic_name, std::move(additional));
  return true;
}

bool Bridge::remove_topic(const std::string& topic_name) {
  if (topic_name.empty()) return false;
  bool primary = false;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    primary = impl_->selected_topic == topic_name;
  }
  if (primary) {
    impl_->destroy_participant();
    {
      std::lock_guard<std::mutex> lock(impl_->mutex);
      impl_->selected_topic.clear();
      impl_->records.clear();
    }
    poll_cursor_ = 0;
    return true;
  }
  const bool removed = extra_bridges_.erase(topic_name) != 0;
  if (removed) poll_cursor_ = 0;
  return removed;
}

std::uint32_t Bridge::subscription_count() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return static_cast<std::uint32_t>(extra_bridges_.size() + !impl_->selected_topic.empty());
}

bool Bridge::validate_fallback(const std::string& topic_name, std::string& error) {
  return static_cast<bool>(load_fallback_type(topic_name, "", error));
}

bool Bridge::decode_hex(const std::string& topic_name, const std::string& payload_hex,
                        std::string& decoded_json, std::string& error) {
  auto type = load_fallback_type(topic_name, "", error);
  if (!type) return false;
  if (payload_hex.size() % 2 != 0) {
    error = "payload hex must have an even number of digits";
    return false;
  }
  rtps::SerializedPayload_t payload(static_cast<uint32_t>(4 + payload_hex.size() / 2));
  payload.data[0] = 0;
  payload.data[1] = 1;  // CDR_LE representation identifier.
  payload.data[2] = 0;
  payload.data[3] = 0;
  for (size_t i = 0; i < payload_hex.size(); i += 2) {
    try {
      payload.data[4 + i / 2] = static_cast<uint8_t>(std::stoul(payload_hex.substr(i, 2), nullptr, 16));
    } catch (...) {
      error = "payload contains non-hex characters";
      return false;
    }
  }
  payload.length = static_cast<uint32_t>(4 + payload_hex.size() / 2);
  fd::DynamicPubSubType pubsub(type);
  void* raw = pubsub.create_data();
  if (!raw) {
    error = "could not allocate DynamicData";
    return false;
  }
  const bool decoded = pubsub.deserialize(payload, raw);
  if (decoded) {
    auto& data = *static_cast<fd::DynamicData::_ref_type*>(raw);
    std::ostringstream output;
    if (fd::json_serialize(data, fd::DynamicDataJsonFormat::EPROSIMA, output) == fd::RETCODE_OK)
      decoded_json = output.str();
    else error = "DynamicData JSON serialization failed";
  } else {
    error = "DynamicPubSubType could not deserialize CDR payload";
  }
  pubsub.delete_data(raw);
  return decoded && error.empty();
}

void Bridge::unsubscribe() {
  extra_bridges_.clear();
  poll_cursor_ = 0;
  impl_->destroy_participant();
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->records.clear();
    impl_->selected_topic.clear();
  }
  impl_->status_event("unsubscribed", "reader closed");
}

void Bridge::stop() {
  unsubscribe();
  if (impl_->discovery_participant) {
    fd::DomainParticipantFactory::get_instance()->delete_participant(impl_->discovery_participant);
    impl_->discovery_participant = nullptr;
  }
  std::lock_guard<std::mutex> lock(impl_->mutex);
  impl_->discovered.clear();
}

bool Bridge::try_pop(Record& record) {
  const auto sources = extra_bridges_.size() + 1;
  for (std::size_t offset = 0; offset < sources; ++offset) {
    const auto index = (poll_cursor_ + offset) % sources;
    if (index == 0) {
      std::lock_guard<std::mutex> lock(impl_->mutex);
      if (impl_->records.empty()) continue;
      record = std::move(impl_->records.front());
      impl_->records.pop_front();
    } else {
      auto child = extra_bridges_.begin();
      std::advance(child, index - 1);
      if (!child->second->try_pop(record)) continue;
    }
    poll_cursor_ = (index + 1) % sources;
    return true;
  }
  return false;
}

std::uint64_t Bridge::unread_count() const {
  std::uint64_t count = impl_->reader ? impl_->reader->get_unread_count() : 0;
  for (const auto& [name, child] : extra_bridges_) count += child->unread_count();
  return count;
}

std::string Bridge::status() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return impl_->current_status;
}

std::uint32_t Bridge::defined_topic_count() {
  return static_cast<std::uint32_t>(std::size(kFallbackTopics));
}

bool Bridge::defined_topic(std::uint32_t index, std::string& name, std::string& type) {
  if (index >= std::size(kFallbackTopics)) return false;
  name = kFallbackTopics[index].topic;
  type = kFallbackTopics[index].type;
  return true;
}

std::vector<WriterInfo> Bridge::discovered_writers(const std::string& ip) const {
  std::vector<WriterInfo> result;
  std::lock_guard<std::mutex> lock(impl_->mutex);
  for (const auto& [guid, endpoints] : impl_->discovered)
    for (const auto& endpoint : endpoints)
      if (ip.empty() || endpoint.ip == ip) result.push_back(endpoint);
  return result;
}

}  // namespace sdv::dds_bridge
