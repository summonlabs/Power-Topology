// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Which of several defects a draft reports, and in which order: README, "What is validated, in
// what order", and the comments of ValidationReport.

#include "contract/draft_parts.hpp"
#include "test_rng.hpp"

#include "dccp/power_topology/limits.hpp"

namespace {

using namespace parts;

const std::string kTooLong(limits::kMaxDisplayNameBytes + 1, 'x');

/// One defect per stage, each in elements of its own, so that any choice of them can be put
/// together.
TopologyDraft with_defects(unsigned stages) {
  TopologyDraft made = draft({bus("b1"), bus("b2"), bus("b3", VoltageClass::MediumVoltage)}, {tie("t0", "b1", "b2")});
  if ((stages & 0x001u) != 0) {
    made.nodes.push_back(bus("n-shape"));
    made.nodes.back().display_name = kTooLong;
  }
  if ((stages & 0x002u) != 0) {
    made.aliases.push_back(alias("lost", "nowhere"));
  }
  if ((stages & 0x004u) != 0) {
    made.edges.push_back(feeds("e-endpoint", "b1", "ghost"));
  }
  if ((stages & 0x008u) != 0) {
    made.edges.push_back(feeds("e-role", "b3", "b1"));
  }
  if ((stages & 0x010u) != 0) {
    made.nodes.push_back(circuit("c-loose"));
  }
  if ((stages & 0x020u) != 0) {
    made.nodes.push_back(load("l-unfed"));
  }
  if ((stages & 0x040u) != 0) {
    made.groups.push_back(group("g1", {member("ghost")}));
  }
  if ((stages & 0x080u) != 0) {
    made.constraints.push_back(exclusive("x1", {at("b1", PortRole::Tie), at("b2", PortRole::Tie)}, 2));
  }
  if ((stages & 0x100u) != 0) {
    made.facility.kind = ExternalRefKind::Rack;
  }
  return made;
}

PT_TEST(contract_precedence, the_earliest_stage_wins_for_every_choice_of_defects) {
  const std::vector<std::string> by_stage = {
      expected(ErrorCode::TextTooLong, "n-shape"),          expected(ErrorCode::AliasTargetMissing, "lost"),
      expected(ErrorCode::EndpointMissing, "e-endpoint"),   expected(ErrorCode::VoltageClassMismatch, "e-role"),
      expected(ErrorCode::MissingContainer, "c-loose"),     expected(ErrorCode::AttachmentCardinality, "l-unfed"),
      expected(ErrorCode::GroupMemberMissing, "g1:ghost"),  expected(ErrorCode::ExclusivityCardinality, "x1"),
      expected(ErrorCode::FacilityMismatch, "facility")};
  PT_CHECK_EQ(verdict(with_defects(0)), std::string("valid"));
  for (unsigned stages = 1; stages < 512; ++stages) {
    std::size_t earliest = 0;
    while ((stages & (1u << earliest)) == 0) {
      ++earliest;
    }
    PT_CHECK_EQ(verdict(with_defects(stages)), by_stage[earliest]);
  }
}

PT_TEST(contract_precedence, a_bound_that_forbids_nothing_or_everything_belongs_to_the_exclusivity_stage) {
  for (const std::uint32_t most : {0u, 2u, 3u}) {
    TopologyDraft tested = draft({bus("b1"), bus("b2")});
    tested.constraints.push_back(exclusive("x1", {at("b1", PortRole::Tie), at("b2", PortRole::Tie)}, most));
    PT_CHECK_EQ(verdict(tested), expected(ErrorCode::ExclusivityCardinality, "x1"));
    tested.nodes.push_back(bus("b1"));
    PT_CHECK_EQ(verdict(tested), expected(ErrorCode::DuplicateIdentifier, "b1"));
    tested.nodes.pop_back();
    tested.groups.push_back(group("g1", {member("b1"), member("b1")}));
    PT_CHECK_EQ(verdict(tested), expected(ErrorCode::GroupMemberDuplicate, "g1:b1+b1"));
  }
  TopologyDraft single = draft({bus("b1"), bus("b2")}, {feeds("e1", "b1", "ghost")});
  single.constraints.push_back(exclusive("x1", {at("b1", PortRole::Tie)}));
  PT_CHECK_EQ(verdict(single), expected(ErrorCode::EndpointMissing, "e1"));
  single.edges.clear();
  PT_CHECK_EQ(verdict(single), expected(ErrorCode::ExclusivityCardinality, "x1"));
}

PT_TEST(contract_precedence, an_absent_endpoint_or_alias_target_is_judged_in_its_own_stage) {
  Edge open = feeds("e1", "b1", "b2");
  open.to.node = NodeId{};
  TopologyDraft endpoint = draft({bus("b1"), bus("b2")}, {open});
  PT_CHECK_EQ(verdict(endpoint), expected(ErrorCode::EndpointMissing, "e1"));
  endpoint.nodes.push_back(bus("b2"));
  PT_CHECK_EQ(verdict(endpoint), expected(ErrorCode::DuplicateIdentifier, "b2"));

  Alias nowhere;
  nowhere.id = AliasId::parse("old").value();
  TopologyDraft target = draft({bus("b1")});
  target.aliases.push_back(nowhere);
  PT_CHECK_EQ(verdict(target), expected(ErrorCode::AliasTargetMissing, "old"));
  target.nodes.push_back(bus("b1"));
  PT_CHECK_EQ(verdict(target), expected(ErrorCode::DuplicateIdentifier, "b1"));
}

PT_TEST(contract_precedence, two_elements_of_one_name_give_one_answer_in_either_order) {
  Node long_name = bus("dup");
  long_name.display_name = kTooLong;
  Node many = bus("dup");
  many.references.assign(limits::kMaxNodeReferences + 1, reference(ExternalRefKind::Rack, "r"));
  PT_CHECK(all_issues(draft({long_name, many})) == all_issues(draft({many, long_name})));
  PT_CHECK_EQ(verdict(draft({long_name, many})), verdict(draft({many, long_name})));

  RedundancyGroup empty = group("g", {});
  RedundancyGroup named = group("g", {member("dup")});
  named.display_name = kTooLong;
  TopologyDraft one = draft({bus("dup")});
  one.groups = {empty, named};
  TopologyDraft other = draft({bus("dup")});
  other.groups = {named, empty};
  PT_CHECK(all_issues(one) == all_issues(other));
}

PT_TEST(contract_precedence, shape_issues_are_listed_by_subject) {
  Node name = bus("m-node");
  name.display_name = kTooLong;
  TopologyDraft tested = draft({name});
  tested.groups.push_back(group("a-group", {}));
  tested.provenance.witness = std::string(limits::kMaxWitnessBytes + 1, 'w');
  const std::vector<std::string> wanted = {expected(ErrorCode::GroupEmpty, "a-group"),
                                           expected(ErrorCode::TextTooLong, "m-node"),
                                           expected(ErrorCode::TextTooLong, "provenance")};
  PT_CHECK(all_issues(tested) == wanted);
  PT_CHECK_EQ(verdict(tested), wanted.front());
}

PT_TEST(contract_precedence, every_issue_of_the_failing_stage_is_listed_by_subject) {
  // The edge table is sorted by kind and endpoints, not by identity.
  const TopologyDraft endpoint =
      draft({bus("b1"), bus("b2")},
            {edge("e1", EdgeKind::Tie, at("b2", PortRole::Output), at("b1", PortRole::Tie)), feeds("e3", "b1", "ghost"),
             feeds("e2", "b2", "b2")});
  PT_CHECK(all_issues(endpoint) == (std::vector<std::string>{expected(ErrorCode::InvalidEdgeEndpointPair, "e1"),
                                                             expected(ErrorCode::SelfEdge, "e2"),
                                                             expected(ErrorCode::EndpointMissing, "e3")}));
  PT_CHECK_EQ(verdict(endpoint), expected(ErrorCode::InvalidEdgeEndpointPair, "e1"));

  const TopologyDraft role = draft({bus("b1"), bus("b2", VoltageClass::HighVoltage), circuit("c1")},
                                   {tie("e1", "b2", "b1"), feeds("e2", "b1", "b2"),
                                    edge("e0", EdgeKind::Feeds, at("c1", PortRole::Load), at("b1", PortRole::Input))});
  PT_CHECK(all_issues(role) == (std::vector<std::string>{expected(ErrorCode::AttachmentTargetInvalid, "e0"),
                                                         expected(ErrorCode::VoltageClassMismatch, "e1"),
                                                         expected(ErrorCode::VoltageClassMismatch, "e2")}));

  const TopologyDraft containment =
      draft({gear("g1"), gear("g2"), bus("b1"), circuit("c9"), circuit("a1")},
            {contains("k2", "g1", "b1"), contains("k1", "g2", "b1")});
  PT_CHECK(all_issues(containment) == (std::vector<std::string>{expected(ErrorCode::MissingContainer, "a1"),
                                                                expected(ErrorCode::MissingContainer, "c9"),
                                                                expected(ErrorCode::AmbiguousParentage, "k2")}));

  PT_CHECK(all_issues(draft({load("l2"), load("l1")})) ==
           (std::vector<std::string>{expected(ErrorCode::AttachmentCardinality, "l1"),
                                     expected(ErrorCode::AttachmentCardinality, "l2")}));

  TopologyDraft redundancy = draft({bus("b1"), bus("b2")});
  redundancy.groups = {group("g2", {member("ghost")}), group("g1", {member("b1"), member("b1")})};
  PT_CHECK(all_issues(redundancy) == (std::vector<std::string>{expected(ErrorCode::GroupMemberDuplicate, "g1:b1+b1"),
                                                               expected(ErrorCode::GroupMemberMissing, "g2:ghost")}));

  TopologyDraft identity = draft({bus("n2"), bus("n2"), bus("n1"), bus("n1")});
  identity.groups = {group("a1", {member("n1")}), group("a1", {member("n2")})};
  PT_CHECK(all_issues(identity) == (std::vector<std::string>{expected(ErrorCode::DuplicateIdentifier, "a1"),
                                                             expected(ErrorCode::DuplicateIdentifier, "n1"),
                                                             expected(ErrorCode::DuplicateIdentifier, "n2")}));
}

PT_TEST(contract_precedence, the_order_of_the_tables_never_changes_the_report) {
  ptest::Rng rng(0x232C0001u);
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
  const int rounds = 60;
#else
  const int rounds = 400;
#endif
  for (int round = 0; round < rounds; ++round) {
    TopologyDraft tested = draft({});
    const auto name = [&rng](const char* prefix, std::uint64_t below) {
      return prefix + std::to_string(rng.uniform_below(below));
    };
    for (int index = 0; index < 8; ++index) {
      Node made = rng.chance(1, 4) ? gear(name("n", 9)) : bus(name("n", 9), rng.chance(1, 5) ? VoltageClass::HighVoltage
                                                                                               : VoltageClass::LowVoltage);
      if (rng.chance(1, 12)) {
        made.display_name = kTooLong;
      }
      if (rng.chance(1, 12)) {
        made.references.assign(limits::kMaxNodeReferences + 1, reference(ExternalRefKind::Rack, "r"));
      }
      tested.nodes.push_back(made);
    }
    if (rng.chance(3, 4)) {
      // Most rounds get past the identity stage.
      std::vector<Node> unique;
      for (const Node& made : tested.nodes) {
        bool known = false;
        for (const Node& kept : unique) {
          known = known || kept.id == made.id;
        }
        if (!known) {
          unique.push_back(made);
        }
      }
      tested.nodes = unique;
    }
    for (int index = 0; index < 7; ++index) {
      const std::string id = "e" + std::to_string(rng.chance(1, 12) ? 0 : index);
      tested.edges.push_back(rng.chance(1, 2) ? feeds(id, name("n", 9), name("n", 9))
                                              : parts::tie(id, name("n", 9), name("n", 9)));
    }
    tested.aliases.push_back(alias("a1", name("n", 10)));
    tested.aliases.push_back(alias(rng.chance(1, 6) ? "a1" : "a2", rng.chance(1, 2) ? "a1" : "n1"));
    tested.groups.push_back(group("g1", {member(name("n", 9)), member(name("n", 9))}));
    tested.groups.push_back(group(rng.chance(1, 6) ? "g1" : "g2", {member("a1"), member(name("n", 9))}, false, true));
    tested.constraints.push_back(exclusive("x1", {at(name("n", 9), PortRole::Tie), at("a2", PortRole::Tie)}));

    const std::vector<std::string> first = all_issues(tested);
    const std::string answer = verdict(tested);
    for (int turn = 0; turn < 3; ++turn) {
      TopologyDraft shuffled = tested;
      rng.shuffle(shuffled.nodes);
      rng.shuffle(shuffled.edges);
      rng.shuffle(shuffled.groups);
      rng.shuffle(shuffled.aliases);
      rng.shuffle(shuffled.constraints);
      PT_REQUIRE(all_issues(shuffled) == first);
      PT_CHECK_EQ(verdict(shuffled), answer);
    }
  }
}

}  // namespace
