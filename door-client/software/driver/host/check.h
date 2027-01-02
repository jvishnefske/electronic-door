// The check helper shared by the door client's host tests: counts checks and reports failures with
// their source location; a test program's exit status comes from Report().
#ifndef DOOR_HOST_CHECK_H
#define DOOR_HOST_CHECK_H

#include <iostream>
#include <source_location>
#include <string_view>

struct Tally {
  int failures = 0;
  int checks = 0;
};

inline Tally& tally() {
  static Tally counts;
  return counts;
}

inline void Check(bool ok, const std::source_location& where = std::source_location::current()) {
  tally().checks++;
  if (!ok) {
    std::cout << where.file_name() << ':' << where.line() << ": FAILED\n";
    tally().failures++;
  }
}

// Prints the summary; returns the process exit status (0 when every check passed).
inline int Report(std::string_view what) {
  if (tally().failures != 0) {
    std::cout << tally().failures << " of " << tally().checks << " check(s) failed\n";
    return 1;
  }
  std::cout << "all " << tally().checks << ' ' << what << " checks passed\n";
  return 0;
}

#endif
