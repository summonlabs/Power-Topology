// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// The runnable programs of examples/: they hold, and they remove nothing that is not theirs.

#include <string>
#include <vector>

#include "contract/run_program.hpp"
#include "contract/scratch.hpp"
#include "store_support.hpp"
#include "test_framework.hpp"
#include "test_support.hpp"

namespace {

ptest::Finished run(const ptest::Scratch& scratch, const std::string& program,
                    const std::vector<std::string>& arguments) {
  ptest::Program started(scratch, program, arguments, ptest::Scratch::utf8(scratch.path()));
  return started.finish();
}

void check_holds(const ptest::Finished& finished) {
  PT_CHECK_EQ(finished.code, 0);
  PT_CHECK(finished.out.find("[FAIL]") == std::string::npos);
  PT_CHECK(finished.out.find("  OK: ") != std::string::npos);
}

// A folder with somebody's file in it is refused and stays as it was.
void check_leaves_foreign_files(const std::string& program) {
  ptest::Scratch scratch;
  std::filesystem::create_directories(scratch.path() / "records" / "2026");
  PT_REQUIRE(ptest::write_bytes(scratch.file("records/notes.txt"), "mine"));
  PT_REQUIRE(ptest::write_bytes(scratch.file("records/2026/january.txt"), "mine too"));
  PT_CHECK_EQ(run(scratch, program, {"records"}).code, 1);
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("records/notes.txt")), std::string("mine"));
  PT_CHECK_EQ(ptest::read_bytes(scratch.file("records/2026/january.txt")), std::string("mine too"));
}

// So does the store of somebody else.
void check_leaves_foreign_store(const std::string& program) {
  ptest::Scratch scratch;
  {
    auto store = ptest::create_store(scratch.file("site"));
    PT_REQUIRE_OK(store);
    PT_REQUIRE_OK(ptest::publish_document(store.value(), "base", ptest::reference_document()));
    PT_REQUIRE(store.value().close().has_value());
  }
  PT_CHECK_EQ(run(scratch, program, {"site"}).code, 1);
  const auto store = ptest::open_store(scratch.file("site"), dccp::power_topology::StoreMode::ReadOnly);
  PT_REQUIRE_OK(store);
  PT_CHECK_EQ(store.value().store_id().str(), std::string("test-store-1"));
  PT_CHECK_OK(store.value().head());
}

}  // namespace

PT_TEST(contract_examples, every_example_holds_and_can_be_repeated) {
  ptest::Scratch scratch;
  for (int count = 0; count < 2; ++count) {
    check_holds(run(scratch, PROGRAM_EXAMPLE_DUAL_FEED, {}));
    check_holds(run(scratch, PROGRAM_EXAMPLE_TIE_LOOP, {}));
    check_holds(run(scratch, PROGRAM_EXAMPLE_STALE_UPDATE, {}));
    check_holds(run(scratch, PROGRAM_EXAMPLE_DURABLE_STORE, {}));
    check_holds(run(scratch, PROGRAM_EXAMPLE_DURABLE_STORE, {"site"}));
    check_holds(run(scratch, PROGRAM_EXAMPLE_STALE_UPDATE, {"site"}));
  }
}

PT_TEST(contract_examples, durable_store_leaves_foreign_files_alone) {
  check_leaves_foreign_files(PROGRAM_EXAMPLE_DURABLE_STORE);
}

PT_TEST(contract_examples, stale_update_leaves_foreign_files_alone) {
  check_leaves_foreign_files(PROGRAM_EXAMPLE_STALE_UPDATE);
}

PT_TEST(contract_examples, durable_store_leaves_a_foreign_store_alone) {
  check_leaves_foreign_store(PROGRAM_EXAMPLE_DURABLE_STORE);
}

PT_TEST(contract_examples, stale_update_leaves_a_foreign_store_alone) {
  check_leaves_foreign_store(PROGRAM_EXAMPLE_STALE_UPDATE);
}
