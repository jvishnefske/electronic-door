// Replays fuzz inputs through a libFuzzer target without libFuzzer: every file named on the command
// line, or found directly in a directory named there, is passed to LLVMFuzzerTestOneInput. A file
// ending in .hex holds the input as hex text (as the seeds in seeds/<target> with that extension do); any other file is the
// raw input. The host tests (host/CMakeLists.txt) run each target over seeds/<target> this way, so
// the seeds and the targets' oracles are checked on every build, with gcc and gcov too.
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace {

int HexDigit(char c) {
  constexpr std::string_view kDigits = "0123456789abcdef";
  const size_t digit = kDigits.find(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  return digit == std::string_view::npos ? -1 : static_cast<int>(digit);
}

// Hex text (whitespace ignored, as Python's bytes.fromhex) as bytes, or nothing if it isn't hex.
std::optional<std::vector<uint8_t>> FromHex(std::string_view text) {
  std::vector<uint8_t> bytes;
  int high = -1;
  for (char c : text) {
    if (std::isspace(static_cast<unsigned char>(c)) != 0) {
      continue;
    }
    const int digit = HexDigit(c);
    if (digit < 0) {
      return std::nullopt;
    }
    if (high < 0) {
      high = digit;
    } else {
      bytes.push_back(static_cast<uint8_t>(high * 16 + digit));
      high = -1;
    }
  }
  if (high >= 0) {
    return std::nullopt;
  }
  return bytes;
}

bool ReplayFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    std::cerr << "cannot read " << path << '\n';
    return false;
  }
  const std::string raw{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  std::vector<uint8_t> input(raw.begin(), raw.end());
  if (path.extension() == ".hex") {
    auto decoded = FromHex(raw);
    if (!decoded) {
      std::cerr << path << " is not hex text\n";
      return false;
    }
    input = std::move(*decoded);
  }
  // An empty vector's data() may be null; libFuzzer always passes a valid pointer.
  const uint8_t empty = 0;
  LLVMFuzzerTestOneInput(input.empty() ? &empty : input.data(), input.size());
  return true;
}

// Replays path, or every regular file directly in it if it is a directory; returns the number replayed.
size_t ReplayPath(const std::filesystem::path& path, bool& ok) {
  if (!std::filesystem::is_directory(path)) {
    ok = ReplayFile(path) && ok;
    return 1;
  }
  size_t replayed = 0;
  for (const auto& entry : std::filesystem::directory_iterator(path)) {
    if (entry.is_regular_file()) {
      ok = ReplayFile(entry.path()) && ok;
      ++replayed;
    }
  }
  return replayed;
}

}  // namespace

int main(int argc, char** argv) {
  size_t replayed = 0;
  bool ok = true;
  for (std::string_view arg : std::vector<std::string_view>(argv + 1, argv + argc)) {
    replayed += ReplayPath(std::filesystem::path(arg), ok);
  }
  std::cout << "replayed " << replayed << " input(s)\n";
  return ok && replayed > 0 ? 0 : 1;
}
