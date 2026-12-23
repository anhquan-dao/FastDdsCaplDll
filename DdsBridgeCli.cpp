#include "DdsBridge.h"

#include <chrono>
#include <iostream>
#include <string>
#include <thread>
#include <nlohmann/json.hpp>

namespace {

void print_record(const std::string& record) {
  std::cout << record << std::endl;
  const auto parsed = nlohmann::json::parse(record, nullptr, false);
  if (!parsed.is_object() || !parsed.contains("data")) return;
  std::cout << "[DDS sample] topic=" << parsed.value("topic", "")
            << " receive_time=" << parsed.value("receive_time", "")
            << " valid_data=" << (parsed.value("valid_data", false) ? "true" : "false")
            << '\n';
  std::cout << parsed["data"].dump(2) << std::endl;
}

}  // namespace

int main(int argc, char** argv) {
  const bool diagnose = argc == 4 && std::string(argv[1]) == "--diagnose";
  if (argc == 4 && std::string(argv[1]) == "--decode-hex") {
    sdv::dds_bridge::Bridge bridge;
    std::string decoded, error;
    if (!bridge.decode_hex(argv[2], argv[3], decoded, error)) {
      std::cerr << error << '\n';
      return 1;
    }
    std::cout << decoded << std::endl;
    return 0;
  }
  if (argc == 3 && std::string(argv[1]) == "--print-record") {
    print_record(argv[2]);
    return 0;
  }
  if (argc == 3 && std::string(argv[1]) == "--validate-schema") {
    sdv::dds_bridge::Bridge bridge;
    std::string error;
    if (!bridge.validate_fallback(argv[2], error)) {
      std::cerr << error << '\n';
      return 1;
    }
    std::cout << "Fallback schema valid for " << argv[2] << '\n';
    return 0;
  }
  if (argc != 3 && !diagnose) {
    std::cerr << "Usage: FastDdsBridgeCli <domain> <DDS-topic-name> | --diagnose <domain> <DDS-topic-name> | --validate-schema <DDS-topic-name>\n";
    return 2;
  }
  std::uint32_t domain;
  try { domain = static_cast<std::uint32_t>(std::stoul(argv[diagnose ? 2 : 1])); }
  catch (...) { std::cerr << "Invalid DDS domain\n"; return 2; }
  sdv::dds_bridge::Bridge bridge;
  std::string error;
  if (!bridge.start(domain, error) || !bridge.subscribe(argv[diagnose ? 3 : 2], error)) {
    std::cerr << error << '\n';
    return 1;
  }
  auto next_diagnostic = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (true) {
    sdv::dds_bridge::Record record;
    if (bridge.try_pop(record)) print_record(record.json);
    else std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (diagnose && std::chrono::steady_clock::now() >= next_diagnostic) {
      std::cerr << "[DDS diagnostic] unread samples=" << bridge.unread_count() << std::endl;
      next_diagnostic += std::chrono::seconds(3);
    }
  }
}
