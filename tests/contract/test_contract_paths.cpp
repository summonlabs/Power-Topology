// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Possible paths: what a bound may and may not hide, the work a query costs, and
// the facts every listed path carries.

#include <cstddef>
#include <cstdint>
#include <limits>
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
using ptest::pdu;
using ptest::tie;

PathQueryResult paths_of(const Topology& topology, const std::string& from, const std::string& to,
                         const QueryOptions& options = {}) {
  auto result = possible_paths(topology, id(from), id(to), options);
  PT_REQUIRE_OK(result);
  return result.value();
}

std::string signature(const PathQueryResult& result) {
  std::string out;
  for (const PowerPath& path : result.paths) {
    for (const EdgeId& edge : path.edges) {
      out += edge.str() + " ";
    }
    out += "| ";
  }
  return out;
}

// -- What a bound may hide ---------------------------------------------------

PT_TEST(contract_paths, a_search_that_a_bound_cut_never_claims_impossibility) {
  const Topology topology = build(ptest::reference_document());
  for (const QueryOptions& options : {ptest::depth(0), ptest::depth(3), ptest::depth(5), ptest::results(0)}) {
    const PathQueryResult result = paths_of(topology, "util-a", "lap-1", options);
    PT_CHECK(result.paths.empty());
    PT_CHECK(result.truncated);
    PT_CHECK_EQ(to_token(result.claim), to_token(ClaimClass::StructurallyPossible));
  }
}

PT_TEST(contract_paths, an_element_that_cannot_be_fed_is_impossible_under_every_bound) {
  const Topology topology = build(ptest::reference_document());
  for (const QueryOptions& options : {QueryOptions{}, ptest::depth(0), ptest::depth(1), ptest::results(0)}) {
    const PathQueryResult result = paths_of(topology, "lap-1", "util-a", options);
    PT_CHECK(result.paths.empty());
    PT_CHECK_FALSE(result.truncated);
    PT_CHECK_EQ(to_token(result.claim), to_token(ClaimClass::StructurallyImpossible));
  }
}

PT_TEST(contract_paths, exactly_as_many_paths_as_allowed_is_a_complete_answer) {
  const Topology topology = build(ptest::reference_document());
  const PathQueryResult exact = paths_of(topology, "util-a", "lap-1", ptest::results(2));
  PT_CHECK_EQ(exact.paths.size(), std::size_t{2});
  PT_CHECK_FALSE(exact.truncated);
  const PathQueryResult one_less = paths_of(topology, "util-a", "lap-1", ptest::results(1));
  PT_CHECK_EQ(one_less.paths.size(), std::size_t{1});
  PT_CHECK(one_less.truncated);
}

PT_TEST(contract_paths, the_documented_number_of_paths_is_complete_and_one_more_is_not) {
  // 2^9 is the documented bound.
  const Topology nine = build(ptest::diamonds_document(9));
  const PathQueryResult complete = paths_of(nine, "d0", "d9");
  PT_CHECK_EQ(complete.paths.size(), limits::kMaxPathCount);
  PT_CHECK_FALSE(complete.truncated);
  const Topology ten = build(ptest::diamonds_document(10));
  const PathQueryResult cut = paths_of(ten, "d0", "d10", ptest::results(100000));
  PT_CHECK_EQ(cut.paths.size(), limits::kMaxPathCount);
  PT_CHECK(cut.truncated);
}

PT_TEST(contract_paths, depth_counts_the_same_for_paths_and_dependencies) {
  const Topology topology = build(ptest::reference_document());
  auto upstream = upstream_of(topology, id("lap-1"), ptest::depth(6));
  PT_REQUIRE_OK(upstream);
  PT_CHECK(ptest::names(upstream.value().elements).find("util-a") != std::string::npos);
  // The direct path has six edges, the one over the tie has seven.
  const PathQueryResult six = paths_of(topology, "util-a", "lap-1", ptest::depth(6));
  PT_REQUIRE(six.paths.size() == 1);
  PT_CHECK_EQ(ptest::nodes_of(six.paths[0]), std::string("util-a,sw-a,xfmr-1,bus-a,pdu-a,c-a1,lap-1"));
  PT_CHECK(six.truncated);
  const PathQueryResult seven = paths_of(topology, "util-a", "lap-1", ptest::depth(7));
  PT_CHECK_EQ(seven.paths.size(), std::size_t{2});
  PT_CHECK_FALSE(seven.truncated);
}

PT_TEST(contract_paths, the_documented_path_length_bound_holds) {
  const Topology longest = build(ptest::chain_document(limits::kMaxPathLength));
  const PathQueryResult whole = paths_of(longest, "n000000", ptest::chain_name(limits::kMaxPathLength));
  PT_REQUIRE(whole.paths.size() == 1);
  PT_CHECK_EQ(whole.paths[0].edges.size(), limits::kMaxPathLength);
  PT_CHECK_FALSE(whole.truncated);

  const Topology longer = build(ptest::chain_document(limits::kMaxPathLength + 1));
  const PathQueryResult cut = paths_of(longer, "n000000", ptest::chain_name(limits::kMaxPathLength + 1));
  PT_CHECK(cut.paths.empty());
  PT_CHECK(cut.truncated);
  PT_CHECK_EQ(to_token(cut.claim), to_token(ClaimClass::StructurallyPossible));
}

PT_TEST(contract_paths, no_option_makes_the_search_deeper_than_documented) {
  const Topology topology = build(ptest::chain_document(20000));
  const PathQueryResult result = paths_of(topology, "n000000", ptest::chain_name(20000),
                                          ptest::depth(std::numeric_limits<std::size_t>::max()));
  PT_CHECK(result.paths.empty());
  PT_CHECK(result.truncated);
  PT_CHECK_EQ(to_token(result.claim), to_token(ClaimClass::StructurallyPossible));
}

// -- Bounded work ------------------------------------------------------------

PT_TEST(contract_paths, branches_that_never_reach_the_destination_cost_no_search) {
  std::string document = ptest::diamonds_document(40) + bus("island") + bus("near");
  document += feeds("z-near", "d0.output", "near.input");
  const Topology topology = build(document);
  const PathQueryResult island = paths_of(topology, "d0", "island");
  PT_CHECK(island.paths.empty());
  PT_CHECK_FALSE(island.truncated);
  PT_CHECK_EQ(to_token(island.claim), to_token(ClaimClass::StructurallyImpossible));
  const PathQueryResult near = paths_of(topology, "d0", "near");
  PT_CHECK_EQ(near.paths.size(), std::size_t{1});
  PT_CHECK_FALSE(near.truncated);
}

PT_TEST(contract_paths, paths_beyond_the_depth_bound_cost_no_search) {
  const Topology topology = build(ptest::diamonds_document(40));
  const PathQueryResult result = paths_of(topology, "d0", "d40", ptest::depth(60));
  PT_CHECK(result.paths.empty());
  PT_CHECK(result.truncated);
  PT_CHECK_EQ(to_token(result.claim), to_token(ClaimClass::StructurallyPossible));
}

PT_TEST(contract_paths, a_mesh_of_ties_behind_the_origin_costs_no_search) {
  std::string document = ptest::document_head() + bus("dest");
  const std::size_t count = 15;
  for (std::size_t index = 0; index < count; ++index) {
    const std::string name = std::to_string(100 + index);
    document += feed("u" + name) + gear("s" + name) + feeds("a" + name, "u" + name + ".source", "s" + name + ".input");
  }
  for (std::size_t first = 0; first < count; ++first) {
    for (std::size_t second = first + 1; second < count; ++second) {
      const std::string one = std::to_string(100 + first);
      const std::string two = std::to_string(100 + second);
      document += tie("t" + one + "-" + two, "s" + one, "s" + two);
    }
  }
  // Only the origin feeds the destination: whoever leaves it over a tie cannot come back.
  document += feeds("z", "s100.output", "dest.input");
  const Topology topology = build(document);
  const PathQueryResult result = paths_of(topology, "s100", "dest");
  PT_REQUIRE(result.paths.size() == 1);
  PT_CHECK_EQ(ptest::nodes_of(result.paths[0]), std::string("s100,dest"));
  PT_CHECK_FALSE(result.truncated);
}

// -- Facts of a path -----------------------------------------------------------

PT_TEST(contract_paths, a_path_counts_the_sources_of_its_origin) {
  const Topology topology = build(ptest::reference_document());
  for (const auto& [origin, sources] : std::vector<std::pair<std::string, std::size_t>>{
           {"util-a", 1}, {"sw-a", 2}, {"pdu-b", 2}, {"c-a1", 2}}) {
    const PathQueryResult result = paths_of(topology, origin, "lap-1");
    PT_CHECK_FALSE(result.paths.empty());
    for (const PowerPath& path : result.paths) {
      PT_CHECK_EQ(path.origin_source_count, sources);
    }
  }
  QueryOptions untied;
  untied.follow_ties = false;
  const PathQueryResult without_ties = paths_of(topology, "sw-a", "lap-1", untied);
  PT_CHECK_EQ(without_ties.paths.size(), std::size_t{1});
  for (const PowerPath& path : without_ties.paths) {
    PT_CHECK_EQ(path.origin_source_count, std::size_t{1});
  }
}

PT_TEST(contract_paths, a_pdu_that_is_fed_twice_counts_as_an_element_with_exclusive_inputs) {
  const std::string one_input = ptest::document_head() + feed("u1") + feed("u2") + pdu("p") + bus("b") +
                                feeds("e1", "u1.source", "p.input_a") + feeds("e3", "p.output", "b.input");
  const Topology single = build(one_input);
  PT_REQUIRE(paths_of(single, "u1", "b").paths.size() == 1);
  PT_CHECK_FALSE(paths_of(single, "u1", "b").paths[0].crosses_transfer);
  const Topology dual = build(one_input + feeds("e2", "u2.source", "p.input_b"));
  PT_REQUIRE(paths_of(dual, "u1", "b").paths.size() == 1);
  PT_CHECK(paths_of(dual, "u1", "b").paths[0].crosses_transfer);
}

PT_TEST(contract_paths, two_connections_to_the_two_inputs_of_one_device_are_two_paths) {
  const Topology topology =
      build(ptest::document_head() + feed("u1") + pdu("p") + bus("b") + feeds("e1", "u1.source", "p.input_a") +
            feeds("e2", "u1.source", "p.input_b") + feeds("e3", "p.output", "b.input"));
  const PathQueryResult result = paths_of(topology, "u1", "b");
  PT_REQUIRE(result.paths.size() == 2);
  PT_CHECK_EQ(signature(result), std::string("e1 e3 | e2 e3 | "));
  PT_REQUIRE(result.exclusive_pairs.size() == 1);
  PT_CHECK_EQ(to_token(result.exclusive_pairs[0].reason), std::string_view("shared_dual_input_device"));
  PT_CHECK_EQ(result.exclusive_pairs[0].witness, std::string("p"));
}

PT_TEST(contract_paths, the_origin_is_its_own_destination_by_the_empty_path) {
  const Topology topology = build(ptest::reference_document());
  const PathQueryResult result = paths_of(topology, "sw-a", "sw-a");
  PT_REQUIRE(result.paths.size() == 1);
  PT_CHECK_EQ(ptest::nodes_of(result.paths[0]), std::string("sw-a"));
  PT_CHECK(result.paths[0].edges.empty());
  PT_CHECK_FALSE(result.truncated);
}

PT_TEST(contract_paths, containment_never_conducts) {
  // The circuit is contained by one PDU and fed by the other.
  const Topology topology = build(ptest::document_head() + feed("u") + pdu("pa") + pdu("pb") +
                                  "node c circuit kind=branch in=pb\n"
                                  "node l load_attachment_point attachment=single_corded consumer=asset:x\n" +
                                  feeds("e1", "u.source", "pa.input_a") + feeds("e2", "pa.output", "c.line") +
                                  feeds("e3", "c.load", "l.attachment"));
  PT_CHECK_EQ(to_token(paths_of(topology, "pb", "c").claim), to_token(ClaimClass::StructurallyImpossible));
  PT_CHECK_EQ(to_token(paths_of(topology, "pb", "l").claim), to_token(ClaimClass::StructurallyImpossible));
  PT_CHECK_EQ(paths_of(topology, "u", "l").paths.size(), std::size_t{1});
}

PT_TEST(contract_paths, paths_exclude_one_another_when_they_need_more_members_than_allowed) {
  const std::string body = ptest::document_head() + bus("b0") + gear("s1") + gear("s2") + gear("s3") + bus("b1") +
                           feeds("a1", "b0.output", "s1.input") + feeds("a2", "b0.output", "s2.input") +
                           feeds("a3", "b0.output", "s3.input") + feeds("c1", "s1.output", "b1.input") +
                           feeds("c2", "s2.output", "b1.input") + feeds("c3", "s3.output", "b1.input");
  // The first path needs two of the three, the second one the third: together three of at most two.
  const Topology topology = build(body + "exclusive x max=2 s1.input s1.output s2.output\n");
  const PathQueryResult result = paths_of(topology, "b0", "b1");
  PT_REQUIRE(result.paths.size() == 3);
  PT_REQUIRE(result.exclusive_pairs.size() == 1);
  PT_CHECK_EQ(result.exclusive_pairs[0].first, std::size_t{0});
  PT_CHECK_EQ(result.exclusive_pairs[0].second, std::size_t{1});
  PT_CHECK_EQ(result.exclusive_pairs[0].witness, std::string("x"));
  // One member each: two of at most two may be energized together.
  const Topology allowed = build(body + "exclusive x max=2 s1.output s2.output s3.output\n");
  PT_CHECK(paths_of(allowed, "b0", "b1").exclusive_pairs.empty());
}

// -- Order of the answers --------------------------------------------------------

PT_TEST(contract_paths, the_order_does_not_depend_on_the_end_a_tie_was_written_from) {
  const std::string body = ptest::document_head() + feed("uo") + feed("up") + feed("uq") + gear("so") + gear("sp") +
                           gear("sq") + bus("z") + feeds("a1", "uo.source", "so.input") +
                           feeds("a2", "up.source", "sp.input") + feeds("a3", "uq.source", "sq.input") +
                           feeds("b1", "sp.output", "z.input") + feeds("b2", "sq.output", "z.input");
  std::vector<std::string> answers;
  for (int spelling = 0; spelling < 4; ++spelling) {
    const Topology topology = build(body + ((spelling & 1) != 0 ? tie("t1", "sp", "so") : tie("t1", "so", "sp")) +
                                    ((spelling & 2) != 0 ? tie("t2", "sq", "so") : tie("t2", "so", "sq")));
    std::string answer = signature(paths_of(topology, "so", "z")) + signature(paths_of(topology, "so", "z", ptest::results(1)));
    auto downstream = downstream_of(topology, id("so"));
    PT_REQUIRE_OK(downstream);
    for (const ReachedElement& element : downstream.value().elements) {
      answer += element.node.str() + " over " + element.via_edge.str() + "; ";
    }
    auto upstream = upstream_of(topology, id("so"));
    PT_REQUIRE_OK(upstream);
    for (const ReachedElement& element : upstream.value().elements) {
      answer += element.node.str() + " over " + element.via_edge.str() + "; ";
    }
    answers.push_back(answer);
  }
  PT_CHECK_EQ(answers[1], answers[0]);
  PT_CHECK_EQ(answers[2], answers[0]);
  PT_CHECK_EQ(answers[3], answers[0]);
}

}  // namespace
