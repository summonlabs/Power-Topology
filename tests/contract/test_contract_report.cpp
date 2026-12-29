// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// What README promises about the benchmark: it measures completed operations and cleans up after itself.

#include <cstddef>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "contract/run_program.hpp"
#include "contract/scratch.hpp"
#include "test_framework.hpp"

#ifdef PROGRAM_BENCHMARKS

namespace {

void check_completed(const ptest::Finished& finished) {
  PT_CHECK_EQ(finished.code, 0);
  std::size_t completed = 0;
  std::istringstream lines(finished.out);
  std::string line;
  while (std::getline(lines, line)) {
    if (line.rfind("BENCHMARK ", 0) == 0) {
      PT_CHECK(line.find(" evidence=REAL ") != std::string::npos);
      PT_CHECK(line.find("remove_failed") == std::string::npos);
      ++completed;
    }
  }
  PT_CHECK_EQ(completed, std::size_t{21});
}

ptest::Finished run(const ptest::Scratch& scratch, const std::vector<std::string>& arguments) {
  ptest::Program started(scratch, PROGRAM_BENCHMARKS, arguments, ptest::Scratch::utf8(scratch.path()));
  return started.finish();
}

}  // namespace

PT_TEST(contract_report, the_benchmark_completes_with_its_default_root) {
  ptest::Scratch scratch;
  check_completed(run(scratch, {}));
  PT_CHECK(!std::filesystem::exists(scratch.path() / "bench-out"));
}

PT_TEST(contract_report, the_benchmark_removes_nothing_but_its_own_stores) {
  ptest::Scratch scratch;
  std::filesystem::create_directories(scratch.path() / "records" / "pub-100-0");
  PT_REQUIRE(ptest::write_bytes(scratch.file("records/notes.txt"), "mine"));
  PT_REQUIRE(ptest::write_bytes(scratch.file("records/pub-100-0/notes.txt"), "mine too"));
  check_completed(run(scratch, {"--root", "records"}));
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("records/notes.txt")), std::string("mine"));
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("records/pub-100-0/notes.txt")), std::string("mine too"));
  PT_REQUIRE(std::filesystem::exists(scratch.path() / "records"));
  PT_CHECK_EQ(scratch.names("records").size(), std::size_t{2});
}

#endif
