// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// The file and lock primitives under the store.

#include <string>
#include <thread>

#include "contract/store_kit.hpp"
#include "file_ops.hpp"

using namespace dccp::power_topology;
using ptest::Scratch;

PT_TEST(contract_files, a_file_is_read_whole_or_refused) {
  const Scratch scratch;
  const std::string path = scratch.file("data");
  PT_CHECK_ERROR(internal::read_file(path, 10), ErrorCode::StoreNotFound);
  PT_CHECK_OK(internal::write_file(path, "0123456789", true));
  PT_CHECK_EQ(internal::read_file(path, 10).value(), std::string("0123456789"));
  PT_CHECK_ERROR(internal::read_file(path, 9), ErrorCode::LimitExceeded);
  PT_CHECK_OK(internal::write_file(path, "", false));
  PT_CHECK(internal::read_file(path, 0).value().empty());
  PT_CHECK_ERROR(internal::read_file(scratch.file("."), 10), ErrorCode::PathTraversal);
  PT_CHECK_OK(internal::remove_file(path));
  PT_CHECK_OK(internal::remove_file(path));
  PT_CHECK(!internal::path_exists(path).value());
}

PT_TEST(contract_files, a_directory_behind_a_link_is_not_listed) {
  const Scratch scratch;
  std::filesystem::create_directories(ptest::from_utf8(scratch.file("target")));
  PT_REQUIRE(ptest::write_bytes(scratch.file("target/file"), "x"));
  if (!ptest::link_directory(scratch.file("link"), scratch.file("target"))) {
    ptest::note("this host makes no directory links");
    return;
  }
  PT_CHECK_ERROR(internal::list_directory(scratch.file("link")), ErrorCode::PathTraversal);
  PT_CHECK_EQ(internal::list_directory(scratch.file("target")).value().size(), std::size_t{1});
  std::filesystem::remove(ptest::from_utf8(scratch.file("link")));
}

#if defined(_WIN32)
PT_TEST(contract_files, a_file_somebody_looks_at_is_read_a_moment_later) {
  const Scratch scratch;
  const std::string path = scratch.file("data");
  PT_REQUIRE(ptest::write_bytes(path, "content"));
  for (int round = 0; round < 3; ++round) {
    ptest::Held held(path, 0);
    std::thread closer([&held] {
      Sleep(15);
      held.release();
    });
    const auto read = internal::read_file(path, 100);
    closer.join();
    PT_REQUIRE_OK(read);
    PT_CHECK_EQ(read.value(), std::string("content"));
  }
}
#endif

PT_TEST(contract_files, the_writer_lock_has_one_holder_and_is_given_back) {
  const Scratch scratch;
  const std::string path = scratch.file("lock");
  auto first = internal::FileLock::acquire(path, "first");
  PT_REQUIRE_OK(first);
  PT_CHECK_ERROR(internal::FileLock::acquire(path, "second"), ErrorCode::StoreLocked);
  internal::FileLock moved = std::move(first.value());
  PT_CHECK(moved.held());
  PT_CHECK_ERROR(internal::FileLock::acquire(path, "second"), ErrorCode::StoreLocked);
  PT_CHECK_OK(moved.release());
  PT_CHECK_OK(moved.release());
  PT_CHECK_OK(internal::FileLock::acquire(path, "third"));
  PT_CHECK_OK(internal::FileLock::acquire(path, "fourth"));
}

PT_TEST(contract_files, a_store_may_have_any_name) {
  const Scratch scratch;
  for (const char* name : {"plain", "with blank", "St\xc3\xb6rung \xe6\x9d\xb1\xe4\xba\xac", "a.b.c"}) {
    ptest::make_store(scratch.file(name), 2);
    auto store = ptest::open_store(scratch.file(name), StoreMode::ReadOnly);
    PT_REQUIRE_OK(store);
    PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{2});
    PT_CHECK(store.value().verify().value().ok());
  }
}
