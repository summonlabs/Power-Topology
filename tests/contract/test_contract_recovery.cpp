// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// What a recovery adopts, whom it fences, and what becomes of the attempts it rolls back.

#include <string>
#include <vector>

#include "child_process.hpp"
#include "contract/store_kit.hpp"

using namespace dccp::power_topology;
using ptest::generation_file;
using ptest::make_store;
using ptest::publish_number;
using ptest::reopen;
using ptest::Scratch;

namespace {

/// A real process publishes content `number` as mutation "child-crash-publish" and ends itself at
/// this stage.
void crash_publishing(const Scratch& scratch, const std::string& store, int number, const std::string& stage) {
  const std::string document = scratch.file("import-" + std::to_string(number) + ".ptg");
  PT_REQUIRE(ptest::write_bytes(document,
                                ptest::reference_document_with_note("content " + std::to_string(number))));
  auto child = ptest::ChildProcess::spawn(
      ptest::child_command({"--child-crash-publish", scratch.file(store), document, stage}), std::string(),
      {{"POWER_TOPOLOGY_FAULT_STAGE", stage}});
  PT_REQUIRE_OK(child);
  PT_CHECK_EQ(child.value().collect().exit_code, 97);
}

}  // namespace

PT_TEST(contract_recovery, a_reopened_store_still_has_its_previous_publication) {
  for (const int opens : {0, 1, 3}) {
    const Scratch scratch;
    const std::string root = scratch.file("store");
    make_store(root, 3);
    for (int index = 0; index < opens; ++index) {
      PT_REQUIRE_OK(reopen(root));
    }
    PT_REQUIRE(ptest::write_bytes(generation_file(scratch, "store", 3), "not a generation"));
    auto store = reopen(root);
    PT_REQUIRE_OK(store);
    PT_CHECK_EQ(store.value().open_state(), StoreOpenState::Recovered);
    PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{2});
    PT_CHECK_OK(store.value().head());
    auto next = publish_number(store.value(), "after", 9);
    PT_REQUIRE_OK(next);
    PT_CHECK_EQ(next.value().generation.value(), std::uint64_t{3});
    PT_CHECK(store.value().verify().value().ok());
  }
}

PT_TEST(contract_recovery, a_recovery_never_hands_out_an_authority_again) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  std::uint64_t epoch = 0;
  std::uint64_t incarnation = 0;
  for (int round = 0; round < 6; ++round) {
    auto store = reopen(root);
    PT_REQUIRE_OK(store);
    PT_CHECK_GT(store.value().epoch().value(), epoch);
    PT_CHECK_GT(store.value().incarnation().value(), incarnation);
    epoch = store.value().epoch().value();
    incarnation = store.value().incarnation().value();
    PT_REQUIRE(store.value().close().has_value());
    if (round != 2) {
      PT_REQUIRE(ptest::write_bytes(root + "/manifest", "torn"));
    }
  }
}

PT_TEST(contract_recovery, a_writer_superseded_by_a_recovery_is_fenced) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  auto old = reopen(root);
  PT_REQUIRE_OK(old);
  auto draft = ptest::parse_document(ptest::reference_document_with_note("planned before"));
  PT_REQUIRE_OK(draft);
  auto planned = ptest::make_request(old.value(), draft.value(), "planned-before");
  PT_REQUIRE_OK(planned);
  PT_REQUIRE(old.value().close().has_value());
  PT_REQUIRE(ptest::write_bytes(root + "/manifest", "torn"));
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  planned.value().authority.expected_base = store.value().info().value().head;
  PT_CHECK_ERROR(store.value().publish(planned.value()), ErrorCode::StaleAuthorityEpoch);
}

PT_TEST(contract_recovery, a_publication_lost_in_a_recovery_is_not_replayed) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 3);
  PT_REQUIRE(ptest::write_bytes(generation_file(scratch, "store", 3), "not a generation"));
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  PT_REQUIRE(store.value().info().value().head.value() == 2);
  auto kept = publish_number(store.value(), "m-2", 2);
  PT_REQUIRE_OK(kept);
  PT_CHECK(kept.value().replayed);
  auto lost = publish_number(store.value(), "m-3", 3);
  PT_REQUIRE_OK(lost);
  PT_CHECK(!lost.value().replayed);
  PT_CHECK_EQ(lost.value().generation.value(), std::uint64_t{3});
  PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{3});
  PT_CHECK(store.value().verify().value().ok());
}

PT_TEST(contract_recovery, an_interrupted_attempt_that_was_committed_is_a_replay_for_good) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 1);
  crash_publishing(scratch, "store", 2, "after-manifest-commit#2");
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  PT_REQUIRE(store.value().info().value().head.value() == 2);
  PT_REQUIRE_OK(publish_number(store.value(), "later", 3));
  auto retry = publish_number(store.value(), "child-crash-publish", 2);
  PT_REQUIRE_OK(retry);
  PT_CHECK(retry.value().replayed);
  PT_CHECK_EQ(retry.value().generation.value(), std::uint64_t{2});
  PT_CHECK_EQ(store.value().info().value().head.value(), std::uint64_t{3});
}

PT_TEST(contract_recovery, an_interrupted_attempt_never_takes_the_publication_of_another) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 1);
  crash_publishing(scratch, "store", 2, "after-idempotency-pending");
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  PT_REQUIRE(store.value().info().value().head.value() == 1);
  // Another mutation with the same content is another publication, not the interrupted one.
  auto other = publish_number(store.value(), "other", 2);
  PT_REQUIRE_OK(other);
  PT_CHECK_EQ(other.value().generation.value(), std::uint64_t{2});
  auto retry = publish_number(store.value(), "child-crash-publish", 2);
  PT_REQUIRE_OK(retry);
  PT_CHECK(!retry.value().replayed);
  PT_CHECK_EQ(retry.value().generation.value(), std::uint64_t{3});
}

PT_TEST(contract_recovery, recover_works_on_an_open_handle) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2);
  auto store = reopen(root);
  PT_REQUIRE_OK(store);
  const std::uint64_t epoch = store.value().epoch().value();
  const std::uint64_t incarnation = store.value().incarnation().value();
  PT_REQUIRE(ptest::write_bytes(generation_file(scratch, "store", 2), "not a generation"));
  auto report = store.value().recover();
  PT_REQUIRE_OK(report);
  PT_CHECK_EQ(report.value().outcome, RecoveryOutcome::AdoptedPrevious);
  PT_CHECK_EQ(report.value().head_after.value(), std::uint64_t{1});
  // The epoch moves on, the holder stays the same.
  PT_CHECK_EQ(store.value().epoch().value(), epoch + 1);
  PT_CHECK_EQ(store.value().incarnation().value(), incarnation);
  auto again = publish_number(store.value(), "m-2", 2);
  PT_REQUIRE_OK(again);
  PT_CHECK(!again.value().replayed);
  PT_CHECK(store.value().verify().value().ok());
}

PT_TEST(contract_recovery, recover_changes_nothing_when_nothing_is_wrong) {
  const Scratch scratch;
  make_store(scratch.file("empty"), 0);
  auto empty = reopen(scratch.file("empty"));
  PT_REQUIRE_OK(empty);
  auto report = empty.value().recover();
  PT_REQUIRE_OK(report);
  PT_CHECK_EQ(report.value().outcome, RecoveryOutcome::NoAction);

  const std::string root = scratch.file("store");
  make_store(root, 2);
  // What a writer has staged right now belongs to that writer, not to a reader.
  PT_REQUIRE(ptest::write_bytes(root + "/staging/staged-3.tmp", "a publication in progress"));
  auto reader = ptest::open_store(root, StoreMode::ReadOnly);
  PT_REQUIRE_OK(reader);
  report = reader.value().recover();
  PT_REQUIRE_OK(report);
  PT_CHECK_EQ(report.value().outcome, RecoveryOutcome::NoAction);
  PT_CHECK_EQ(scratch.names("store/staging").size(), std::size_t{1});
}

PT_TEST(contract_recovery, a_floor_that_was_rolled_back_does_not_lower_the_guard) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 2, 2);
  const std::string early = ptest::read_bytes(root + "/floor");
  {
    auto store = reopen(root, 2);
    PT_REQUIRE_OK(store);
    for (int number = 3; number <= 6; ++number) {
      PT_REQUIRE_OK(publish_number(store.value(), "m-" + std::to_string(number), number));
    }
  }
  PT_REQUIRE(ptest::write_bytes(root + "/floor", early));
  auto store = reopen(root, 2);
  PT_REQUIRE_OK(store);
  PT_CHECK_GE(store.value().info().value().floor.value(), std::uint64_t{4});
}

PT_TEST(contract_recovery, nothing_is_adopted_below_the_floor_or_from_a_damaged_parent) {
  const Scratch scratch;
  const std::string root = scratch.file("store");
  make_store(root, 3);
  PT_REQUIRE(ptest::write_bytes(generation_file(scratch, "store", 3), "not a generation"));
  PT_REQUIRE(ptest::write_bytes(generation_file(scratch, "store", 2), "not a generation"));
  const std::string manifest = ptest::read_bytes(root + "/manifest");
  PT_CHECK(!reopen(root).has_value());
  PT_CHECK_EQ(ptest::read_bytes(root + "/manifest"), manifest);
  PT_CHECK_EQ(scratch.names("store/generations").size(), std::size_t{3});
}
