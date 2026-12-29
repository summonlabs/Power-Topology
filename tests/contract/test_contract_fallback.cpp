// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// A file that cannot be read right now is no damaged file: nothing is adopted in its place.

#include <string>
#include <thread>

#include "contract/store_kit.hpp"

using namespace dccp::power_topology;
using ptest::generation_file;
using ptest::make_store;
using ptest::publish_number;
using ptest::reopen;
using ptest::Scratch;

#if defined(_WIN32)
PT_TEST(contract_fallback, a_moment_of_somebody_else_is_waited_out) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  for (const std::string& path : {root + "/manifest", root + "/floor", generation_file(scratch, "store", 2)}) {
    ptest::Held held(path, 0);
    std::thread closer([&held] {
      Sleep(15);
      held.release();
    });
    auto store = reopen(root);
    closer.join();
    PT_REQUIRE_OK(store);
    PT_CHECK_EQ(store.value().open_state(), StoreOpenState::Reopened);
    PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{2});
  }
}

PT_TEST(contract_fallback, a_file_that_stays_closed_refuses_the_open_and_costs_no_publication) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  for (const std::string& path : {generation_file(scratch, "store", 2), root + "/manifest"}) {
    {
      ptest::Held held(path, 0);
      PT_CHECK(!reopen(root).has_value());
    }
    PT_CHECK(!std::filesystem::exists(ptest::from_utf8(root + "/quarantine")));
    auto store = reopen(root);
    PT_REQUIRE_OK(store);
    PT_CHECK_EQ(store.value().open_state(), StoreOpenState::Reopened);
    PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{2});
  }
}

PT_TEST(contract_fallback, a_publication_waits_for_somebody_who_looks_at_a_record) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 1);
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  ptest::Held held(root + "/idem/" + scratch.names("store/idem").front(), 0);
  std::thread closer([&held] {
    Sleep(15);
    held.release();
  });
  auto replay = publish_number(store.value(), "m-1", 1);
  closer.join();
  PT_REQUIRE_OK(replay);
  PT_CHECK(replay.value().replayed);
}
#endif

PT_TEST(contract_fallback, a_missing_generation_is_damage_and_is_recovered) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  PT_REQUIRE(std::filesystem::remove(ptest::from_utf8(generation_file(scratch, "store", 2))));
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  PT_CHECK_EQ(store.value().open_state(), StoreOpenState::Recovered);
  PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{1});
}
