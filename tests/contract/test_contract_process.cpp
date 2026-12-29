// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Independent processes on one store, and the helper the crash suites start them with.

#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "child_process.hpp"
#include "contract/run_program.hpp"
#include "contract/scratch.hpp"
#include "store_support.hpp"
#include "test_framework.hpp"
#include "test_support.hpp"

namespace {

constexpr const char* kStageVariable = "POWER_TOPOLOGY_FAULT_STAGE";

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

void set_variable(const char* name, const char* value) {
#if defined(_WIN32)
  PT_CHECK(::SetEnvironmentVariableA(name, *value == '\0' ? nullptr : value) != 0);
#else
  PT_CHECK((*value == '\0' ? ::unsetenv(name) : ::setenv(name, value, 1)) == 0);
#endif
}

// A store with the reference facility as generation 1.
void prepare(const std::string& root) {
  dccp::power_topology::StoreOptions options;
  options.root = root;
  options.create_if_missing = true;
  options.durable_flush = false;
  const auto id = dccp::power_topology::StoreId::parse("test-store-1");
  const auto facility = dccp::power_topology::ExternalRef::create(
      dccp::power_topology::ExternalRefKind::Facility, "dc-1", dccp::power_topology::ExternalGeneration(1));
  PT_REQUIRE_OK(id);
  PT_REQUIRE_OK(facility);
  auto store = dccp::power_topology::Store::create(options, id.value(), facility.value());
  PT_REQUIRE_OK(store);
  PT_REQUIRE_OK(ptest::publish_document(store.value(), "base", ptest::reference_document()));
  PT_REQUIRE(store.value().close().has_value());
}

std::uint64_t head_of(const std::string& root) {
  const auto store = ptest::open_store(root, dccp::power_topology::StoreMode::ReadOnly);
  PT_REQUIRE_OK(store);
  const auto info = store.value().info();
  PT_REQUIRE_OK(info);
  return info.value().head.value();
}

ptest::ChildResult crash(const std::string& root, const std::string& document, const std::string& stage) {
  auto child = ptest::ChildProcess::spawn(ptest::child_command({"--child-crash-publish", root, document, stage}),
                                          std::string(), {{kStageVariable, stage}});
  PT_REQUIRE(child.has_value());
  return child.value().collect();
}

}  // namespace

PT_TEST(contract_process, collect_takes_more_output_than_the_pipe_holds) {
  std::vector<std::string> arguments = {"--child-echo"};
  for (int count = 0; count < 9; ++count) {
    arguments.push_back(std::string(3000, 'x'));
  }
  auto child = ptest::ChildProcess::spawn(ptest::child_command(arguments));
  PT_REQUIRE(child.has_value());
  const ptest::ChildResult result = child.value().collect();
  PT_CHECK_EQ(result.exit_code, 0);
  std::size_t letters = 0;
  for (const char letter : result.output) {
    letters += letter == 'x' ? 1U : 0U;
  }
  PT_CHECK_EQ(letters, std::size_t{27000});
}

PT_TEST(contract_process, a_killed_child_has_not_exited_on_its_own) {
  ptest::Scratch scratch;
  prepare(scratch.file("site"));
  auto child = ptest::ChildProcess::spawn(ptest::child_command(
      {"--child-hold-lock", scratch.file("site"), scratch.file("ready"), scratch.file("release")}));
  PT_REQUIRE(child.has_value());
  PT_CHECK(child.value().terminate().has_value());
  const ptest::ChildResult killed = child.value().collect();
  PT_CHECK(killed.terminated);
  PT_CHECK(!killed.exited);

  auto echo = ptest::ChildProcess::spawn(ptest::child_command({"--child-echo", "one"}));
  PT_REQUIRE(echo.has_value());
  const ptest::ChildResult ended = echo.value().collect();
  PT_CHECK(ended.exited);
  PT_CHECK(!ended.terminated);
}

PT_TEST(contract_process, an_extra_variable_replaces_the_one_of_the_parent) {
  ptest::Scratch scratch;
  prepare(scratch.file("site"));
  PT_REQUIRE(ptest::write_bytes(scratch.file("next.ptg"), ptest::reference_document_with_note("next")));
  set_variable(kStageVariable, "after-commit");
  const ptest::ChildResult result = crash(scratch.file("site"), scratch.file("next.ptg"), "after-staging-flush");
  set_variable(kStageVariable, "");
  PT_CHECK_EQ(result.exit_code, 97);
  PT_CHECK_EQ(head_of(scratch.file("site")), std::uint64_t{1});
}

#ifdef PROGRAM_PTOPCTL

PT_TEST(contract_process, the_tool_finishes_what_a_dead_writer_began_at_any_stage) {
  struct Stage {
    const char* name;
    bool committed;
  };
  const Stage stages[] = {{"after-staging-flush", false},          {"before-generation-rename", false},
                          {"after-generation-rename", false},      {"after-idempotency-pending", false},
                          {"before-manifest-prev-update#2", false}, {"after-manifest-prev-update#2", false},
                          {"before-manifest-commit#2", false},     {"partial-manifest-write#2", false},
                          {"after-manifest-commit#2", true},       {"after-idempotency-accept", true},
                          {"after-commit", true}};
  for (const Stage& stage : stages) {
    ptest::set_current_case_context(stage.name);
    ptest::Scratch scratch;
    const std::string folder = ptest::Scratch::utf8(scratch.path());
    prepare(scratch.file("site"));
    PT_REQUIRE(ptest::write_bytes(scratch.file("next.ptg"), ptest::reference_document_with_note("next")));
    PT_CHECK_EQ(crash(scratch.file("site"), scratch.file("next.ptg"), stage.name).exit_code, 97);

    ptest::Program verify(scratch, PROGRAM_PTOPCTL, {"--root", "site", "verify"}, folder);
    PT_CHECK_EQ(verify.finish().code, 0);
    ptest::Program retry(scratch, PROGRAM_PTOPCTL,
                         {"--root", "site", "publish", "--file", "next.ptg", "--mutation", "child-crash-publish"},
                         folder);
    const ptest::Finished receipt = retry.finish();
    PT_CHECK_EQ(receipt.code, 0);
    PT_CHECK(has(receipt.out, " generation=2 parent=1 "));
    PT_CHECK(has(receipt.out, stage.committed ? "replayed=true head_after=2" : "replayed=false head_after=2"));
    ptest::Program again(scratch, PROGRAM_PTOPCTL, {"--root", "site", "verify"}, folder);
    PT_CHECK_EQ(again.finish().code, 0);
  }
  ptest::set_current_case_context("");
}

PT_TEST(contract_process, the_environment_alone_never_injects_a_fault) {
  ptest::Scratch scratch;
  prepare(scratch.file("site"));
  PT_REQUIRE(ptest::write_bytes(scratch.file("next.ptg"), ptest::reference_document_with_note("next")));
  for (const char* stage : {"after-staging-flush", "before-manifest-commit", "after-manifest-commit"}) {
    auto child = ptest::ChildProcess::spawn({PROGRAM_PTOPCTL, "--root", scratch.file("site"), "publish", "--file",
                                             scratch.file("next.ptg"), "--mutation", stage},
                                            std::string(), {{kStageVariable, stage}});
    PT_REQUIRE(child.has_value());
    PT_CHECK_EQ(child.value().collect().exit_code, 0);
  }
  PT_CHECK_EQ(head_of(scratch.file("site")), std::uint64_t{4});
}

PT_TEST(contract_process, of_publishers_side_by_side_each_one_is_published_or_refused) {
  ptest::Scratch scratch;
  const std::string folder = ptest::Scratch::utf8(scratch.path());
  prepare(scratch.file("site"));
  std::uint64_t accepted = 1;
  for (int round = 0; round < 5; ++round) {
    std::vector<std::unique_ptr<ptest::Program>> publishers;
    for (int number = 0; number < 4; ++number) {
      const std::string name = "plan-" + std::to_string(round) + "-" + std::to_string(number);
      PT_REQUIRE(ptest::write_bytes(scratch.file(name + ".ptg"), ptest::reference_document_with_note(name)));
      publishers.push_back(std::make_unique<ptest::Program>(
          scratch, PROGRAM_PTOPCTL,
          std::vector<std::string>{"--root", "site", "publish", "--file", name + ".ptg", "--mutation", name}, folder));
    }
    for (const auto& publisher : publishers) {
      const ptest::Finished finished = publisher->finish();
      if (finished.code == 0) {
        ++accepted;
        PT_CHECK(has(finished.out, "replayed=false"));
      } else {
        PT_CHECK_EQ(finished.code, 4);
        PT_CHECK_EQ(finished.err.substr(0, 21), std::string("error: STORE_LOCKED: "));
      }
    }
  }
  PT_CHECK_EQ(head_of(scratch.file("site")), accepted);
  ptest::Program verify(scratch, PROGRAM_PTOPCTL, {"--root", "site", "verify"}, folder);
  PT_CHECK_EQ(verify.finish().code, 0);
}

#endif
