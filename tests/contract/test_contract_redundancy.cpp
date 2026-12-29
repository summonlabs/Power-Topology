// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Redundancy groups: members through aliases, failure domains and independent paths.

#include <algorithm>
#include <set>

#include "contract/draft_parts.hpp"
#include "test_rng.hpp"

#include "dccp/power_topology/import.hpp"
#include "dccp/power_topology/limits.hpp"

namespace {

using namespace parts;

ExternalRef domain(const std::string& name, std::uint64_t generation = 0) {
  return reference(ExternalRefKind::FailureDomain, name, generation);
}

PT_TEST(contract_redundancy, one_failure_domain_read_from_two_registry_generations_is_shared) {
  TopologyDraft tested = draft({bus("b1"), bus("b2"), bus("b3")});
  tested.groups = {group("g1", {member("b1", domain("fd-a", 1)), member("b2", domain("fd-b", 1)),
                                member("b3", domain("fd-a", 2))}, true)};
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupRedundancyUnproven, "g1:b1+b3"));
  tested.groups[0].members[2].failure_domain = domain("fd-c", 2);
  PT_CHECK_EQ(verdict(tested), std::string("valid"));
  // Without the requirement nothing is claimed about the domains.
  tested.groups[0].members[2].failure_domain = domain("fd-a", 2);
  tested.groups[0].require_distinct_failure_domains = false;
  PT_CHECK_EQ(verdict(tested), std::string("valid"));
}

PT_TEST(contract_redundancy, a_reference_of_another_kind_is_no_failure_domain) {
  TopologyDraft tested = draft({bus("b1"), bus("b2")});
  tested.groups = {group("g1", {member("b1", domain("fd-a")), member("b2", reference(ExternalRefKind::Rack, "r-2"))},
                         true)};
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupRedundancyUnproven, "g1:b2"));
  tested.groups[0].members[1].failure_domain = domain("r-2");
  PT_CHECK_EQ(verdict(tested), std::string("valid"));
}

/// Two members at the ends of two chains of `length` buses that start at the same feed.
TopologyDraft long_fork(std::size_t length) {
  TopologyDraft tested = draft({feed("root")});
  std::vector<std::string> ends;
  for (const char* side : {"l", "r"}) {
    std::string above = "root";
    for (std::size_t index = 0; index < length; ++index) {
      const std::string name = side + std::to_string(index);
      tested.nodes.push_back(bus(name));
      tested.edges.push_back(edge("e-" + name, EdgeKind::Feeds,
                                  at(above, index == 0 ? PortRole::Source : PortRole::Output),
                                  at(name, PortRole::Input)));
      above = name;
    }
    ends.push_back(above);
  }
  tested.groups = {group("g1", {member(ends[0]), member(ends[1])}, false, true)};
  return tested;
}

PT_TEST(contract_redundancy, a_shared_dependency_is_found_at_any_distance) {
  for (const std::size_t length : {std::size_t{1}, limits::kMaxQueryDepth, limits::kMaxQueryDepth + 1, std::size_t{3000}}) {
    const TopologyDraft tested = long_fork(length);
    const std::string last = std::to_string(length - 1);
    PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupRedundancyUnproven, "g1:l" + last + "+r" + last));
  }
}

PT_TEST(contract_redundancy, an_ancestor_is_found_at_any_distance) {
  TopologyDraft tested = long_fork(2000);
  tested.groups = {group("g1", {member("l1999"), member("l3")}, false, true)};
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupRedundancyUnproven, "g1:l1999+l3"));
  tested.groups = {group("g1", {member("l3"), member("l1999")}, false, true)};
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupRedundancyUnproven, "g1:l3+l1999"));
}

PT_TEST(contract_redundancy, a_member_is_spelled_with_a_name_of_that_member) {
  TopologyDraft tested = draft({bus("b1"), bus("b2")});
  tested.aliases = {alias("old", "b1"), alias("older", "old")};
  tested.groups = {group("g1", {member("b1")})};
  for (const char* name : {"b1", "old", "older"}) {
    tested.groups[0].members[0].declared = name;
    PT_CHECK_EQ(verdict(tested), std::string("valid"));
    const Topology made = Topology::create_first(tested).value();
    const Result<TopologyDraft> again = parse_import(export_import(made));
    PT_REQUIRE_OK(again);
    const Result<Topology> rebuilt = Topology::create_first(again.value());
    PT_REQUIRE_OK(rebuilt);
    PT_CHECK(rebuilt.value().digest() == made.digest());
  }
  for (const char* name : {"b2", "nobody", "", "b1 b2"}) {
    tested.groups[0].members[0].declared = name;
    PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupMemberMissing, std::string("g1:") + name));
  }
}

PT_TEST(contract_redundancy, one_member_under_two_names_is_counted_once) {
  TopologyDraft tested = draft({bus("b1"), bus("b2")});
  tested.aliases = {alias("old", "b1"), alias("older", "old")};
  const std::vector<std::pair<std::vector<RedundancyMember>, std::string>> rows = {
      {{member("b1"), member("b2"), member("b1")}, expected(ErrorCode::GroupMemberDuplicate, "g1:b1+b1")},
      {{member("old"), member("b2"), member("old")}, expected(ErrorCode::GroupMemberDuplicate, "g1:old+old")},
      {{member("b1"), member("b2"), member("old")}, expected(ErrorCode::GroupAliasDoubleCount, "g1:b1+old")},
      {{member("older"), member("b2"), member("old")}, expected(ErrorCode::GroupAliasDoubleCount, "g1:older+old")},
      {{member("b2"), member("old")}, "valid"}};
  for (const auto& row : rows) {
    tested.groups = {group("g1", row.first)};
    PT_CHECK_EQ(verdict(tested), row.second);
  }
}

PT_TEST(contract_redundancy, a_stored_group_the_released_rules_accepted_stays_readable) {
  TopologyDraft domains = draft({bus("b1"), bus("b2")});
  domains.groups = {group("g1", {member("b1", domain("fd-a", 1)), member("b2", domain("fd-a", 2))}, true)};
  TopologyDraft kinds = draft({bus("b1"), bus("b2")});
  kinds.groups = {group("g1", {member("b1", domain("fd-a")), member("b2", reference(ExternalRefKind::Rack, "r"))}, true)};
  TopologyDraft spelling = draft({bus("b1"), bus("b2")});
  spelling.groups = {group("g1", {member("b1"), member("b2")})};
  spelling.groups[0].members[0].declared = "b2";
  spelling.groups[0].members[1].declared.clear();
  const TopologyDraft deep = long_fork(limits::kMaxQueryDepth + 1);
  for (const TopologyDraft& content : {domains, kinds, spelling, deep}) {
    const std::string image = stored_image(content);
    const Result<Topology> read = Topology::decode(image);
    PT_REQUIRE_OK(read);
    PT_CHECK(read.value().canonical_bytes().value() == image);
  }
  // What the released rules refused is refused in an image as well.
  PT_CHECK_ERROR(Topology::decode(stored_image(long_fork(limits::kMaxQueryDepth))), ErrorCode::GroupRedundancyUnproven);
  domains.groups[0].members[1].failure_domain = domain("fd-a", 1);
  PT_CHECK_ERROR(Topology::decode(stored_image(domains)), ErrorCode::GroupRedundancyUnproven);
}

PT_TEST(contract_redundancy, independence_agrees_with_a_plain_search) {
  ptest::Rng rng(0x232C0002u);
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
  const int rounds = 200;
#else
  const int rounds = 3000;
#endif
  int refused = 0;
  int accepted = 0;
  for (int round = 0; round < rounds; ++round) {
    const std::size_t count = 4 + static_cast<std::size_t>(rng.uniform_below(9));
    TopologyDraft tested = draft({});
    for (std::size_t index = 0; index < count; ++index) {
      tested.nodes.push_back(bus("n" + std::to_string(index)));
    }
    std::vector<std::vector<bool>> reach(count, std::vector<bool>(count, false));
    for (std::size_t index = 0; index < count; ++index) {
      reach[index][index] = true;
    }
    std::set<std::pair<std::size_t, std::size_t>> used;
    const std::size_t edges = static_cast<std::size_t>(rng.uniform_below(count));
    for (std::size_t index = 0; index < edges; ++index) {
      const std::size_t from = static_cast<std::size_t>(rng.uniform_below(count));
      const std::size_t to = static_cast<std::size_t>(rng.uniform_below(count));
      if (from == to || !used.emplace(std::min(from, to), std::max(from, to)).second) {
        continue;
      }
      const bool both = rng.chance(1, 3);
      const std::string name = "e" + std::to_string(index);
      const std::string source = "n" + std::to_string(from);
      const std::string target = "n" + std::to_string(to);
      tested.edges.push_back(both ? parts::tie(name, source, target) : feeds(name, source, target));
      reach[to][from] = true;
      if (both) {
        reach[from][to] = true;
      }
    }
    for (std::size_t middle = 0; middle < count; ++middle) {
      for (std::size_t row = 0; row < count; ++row) {
        for (std::size_t column = 0; column < count; ++column) {
          reach[row][column] = reach[row][column] || (reach[row][middle] && reach[middle][column]);
        }
      }
    }
    std::vector<std::size_t> members;
    for (std::size_t index = 0; index < count; ++index) {
      members.push_back(index);
    }
    rng.shuffle(members);
    members.resize(2 + static_cast<std::size_t>(rng.uniform_below(3)));
    std::vector<RedundancyMember> named;
    for (const std::size_t index : members) {
      named.push_back(member("n" + std::to_string(index)));
    }
    tested.groups = {group("g1", named, false, true)};

    std::set<std::string> dependent;
    for (std::size_t first = 0; first < members.size(); ++first) {
      for (std::size_t second = first + 1; second < members.size(); ++second) {
        for (std::size_t element = 0; element < count; ++element) {
          if (reach[members[first]][element] && reach[members[second]][element]) {
            dependent.insert(expected(ErrorCode::GroupRedundancyUnproven,
                                      "g1:n" + std::to_string(members[first]) + "+n" + std::to_string(members[second])));
          }
        }
      }
    }
    const std::string answer = verdict(tested);
    if (dependent.empty()) {
      PT_CHECK_EQ(answer, std::string("valid"));
      ++accepted;
    } else {
      PT_CHECK(dependent.count(answer) == 1);
      ++refused;
    }
  }
  PT_CHECK(refused > rounds / 10);
  PT_CHECK(accepted > rounds / 10);
}

PT_TEST(contract_redundancy, independence_of_a_facility_at_the_node_bound_is_answered) {
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
  const std::size_t feeds_per_gear = 4000;
#else
  const std::size_t feeds_per_gear = limits::kMaxNodeCount / 2 - 1;
#endif
  TopologyDraft tested = draft({gear("gear-a"), gear("gear-b")});
  for (const char* side : {"a", "b"}) {
    for (std::size_t index = 0; index < feeds_per_gear; ++index) {
      const std::string name = side + std::to_string(index);
      tested.nodes.push_back(feed(name));
      tested.edges.push_back(edge("e-" + name, EdgeKind::Feeds, at(name, PortRole::Source),
                                  at(std::string("gear-") + side, PortRole::Input)));
    }
  }
  for (int index = 0; index < 8; ++index) {
    tested.groups.push_back(group("g" + std::to_string(index), {member("gear-a"), member("gear-b")}, false, true));
  }
  PT_CHECK_EQ(verdict(tested), std::string("valid"));
  // One feed for both is found among all the others.
  tested.edges.push_back(edge("e-both", EdgeKind::Feeds, at("a17", PortRole::Source), at("gear-b", PortRole::Input)));
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupRedundancyUnproven, "g0:gear-a+gear-b"));
}

}  // namespace
