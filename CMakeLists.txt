cmake_minimum_required(VERSION 3.20)
project(FastDdsBridge LANGUAGES CXX)

find_package(fastdds 3 REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

# JSON record-to-field-map helper is independent of Fast DDS and CANoe.
add_library(FastDdsJsonMap SHARED FastDdsJsonMap.cpp)
target_compile_features(FastDdsJsonMap PRIVATE cxx_std_17)
target_compile_definitions(FastDdsJsonMap PRIVATE FASTDDS_JSON_MAP_EXPORTS)
target_include_directories(FastDdsJsonMap PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(FastDdsJsonMap PRIVATE nlohmann_json::nlohmann_json)

# The core has no CANoe or CAPL dependency and can be used by any C++ client.
add_library(FastDdsBridgeCore STATIC DdsBridge.cpp)
target_compile_features(FastDdsBridgeCore PUBLIC cxx_std_17)
target_include_directories(FastDdsBridgeCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(FastDdsBridgeCore PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/fallback-schema")
target_link_libraries(FastDdsBridgeCore PUBLIC fastdds)
set_target_properties(FastDdsBridgeCore PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Portable C ABI for a standalone DLL, independent of Vector's SDK.
add_library(FastDdsBridge SHARED DdsBridgeC.cpp)
target_compile_features(FastDdsBridge PRIVATE cxx_std_17)
target_compile_definitions(FastDdsBridge PRIVATE FASTDDS_BRIDGE_EXPORTS)
target_link_libraries(FastDdsBridge PRIVATE FastDdsBridgeCore)

add_executable(FastDdsBridgeCli DdsBridgeCli.cpp)
target_link_libraries(FastDdsBridgeCli PRIVATE FastDdsBridgeCore)
target_link_libraries(FastDdsBridgeCli PRIVATE nlohmann_json::nlohmann_json)

option(BUILD_CAPL_ADAPTER "Build the optional CANoe CAPL DLL" OFF)
if(BUILD_CAPL_ADAPTER)
  if(NOT WIN32 OR NOT VECTOR_CAPLDLL_SDK_DIR OR
     NOT EXISTS "${VECTOR_CAPLDLL_SDK_DIR}/Includes/cdll.h")
    message(FATAL_ERROR "CAPL adapter requires Windows and VECTOR_CAPLDLL_SDK_DIR")
  endif()
  add_library(FastDdsCaplDll SHARED FastDdsCaplDll.cpp)
  target_compile_features(FastDdsCaplDll PRIVATE cxx_std_17)
  target_compile_definitions(FastDdsCaplDll PRIVATE USECDLL_FEATURE _BUILDNODELAYERDLL)
  target_include_directories(FastDdsCaplDll PRIVATE "${VECTOR_CAPLDLL_SDK_DIR}/Includes")
  target_include_directories(FastDdsCaplDll PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/fallback-schema")
  target_link_libraries(FastDdsCaplDll PRIVATE FastDdsBridgeCore FastDdsJsonMap)
endif()
