# Host build of the door client's protocol code (packet framing, CRC and
# message payload decoding) for unit tests and libFuzzer targets.
#   cmake -S host -B build-host -DCMAKE_CXX_COMPILER=clang++ -DDOOR_SANITIZE=ON
#   cmake --build build-host && ctest --test-dir build-host --output-on-failure
#   cmake -S host -B build-fuzz -DCMAKE_CXX_COMPILER=clang++ -DDOOR_FUZZ=ON
#   cmake -S host -B build-cov -DCMAKE_CXX_COMPILER=g++ -DDOOR_COVERAGE=ON   (gcov data for gcovr)
cmake_minimum_required(VERSION 3.16)
project(door_client_host CXX)

set(CMAKE_CXX_STANDARD 23)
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

# The rest of the firmware (src/main.cpp and the modules it drives, and the PN532 library it
# reads cards with) built against host stand-ins for the Arduino core and libraries
# (fake_arduino/include), with a simulated PN532 on SPI (fake_arduino/pn532_sim). The stand-ins
# exist only in this test build; the firmware itself is compiled unchanged.
set(LIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../lib)
add_library(door_firmware STATIC
  ${SRC_DIR}/main.cpp
  ${SRC_DIR}/audio.cpp
  ${SRC_DIR}/config.cpp
  ${SRC_DIR}/lcd.cpp
  ${SRC_DIR}/reader.cpp
  ${SRC_DIR}/ring.cpp
  ${SRC_DIR}/rs485.cpp
  ${SRC_DIR}/strike.cpp
  ${SRC_DIR}/superserial.cpp
  ${SRC_DIR}/packetqueue.cpp
  ${SRC_DIR}/framing.cpp
  ${SRC_DIR}/messages.cpp
  ${LIB_DIR}/PN532_SPI/PN532.cpp
  ${LIB_DIR}/PN532_SPI/PN532_SPI.cpp
  fake_arduino/fake_arduino.cpp)
# The vendored PN532 library is built as shipped: clang's warning about it (a variable read only by
# debug output, which is compiled out) is shown but does not fail the build.
set_source_files_properties(${LIB_DIR}/PN532_SPI/PN532.cpp ${LIB_DIR}/PN532_SPI/PN532_SPI.cpp
  PROPERTIES COMPILE_OPTIONS "-Wno-error")
target_compile_definitions(door_firmware PUBLIC ARDUINO=10813)
target_include_directories(door_firmware PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/fake_arduino/include
  ${CMAKE_CURRENT_SOURCE_DIR}/fake_arduino
  ${SRC_DIR}
  ${LIB_DIR}/PN532_SPI)

add_executable(firmware_tests test_firmware.cpp fake_arduino/pn532_sim.cpp)
target_link_libraries(firmware_tests PRIVATE door_firmware)
add_test(NAME firmware_tests COMMAND firmware_tests)

add_executable(fake_arduino_tests test_fake_arduino.cpp)
target_link_libraries(fake_arduino_tests PRIVATE door_firmware)
add_test(NAME fake_arduino_tests COMMAND fake_arduino_tests)

add_executable(ndef_tests test_ndef.cpp fake_arduino/pn532_sim.cpp)
target_link_libraries(ndef_tests PRIVATE door_firmware)
add_test(NAME ndef_tests COMMAND ndef_tests)

# The same NDEF test against the full vendored PN532 library in lib/PN532, whose PN532.cpp is a
# second copy of the one in lib/PN532_SPI.
add_library(pn532_full STATIC
  ${LIB_DIR}/PN532/PN532.cpp
  ${LIB_DIR}/PN532_SPI/PN532_SPI.cpp
  fake_arduino/fake_arduino.cpp)
set_source_files_properties(${LIB_DIR}/PN532/PN532.cpp PROPERTIES COMPILE_OPTIONS "-Wno-error")
target_compile_definitions(pn532_full PUBLIC ARDUINO=10813)
target_include_directories(pn532_full PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/fake_arduino/include
  ${CMAKE_CURRENT_SOURCE_DIR}/fake_arduino
  ${LIB_DIR}/PN532
  ${LIB_DIR}/PN532_SPI)
add_executable(ndef_tests_full test_ndef.cpp fake_arduino/pn532_sim.cpp)
target_link_libraries(ndef_tests_full PRIVATE pn532_full)
add_test(NAME ndef_tests_full COMMAND ndef_tests_full)

if(DOOR_FUZZ)
  foreach(target fuzz_frame_decoder fuzz_packet_roundtrip fuzz_messages)
    add_executable(${target} ${FUZZ_DIR}/${target}.cpp)
    target_link_libraries(${target} PRIVATE door_protocol)
    target_compile_options(${target} PRIVATE -fsanitize=fuzzer)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer)
  endforeach()
else()
  # Without libFuzzer, each target is linked with fuzz/replay_main.cpp and replays its seeds as a
  # test, so the seeds and the targets' oracles are checked (and measured) on every host build.
  foreach(target fuzz_frame_decoder fuzz_packet_roundtrip fuzz_messages)
    add_executable(${target}_replay ${FUZZ_DIR}/${target}.cpp ${FUZZ_DIR}/replay_main.cpp)
    target_link_libraries(${target}_replay PRIVATE door_protocol)
    add_test(NAME ${target}_seeds COMMAND ${target}_replay ${FUZZ_DIR}/seeds/${target})
  endforeach()
  # The replay driver's own cases: a single raw file, and its failures on a missing file, text that is
  # not hex, an odd number of hex digits and a directory with no inputs.
  set(REPLAY_CASES ${CMAKE_CURRENT_BINARY_DIR}/replay-cases)
  file(MAKE_DIRECTORY ${REPLAY_CASES}/empty)
  file(WRITE ${REPLAY_CASES}/raw "raw bytes")
  file(WRITE ${REPLAY_CASES}/not-hex.hex "zz")
  file(WRITE ${REPLAY_CASES}/odd.hex "7e 0")
  add_test(NAME replay_raw_file COMMAND fuzz_frame_decoder_replay ${REPLAY_CASES}/raw)
  add_test(NAME replay_missing_file COMMAND fuzz_frame_decoder_replay ${REPLAY_CASES}/missing)
  add_test(NAME replay_not_hex COMMAND fuzz_frame_decoder_replay ${REPLAY_CASES}/not-hex.hex)
  add_test(NAME replay_odd_hex COMMAND fuzz_frame_decoder_replay ${REPLAY_CASES}/odd.hex)
  add_test(NAME replay_no_inputs COMMAND fuzz_frame_decoder_replay ${REPLAY_CASES}/empty)
  set_tests_properties(replay_missing_file replay_not_hex replay_odd_hex replay_no_inputs PROPERTIES WILL_FAIL TRUE)
endif()
