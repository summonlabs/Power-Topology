// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Readers take no lock. Beside a writer they open whole publications, in order, and nothing that
// happens between two of their reads is damage.

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "contract/store_kit.hpp"

using namespace dccp::power_topology;
using ptest::make_store;
using ptest::publish_number;
using ptest::reopen;
using ptest::Scratch;

PT_TEST(contract_readers, readers_beside_a_writer_open_whole_publications_in_order) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2, 2);
  auto writer = reopen(root, 2);
  PT_REQUIRE_OK(writer);
  std::atomic<bool> stop{false};
  std::atomic<int> looks{0};
  std::atomic<int> refused{0};
  std::atomic<int> recovered{0};
  std::atomic<int> back{0};
  std::vector<std::thread> readers;
  for (int index = 0; index < 3; ++index) {
    readers.emplace_back([&] {
      std::uint64_t newest = 0;
      while (!stop.load()) {
        auto store = ptest::open_store(root, StoreMode::ReadOnly);
        ++looks;
        if (!store.has_value()) {
          ++refused;
          continue;
        }
        recovered += store.value().open_state() == StoreOpenState::Reopened ? 0 : 1;
        const std::uint64_t head = store.value().info().value().head.value();
        back += head < newest ? 1 : 0;
        newest = head;
      }
    });
  }
  int failed = 0;
  for (int number = 3; number <= 90; ++number) {
    failed += publish_number(writer.value(), "m-" + std::to_string(number), number).has_value() ? 0 : 1;
  }
  while (looks.load() < 3) {
    std::this_thread::yield();
  }
  stop = true;
  for (std::thread& reader : readers) {
    reader.join();
  }
  if (refused.load() + recovered.load() + back.load() + failed != 0) {
    PT_FAIL(std::to_string(looks.load()) + " looks: " + std::to_string(refused.load()) + " refused, " +
            std::to_string(recovered.load()) + " called recovered, " + std::to_string(back.load()) +
            " older than before; " + std::to_string(failed) + " publications refused");
  }
}

PT_TEST(contract_readers, a_reader_changes_no_file) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  const auto files = [&] {
    std::string all;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(ptest::from_utf8(root))) {
      if (entry.is_regular_file()) {
        all += Scratch::utf8(entry.path()) + "=" + ptest::read_bytes(Scratch::utf8(entry.path())) + "\n";
      }
    }
    return all;
  };
  const std::string before = files();
  {
    auto store = ptest::open_store(root, StoreMode::ReadOnly);
    PT_REQUIRE_OK(store);
    PT_CHECK_OK(store.value().head());
    PT_CHECK_OK(store.value().history());
    PT_CHECK(store.value().verify().value().ok());
    PT_CHECK_OK(store.value().recover());
    PT_CHECK_ERROR(publish_number(store.value(), "m-3", 3), ErrorCode::StoreReadOnly);
  }
  PT_CHECK(files() == before);
}
