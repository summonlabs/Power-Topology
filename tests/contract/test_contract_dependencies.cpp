// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Dependency queries: closures, common dependencies, single points, blast radius
// and attachment verdicts, at their bounds and in the shapes facilities take.

#include <cstddef>
#include <locale>
#include <string>
#include <vector>

#include "contract/query_support.hpp"

namespace {

using namespace dccp::power_topology;
using ptest::build;
using ptest::bus;
using ptest::feed;
using ptest::feeds;
using ptest::gear;
using ptest::id;
using ptest::names;
using ptest::pdu;

const ClaimClass kPossible = ClaimClass::StructurallyPossible;
const ClaimClass kImpossible = ClaimClass::StructurallyImpossible;

/// u1 -> sw1 -> pdu1 -> c1, c2 -> l1, l2.
std::string single_feed() {
  return ptest::document_head() + feed("u1") + gear("sw1") + pdu("pdu1") +
         "node c1 circuit kind=branch in=pdu1\nnode c2 circuit kind=branch in=pdu1\n"
         "node l1 load_attachment_point attachment=single_corded consumer=asset:1\n"
         "node l2 load_attachment_point attachment=single_corded consumer=asset:2\n" +
         feeds("e1", "u1.source", "sw1.input") + feeds("e2", "sw1.output", "pdu1.input_a") +
         feeds("e3", "pdu1.output", "c1.line") + feeds("e4", "pdu1.output", "c2.line") +
         feeds("e5", "c1.load", "l1.attachment") + feeds("e6", "c2.load", "l2.attachment");
}

PT_TEST(contract_dependencies, a_closure_that_ends_at_its_depth_bound_is_complete) {
  // The last element is fed by one that is known already.
  const Topology topology = build(ptest::document_head() + ptest::sourceless_loop() + bus("tail") +
                                  feeds("x", "la.output", "tail.input"));
  auto exact = upstream_of(topology, id("tail"), ptest::depth(2));
  PT_REQUIRE_OK(exact);
  PT_CHECK_EQ(names(exact.value().elements), std::string("la,lb"));
  PT_CHECK_FALSE(exact.value().truncated);
  auto shorter = upstream_of(topology, id("tail"), ptest::depth(1));
  PT_REQUIRE_OK(shorter);
  PT_CHECK_EQ(names(shorter.value().elements), std::string("la"));
  PT_CHECK(shorter.value().truncated);
}

PT_TEST(contract_dependencies, a_closure_that_a_bound_emptied_never_claims_impossibility) {
  const Topology topology = build(ptest::reference_document());
  for (const QueryOptions& options : {ptest::depth(0), ptest::results(0), ptest::bounded(0, 0)}) {
    auto upstream = upstream_of(topology, id("lap-1"), options);
    PT_REQUIRE_OK(upstream);
    PT_CHECK(upstream.value().elements.empty());
    PT_CHECK(upstream.value().truncated);
    PT_CHECK(upstream.value().claim == kPossible);
    auto downstream = downstream_of(topology, id("util-a"), options);
    PT_REQUIRE_OK(downstream);
    PT_CHECK(downstream.value().elements.empty());
    PT_CHECK(downstream.value().truncated);
    PT_CHECK(downstream.value().claim == kPossible);
    auto blast = blast_radius(topology, id("util-a"), options);
    PT_REQUIRE_OK(blast);
    PT_CHECK(blast.value().electrically_downstream.empty());
    PT_CHECK(blast.value().truncated);
    PT_CHECK(blast.value().claim == kPossible);
    // Nothing is left out where there is nothing.
    auto end = downstream_of(topology, id("lap-1"), options);
    PT_REQUIRE_OK(end);
    PT_CHECK_FALSE(end.value().truncated);
    PT_CHECK(end.value().claim == kImpossible);
  }
}

PT_TEST(contract_dependencies, no_option_reaches_deeper_than_the_documented_bound) {
  const std::size_t edges = limits::kMaxQueryDepth + 40;
  const Topology topology = build(ptest::chain_document(edges));
  const NodeId last = id(ptest::chain_name(edges));
  auto upstream = upstream_of(topology, last, ptest::depth(100000));
  PT_REQUIRE_OK(upstream);
  PT_CHECK_EQ(upstream.value().elements.size(), limits::kMaxQueryDepth);
  PT_CHECK(upstream.value().truncated);
  auto common = common_dependencies(topology, {last}, ptest::depth(100000));
  PT_REQUIRE_OK(common);
  PT_CHECK_EQ(common.value().dependencies.size(), limits::kMaxQueryDepth);
  PT_CHECK(common.value().truncated);
}

PT_TEST(contract_dependencies, common_dependencies_beyond_the_depth_bound_are_reported_as_cut) {
  const Topology topology = build(ptest::reference_document());
  const std::vector<NodeId> subjects{id("c-a1"), id("c-b1")};
  // pdu, bus, transformer: nothing shared within three steps, the switchboards within five.
  auto cut = common_dependencies(topology, subjects, ptest::depth(3));
  PT_REQUIRE_OK(cut);
  PT_CHECK(cut.value().dependencies.empty());
  PT_CHECK(cut.value().truncated);
  PT_CHECK(cut.value().claim == kPossible);
  auto none = common_dependencies(topology, subjects, ptest::results(0));
  PT_REQUIRE_OK(none);
  PT_CHECK(none.value().truncated);
  PT_CHECK(none.value().claim == kPossible);
}

PT_TEST(contract_dependencies, common_dependencies_that_fit_the_depth_bound_are_complete) {
  const Topology topology = build(ptest::reference_document());
  auto exact = common_dependencies(topology, {id("lap-1")}, ptest::depth(6));
  PT_REQUIRE_OK(exact);
  PT_CHECK_EQ(exact.value().dependencies.size(), std::size_t{12});
  PT_CHECK_FALSE(exact.value().truncated);
}

PT_TEST(contract_dependencies, a_subject_is_not_its_own_single_point) {
  const Topology topology = build(single_feed());
  auto source = single_points_of_structural_dependency(topology, {id("u1")});
  PT_REQUIRE_OK(source);
  PT_CHECK_EQ(names(source.value().points), std::string());
  PT_CHECK(source.value().claim == kImpossible);
  PT_CHECK_FALSE(source.value().truncated);
  auto gear_only = single_points_of_structural_dependency(topology, {id("sw1")});
  PT_REQUIRE_OK(gear_only);
  PT_CHECK_EQ(names(gear_only.value().points), std::string("u1"));
}

PT_TEST(contract_dependencies, single_points_respect_every_option) {
  const Topology topology = build(single_feed());
  const std::vector<NodeId> subjects{id("c1"), id("c2")};
  auto two = single_points_of_structural_dependency(topology, subjects, ptest::results(2));
  PT_REQUIRE_OK(two);
  PT_CHECK_EQ(names(two.value().points), std::string("pdu1,sw1"));
  PT_CHECK(two.value().truncated);
  auto near = single_points_of_structural_dependency(topology, subjects, ptest::depth(2));
  PT_REQUIRE_OK(near);
  PT_CHECK_EQ(names(near.value().points), std::string("pdu1,sw1"));
  PT_CHECK(near.value().truncated);
  auto exact = single_points_of_structural_dependency(topology, subjects, ptest::bounded(3, 3));
  PT_REQUIRE_OK(exact);
  PT_CHECK_EQ(names(exact.value().points), std::string("pdu1,sw1,u1"));
  PT_CHECK_FALSE(exact.value().truncated);
}

PT_TEST(contract_dependencies, single_points_that_were_not_looked_at_are_not_denied) {
  const Topology topology = build(single_feed());
  QueryOptions no_candidates;
  no_candidates.max_candidates = 0;
  auto result = single_points_of_structural_dependency(topology, {id("c1")}, no_candidates);
  PT_REQUIRE_OK(result);
  PT_CHECK(result.value().points.empty());
  PT_CHECK(result.value().truncated);
  PT_CHECK(result.value().claim == kPossible);
}

PT_TEST(contract_dependencies, containment_peers_are_everybody_in_the_enclosure) {
  // The bus and the circuit it feeds stand in the same switchboard, next to a third element.
  const Topology topology = build(ptest::document_head() + feed("u") + gear("sw") + bus("b") + pdu("p") +
                                  "node c circuit kind=branch in=sw\n"
                                  "node l load_attachment_point attachment=single_corded consumer=asset:1\n"
                                  "edge k1 contains sw.enclosure -> b.enclosed\n"
                                  "edge k2 contains sw.enclosure -> p.enclosed\n" +
                                  feeds("e1", "u.source", "b.input") + feeds("e2", "b.output", "c.line") +
                                  feeds("e3", "c.load", "l.attachment"));
  auto blast = blast_radius(topology, id("b"));
  PT_REQUIRE_OK(blast);
  PT_CHECK_EQ(names(blast.value().electrically_downstream), std::string("c,l"));
  std::string peers;
  for (const ContainmentPeer& peer : blast.value().containment_peers) {
    peers += peer.node.str() + (peer.contains_origin ? "^" : peer.sibling ? "=" : "_") + " ";
  }
  PT_CHECK_EQ(peers, std::string("sw^ c= p= "));
  auto cut = blast_radius(topology, id("b"), ptest::results(2));
  PT_REQUIRE_OK(cut);
  PT_CHECK_EQ(cut.value().containment_peers.size(), std::size_t{2});
  PT_CHECK(cut.value().truncated);
}

PT_TEST(contract_dependencies, cords_that_share_an_element_without_a_source_are_not_diverse) {
  const std::string cords = pdu("pa") + pdu("pb") +
                            "node ca circuit kind=branch in=pa\nnode cb circuit kind=branch in=pb\n"
                            "node l load_attachment_point attachment=dual_corded consumer=asset:1\n" +
                            feeds("p1", "pa.output", "ca.line") + feeds("p2", "pb.output", "cb.line") +
                            feeds("p3", "ca.load", "l.attachment") + feeds("p4", "cb.load", "l.attachment");
  const std::string loop = ptest::sourceless_loop() + feeds("s1", "la.output", "pa.input_b") +
                           feeds("s2", "la.output", "pb.input_b");
  auto only_loop = validate_attachment(build(ptest::document_head() + cords + loop), id("l"));
  PT_REQUIRE_OK(only_loop);
  PT_CHECK_EQ(to_token(only_loop.value().verdict), std::string_view("non_independent_sources"));
  PT_CHECK_EQ(names(only_loop.value().shared_dependencies), std::string("la,lb"));

  const std::string own = feed("ua") + feed("ub") + feeds("u1", "ua.source", "pa.input_a") +
                          feeds("u2", "ub.source", "pb.input_a");
  auto beside_own_feeds = validate_attachment(build(ptest::document_head() + cords + loop + own), id("l"));
  PT_REQUIRE_OK(beside_own_feeds);
  PT_CHECK_EQ(to_token(beside_own_feeds.value().verdict), std::string_view("non_independent_sources"));
  PT_CHECK_EQ(names(beside_own_feeds.value().shared_dependencies), std::string("la,lb"));

  auto diverse = validate_attachment(build(ptest::document_head() + cords + own), id("l"));
  PT_REQUIRE_OK(diverse);
  PT_CHECK_EQ(to_token(diverse.value().verdict), std::string_view("well_formed"));
  PT_CHECK(diverse.value().shared_dependencies.empty());
}

PT_TEST(contract_dependencies, an_alias_asks_the_same_question_as_the_identity) {
  const Topology topology = build(std::string(ptest::reference_document()) + "alias load-old lap-1\n");
  auto by_alias = upstream_of(topology, id("load-old"));
  auto by_name = upstream_of(topology, id("lap-1"));
  PT_REQUIRE_OK(by_alias);
  PT_REQUIRE_OK(by_name);
  PT_CHECK_EQ(by_alias.value().origin.str(), std::string("lap-1"));
  PT_CHECK_EQ(names(by_alias.value().elements), names(by_name.value().elements));
  auto twice = common_dependencies(topology, {id("load-old"), id("lap-1"), id("pdu-a-legacy")});
  PT_REQUIRE_OK(twice);
  PT_CHECK_EQ(names(twice.value().subjects), std::string("lap-1,pdu-a"));
  auto report = validate_attachment(topology, id("load-old"));
  PT_REQUIRE_OK(report);
  PT_CHECK_EQ(report.value().attachment_point.str(), std::string("lap-1"));
  auto points = single_points_of_structural_dependency(topology, {id("load-old"), id("lap-1")});
  PT_REQUIRE_OK(points);
  PT_CHECK_EQ(names(points.value().subjects), std::string("lap-1"));
}

struct GroupedDigits : std::numpunct<char> {
  char do_thousands_sep() const override { return '.'; }
  std::string do_grouping() const override { return "\3"; }
};

PT_TEST(contract_dependencies, descriptions_do_not_depend_on_the_locale_of_the_program) {
  const Topology topology =
      build(ptest::document_head() + feed("u") + pdu("p") +
            "node c circuit kind=branch in=p\n"
            "node l load_attachment_point attachment=single_corded consumer=asset:1@123456\n" +
            feeds("e1", "u.source", "p.input_a") + feeds("e2", "p.output", "c.line") + feeds("e3", "c.load", "l.attachment"));
  const Node* load = topology.find_node(id("l"));
  PT_REQUIRE(load != nullptr);
  const std::string plain = describe_node(topology, *load);
  const std::locale before = std::locale::global(std::locale(std::locale::classic(), new GroupedDigits));
  const std::string grouped = describe_node(topology, *load);
  std::locale::global(before);
  PT_CHECK_EQ(grouped, plain);
  PT_CHECK(plain.find("@123456") != std::string::npos);
}

PT_TEST(contract_dependencies, the_number_of_subjects_is_bounded) {
  const Topology topology = build(ptest::chain_document(limits::kMaxPathQuerySubjects));
  std::vector<NodeId> subjects;
  for (std::size_t index = 1; index <= limits::kMaxPathQuerySubjects; ++index) {
    subjects.push_back(id(ptest::chain_name(index)));
  }
  PT_CHECK_OK(common_dependencies(topology, subjects));
  PT_CHECK_OK(single_points_of_structural_dependency(topology, subjects));
  subjects.push_back(id(ptest::chain_name(0)));
  PT_CHECK_ERROR(common_dependencies(topology, subjects), ErrorCode::LimitExceeded);
  PT_CHECK_ERROR(single_points_of_structural_dependency(topology, subjects), ErrorCode::LimitExceeded);
}

}  // namespace
