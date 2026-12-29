// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Creation, publication and what the store says about itself.

#include <fstream>
#include <string>
#include <vector>

#include "contract/store_kit.hpp"

using namespace dccp::power_topology;
using ptest::generation_file;
using ptest::make_store;
using ptest::new_store;
using ptest::options_for;
using ptest::publish_number;
using ptest::reopen;
using ptest::Scratch;

namespace {

bool has_finding(const VerifyReport& report, const std::string& code) {
  for (const VerifyFinding& finding : report.findings) {
    if (finding.code == code) {
      return true;
    }
  }
  return false;
}

}  // namespace

PT_TEST(contract_store, a_creation_looks_at_links_before_it_creates_anything) {
  const Scratch scratch;
  std::filesystem::create_directories(ptest::from_utf8(scratch.file("target")));
  if (!ptest::link_directory(scratch.file("link"), scratch.file("target"))) {
    ptest::note("this host makes no directory links");
    return;
  }
  PT_CHECK_ERROR(new_store(scratch.file("link/store")), ErrorCode::PathTraversal);
  PT_CHECK(scratch.names("target").empty());
  std::filesystem::remove(ptest::from_utf8(scratch.file("link")));
}

PT_TEST(contract_store, a_missing_folder_is_created_only_when_that_was_asked_for) {
  const Scratch scratch;
  StoreOptions options = options_for(scratch.file("store"));
  options.create_if_missing = false;
  const StoreId id = *StoreId::parse("test-store-1");
  const ExternalRef facility = *ExternalRef::create(ExternalRefKind::Facility, "dc-1", ExternalGeneration(1));
  PT_CHECK_ERROR(Store::create(options, id, facility), ErrorCode::StoreNotFound);
  options.create_if_missing = true;
  options.mode = StoreMode::ReadOnly;
  PT_CHECK(!Store::create(options, id, facility).has_value());
  PT_CHECK(scratch.names().empty());
  options.create_if_missing = false;
  options.mode = StoreMode::ReadWrite;
  std::filesystem::create_directories(ptest::from_utf8(options.root));
  PT_CHECK_OK(Store::create(options, id, facility));
}

PT_TEST(contract_store, a_creation_that_was_cut_off_can_be_repeated) {
  const Scratch scratch;
  for (const char* name : {"store/generations", "store/idem", "store/staging"}) {
    std::filesystem::create_directories(ptest::from_utf8(scratch.file(name)));
  }
  PT_REQUIRE(ptest::write_bytes(scratch.file("store/lock"), "fresh"));
  PT_REQUIRE(ptest::write_bytes(scratch.file("store/manifest.tmp"), "PWRT-MANI"));
  PT_CHECK_OK(new_store(scratch.file("store")));
  PT_CHECK_ERROR(new_store(scratch.file("store")), ErrorCode::StoreNotEmpty);
  // Content of somebody else is still nobody's store.
  std::filesystem::create_directories(ptest::from_utf8(scratch.file("other/generations")));
  PT_REQUIRE(ptest::write_bytes(scratch.file("other/generations/mine.txt"), "mine"));
  PT_CHECK_ERROR(new_store(scratch.file("other")), ErrorCode::StoreNotEmpty);
}

PT_TEST(contract_store, an_open_for_writing_supplies_a_floor_that_was_never_written) {
  const Scratch scratch;
  make_store(scratch.file("store"), 0);
  PT_REQUIRE(std::filesystem::remove(ptest::from_utf8(scratch.file("store/floor"))));
  { PT_REQUIRE_OK(reopen(scratch.file("store"))); }
  PT_CHECK(std::filesystem::exists(ptest::from_utf8(scratch.file("store/floor"))));
}

PT_TEST(contract_store, a_file_of_somebody_else_closes_no_store) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  for (const char* name : {"desktop.ini", "g12.ptgen", "copy of g0000000000000002.ptgen"}) {
    PT_REQUIRE(ptest::write_bytes(root + "/generations/" + name, "x"));
  }
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  PT_CHECK_EQ(store.value().open_state(), StoreOpenState::Reopened);
  PT_CHECK_OK(publish_number(store.value(), "m-3", 3));
  PT_CHECK_OK(store.value().load(TopologyGeneration(1)));
  auto history = store.value().history();
  PT_REQUIRE_OK(history);
  PT_CHECK_EQ(history.value().size(), std::size_t{3});
  auto report = store.value().verify();
  PT_REQUIRE_OK(report);
  PT_CHECK(report.value().ok());
  PT_CHECK(std::filesystem::exists(ptest::from_utf8(root + "/generations/desktop.ini")));
}

PT_TEST(contract_store, history_shows_exactly_what_can_be_loaded) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  make_store(scratch.file("other"), 3);
  // A generation nobody committed.
  const std::string orphan = generation_file(scratch, "other", 3);
  PT_REQUIRE(ptest::write_bytes(root + orphan.substr(scratch.file("other").size()), ptest::read_bytes(orphan)));
  auto store = ptest::open_store(root, StoreMode::ReadOnly);
  PT_REQUIRE_OK(store);
  auto history = store.value().history();
  PT_REQUIRE_OK(history);
  PT_CHECK_EQ(history.value().size(), std::size_t{2});
  for (const HistoryEntry& entry : history.value()) {
    PT_CHECK_OK(store.value().load(entry.generation));
    PT_CHECK(entry.chain_verified);
  }
  auto info = store.value().info();
  PT_REQUIRE_OK(info);
  PT_CHECK_EQ(info.value().retained_generations, std::size_t{2});
  PT_CHECK_ERROR(store.value().load(TopologyGeneration(3)), ErrorCode::GenerationNotRetained);
}

PT_TEST(contract_store, the_head_and_its_parent_are_always_kept) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 4, 1);
  auto store = reopen(root, 1);
  PT_REQUIRE_OK(store);
  PT_CHECK_OK(store.value().load(TopologyGeneration(4)));
  PT_CHECK_OK(store.value().load(TopologyGeneration(3)));
  PT_CHECK_ERROR(store.value().load(TopologyGeneration(2)), ErrorCode::GenerationNotRetained);
}

PT_TEST(contract_store, a_mutation_identity_belongs_to_one_content_whatever_the_attempt) {
  const Scratch scratch;
  auto store = new_store(scratch.file("store"));
  PT_REQUIRE_OK(store);
  PT_REQUIRE_OK(publish_number(store.value(), "m-1", 1, 1));
  PT_CHECK_ERROR(publish_number(store.value(), "m-1", 2, 2), ErrorCode::IdempotencyConflict);
  PT_CHECK_ERROR(publish_number(store.value(), "m-1", 2, 1), ErrorCode::IdempotencyConflict);
  PT_CHECK_OK(publish_number(store.value(), "m-1", 1, 2));
  PT_REQUIRE(store.value().close().has_value());
  auto again = reopen(scratch.file("store"));
  PT_REQUIRE_OK(again);
  PT_CHECK_ERROR(publish_number(again.value(), "m-1", 2, 3), ErrorCode::IdempotencyConflict);
  PT_CHECK_EQ(again.value().info().value().head.value(), std::uint64_t{2});
}

PT_TEST(contract_store, verify_compares_every_record_with_the_store) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  auto store = ptest::open_store(root, StoreMode::ReadOnly);
  PT_REQUIRE_OK(store);
  const std::string first = root + "/idem/" + scratch.names("store/idem").front();
  const std::string whole = ptest::read_bytes(first);
  PT_CHECK(store.value().verify().value().ok());
  PT_REQUIRE(ptest::write_bytes(first, ptest::with_line(whole, "generation-digest", std::string(64, 'a'))));
  auto report = store.value().verify();
  PT_REQUIRE_OK(report);
  PT_CHECK(!report.value().ok());
  PT_REQUIRE(ptest::write_bytes(first, ptest::with_line(whole, "mutation", "somebody-else")));
  report = store.value().verify();
  PT_REQUIRE_OK(report);
  PT_CHECK(!report.value().ok());
  PT_REQUIRE(ptest::write_bytes(first, whole));
  PT_CHECK(store.value().verify().value().ok());
}

PT_TEST(contract_store, verify_misses_the_floor) {
  const Scratch scratch;
  make_store(scratch.file("store"), 1);
  auto store = ptest::open_store(scratch.file("store"), StoreMode::ReadOnly);
  PT_REQUIRE_OK(store);
  PT_REQUIRE(std::filesystem::remove(ptest::from_utf8(scratch.file("store/floor"))));
  auto report = store.value().verify();
  PT_REQUIRE_OK(report);
  PT_CHECK(!report.value().ok());
  PT_CHECK(has_finding(report.value(), "FLOOR_MISSING"));
}

PT_TEST(contract_store, a_failed_publication_leaves_nothing_behind) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  // A manifest that cannot be replaced: the publication ends right before its commit point.
  const auto manifest = ptest::from_utf8(root + "/manifest");
  const auto writing = std::filesystem::perms::owner_write | std::filesystem::perms::group_write |
                       std::filesystem::perms::others_write;
  std::filesystem::permissions(manifest, writing, std::filesystem::perm_options::remove);
#if !defined(_WIN32)
  std::filesystem::permissions(ptest::from_utf8(root), std::filesystem::perms::owner_write,
                               std::filesystem::perm_options::remove);
#endif
  const auto refused = publish_number(store.value(), "m-3", 3);
#if !defined(_WIN32)
  std::filesystem::permissions(ptest::from_utf8(root), std::filesystem::perms::owner_write,
                               std::filesystem::perm_options::add);
#endif
  std::filesystem::permissions(manifest, writing, std::filesystem::perm_options::add);
  PT_REQUIRE(!refused.has_value());
  PT_CHECK_EQ(scratch.names("store/generations").size(), std::size_t{2});
  PT_CHECK_EQ(scratch.names("store/idem").size(), std::size_t{2});
  PT_CHECK(scratch.names("store/staging").empty());
  PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{2});
  auto done = publish_number(store.value(), "m-3", 3);
  PT_REQUIRE_OK(done);
  PT_CHECK(!done.value().replayed);
  PT_CHECK_EQ(done.value().generation.value(), std::uint64_t{3});
  auto report = store.value().verify();
  PT_REQUIRE_OK(report);
  PT_CHECK(report.value().ok());
  PT_CHECK_EQ(report.value().quarantined_found, std::size_t{0});
}

#if defined(_WIN32)
PT_TEST(contract_store, a_committed_publication_is_reported_as_one) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2, 2);
  auto store = reopen(root, 2);
  PT_REQUIRE_OK(store);
  {
    // Somebody reads the generation that is to be retired.
    ptest::Held held(generation_file(scratch, "store", 1), FILE_SHARE_READ);
    auto done = publish_number(store.value(), "m-3", 3);
    PT_REQUIRE_OK(done);
    PT_CHECK_EQ(done.value().generation.value(), std::uint64_t{3});
    PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{3});
    PT_CHECK_EQ(store.value().info().value().retained_generations, std::size_t{2});
    auto replay = publish_number(store.value(), "m-3", 3);
    PT_REQUIRE_OK(replay);
    PT_CHECK(replay.value().replayed);
  }
  PT_CHECK_OK(publish_number(store.value(), "m-4", 4));
  PT_CHECK_EQ(scratch.names("store/generations").size(), std::size_t{2});
  PT_CHECK(store.value().verify().value().ok());
}
#endif
