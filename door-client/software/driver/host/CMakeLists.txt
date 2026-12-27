# Host build of the door client's protocol code (packet framing, CRC and
# message payload decoding) for unit tests and libFuzzer targets.
#   cmake -S host -B build-host -DCMAKE_CXX_COMPILER=clang++ -DDOOR_SANITIZE=ON
#   cmake --build build-host && ctest --test-dir build-host --output-on-failure
#   cmake -S host -B build-fuzz -DCMAKE_CXX_COMPILER=clang++ -DDOOR_FUZZ=ON
#   cmake -S host -B build-cov -DCMAKE_CXX_COMPILER=g++ -DDOOR_COVERAGE=ON   (gcov data for gcovr)
cmake_minimum_required(VERSION 3.16)
project(door_client_host CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(DOOR_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
option(DOOR_FUZZ "Build libFuzzer targets (clang only)" OFF)
option(DOOR_COVERAGE "Build with gcov line coverage instrumentation (gcc)" OFF)

set(SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../src)
set(FUZZ_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../fuzz)

add_compile_options(-Wall -Wextra -Werror -g)
if(DOOR_SANITIZE OR DOOR_FUZZ)
  add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined -fno-sanitize-recover=all)
endif()
if(DOOR_COVERAGE)
  add_compile_options(--coverage -O0)
  add_link_options(--coverage)
endif()
if(DOOR_FUZZ)
  # Coverage instrumentation for the library code the targets exercise.
  add_compile_options(-fsanitize=fuzzer-no-link)
endif()

add_library(door_protocol STATIC
  ${SRC_DIR}/packetqueue.cpp
  ${SRC_DIR}/framing.cpp
  ${SRC_DIR}/messages.cpp)
target_include_directories(door_protocol PUBLIC ${SRC_DIR})

enable_testing()
add_executable(protocol_tests test_protocol.cpp)
target_link_libraries(protocol_tests PRIVATE door_protocol)
add_test(NAME protocol_tests COMMAND protocol_tests)

if(DOOR_FUZZ)
  foreach(target fuzz_frame_decoder fuzz_packet_roundtrip fuzz_messages)
    add_executable(${target} ${FUZZ_DIR}/${target}.cpp)
    target_link_libraries(${target} PRIVATE door_protocol)
    target_compile_options(${target} PRIVATE -fsanitize=fuzzer)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer)
  endforeach()
endif()
