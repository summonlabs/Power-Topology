// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Small helpers of the query and diff contract suites: a document in, plain text out.

#ifndef POWER_TOPOLOGY_TESTS_CONTRACT_QUERY_SUPPORT_HPP
#define POWER_TOPOLOGY_TESTS_CONTRACT_QUERY_SUPPORT_HPP

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "dccp/power_topology/diff.hpp"
#include "dccp/power_topology/import.hpp"
#include "dccp/power_topology/query.hpp"
#include "dccp/power_topology/topology.hpp"

#include "store_support.hpp"
#include "test_framework.hpp"

namespace ptest {

inline dccp::power_topology::NodeId id(std::string_view text) {
  auto parsed = dccp::power_topology::NodeId::parse(text);
  PT_REQUIRE_OK(parsed);
  return parsed.value();
}

inline dccp::power_topology::TopologyDraft draft_of(const std::string& document) {
  auto draft = dccp::power_topology::parse_import(document);
  PT_REQUIRE_OK(draft);
  return draft.value();
}

inline dccp::power_topology::Topology build(const dccp::power_topology::TopologyDraft& draft) {
  auto created = dccp::power_topology::Topology::create_first(draft);
  PT_REQUIRE_OK(created);
  return created.value();
}

inline dccp::power_topology::Topology build(const std::string& document) { return build(draft_of(document)); }

/// The two lines every document starts with.
inline std::string document_head() {
  return "facility facility:dc-q@1\nprovenance producer=\"contract\" origin=authored witness=\"queries\"\n";
}

inline std::string bus(const std::string& name) { return "node " + name + " bus kind=main voltage=low_voltage\n"; }

inline std::string gear(const std::string& name) {
  return "node " + name + " switchgear kind=main_switchboard voltage=low_voltage\n";
}

inline std::string feed(const std::string& name) {
  return "node " + name + " utility_feed class=primary voltage=low_voltage\n";
}

inline std::string pdu(const std::string& name) { return "node " + name + " pdu kind=floor voltage=low_voltage\n"; }

inline std::string feeds(const std::string& edge, const std::string& from, const std::string& to) {
  return "edge " + edge + " feeds " + from + " -> " + to + "\n";
}

inline std::string tie(const std::string& edge, const std::string& from, const std::string& to) {
  return "edge " + edge + " tie " + from + ".tie -> " + to + ".tie\n";
}

inline std::string names(const std::vector<dccp::power_topology::NodeId>& nodes) {
  std::string out;
  for (const auto& node : nodes) {
    out += (out.empty() ? "" : ",") + node.str();
  }
  return out;
}

inline std::string names(const std::vector<dccp::power_topology::ReachedElement>& elements) {
  std::string out;
  for (const auto& element : elements) {
    out += (out.empty() ? "" : ",") + element.node.str();
  }
  return out;
}

inline std::string names(const std::vector<dccp::power_topology::DependencyPoint>& points) {
  std::string out;
  for (const auto& point : points) {
    out += (out.empty() ? "" : ",") + point.node.str();
  }
  return out;
}

inline std::string nodes_of(const dccp::power_topology::PowerPath& path) { return names(path.nodes); }

inline dccp::power_topology::QueryOptions bounded(std::size_t max_depth, std::size_t max_results) {
  dccp::power_topology::QueryOptions options;
  options.max_depth = max_depth;
  options.max_results = max_results;
  return options;
}

inline dccp::power_topology::QueryOptions depth(std::size_t max_depth) {
  dccp::power_topology::QueryOptions options;
  options.max_depth = max_depth;
  return options;
}

inline dccp::power_topology::QueryOptions results(std::size_t max_results) {
  dccp::power_topology::QueryOptions options;
  options.max_results = max_results;
  return options;
}

/// Buses n0 -> n1 -> ... -> n<edges>; the identities sort in the order of the chain.
inline std::string chain_document(std::size_t edges) {
  const auto name = [](std::size_t index) {
    const std::string digits = std::to_string(index);
    return "n" + std::string(digits.size() < 6 ? 6 - digits.size() : 0, '0') + digits;
  };
  std::string document = document_head();
  for (std::size_t index = 0; index <= edges; ++index) {
    document += bus(name(index));
  }
  for (std::size_t index = 0; index < edges; ++index) {
    document += feeds("e" + name(index), name(index) + ".output", name(index + 1) + ".input");
  }
  return document;
}

inline std::string chain_name(std::size_t index) {
  const std::string digits = std::to_string(index);
  return "n" + std::string(digits.size() < 6 ? 6 - digits.size() : 0, '0') + digits;
}

/// d0 feeds x0 and y0, both feed d1, and so on: 2^count paths from d0 to d<count>.
inline std::string diamonds_document(std::size_t count) {
  std::string document = document_head() + bus("d0");
  for (std::size_t index = 0; index < count; ++index) {
    const std::string here = std::to_string(index);
    const std::string next = std::to_string(index + 1);
    document += bus("x" + here) + bus("y" + here) + bus("d" + next);
    document += feeds("e1-" + here, "d" + here + ".output", "x" + here + ".input");
    document += feeds("e2-" + here, "d" + here + ".output", "y" + here + ".input");
    document += feeds("e3-" + here, "x" + here + ".output", "d" + next + ".input");
    document += feeds("e4-" + here, "y" + here + ".output", "d" + next + ".input");
  }
  return document;
}

/// Two buses that feed each other and have no source, one branch circuit and its load.
inline std::string sourceless_loop() {
  return bus("la") + bus("lb") + feeds("l-ab", "la.output", "lb.input") + feeds("l-ba", "lb.output", "la.input");
}

}  // namespace ptest

#endif  // POWER_TOPOLOGY_TESTS_CONTRACT_QUERY_SUPPORT_HPP
