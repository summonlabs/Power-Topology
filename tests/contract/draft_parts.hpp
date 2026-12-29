// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Drafts put together by hand, past the checking create() helpers, so that a case can hold
// exactly the defect it is about.

#ifndef POWER_TOPOLOGY_TESTS_CONTRACT_DRAFT_PARTS_HPP
#define POWER_TOPOLOGY_TESTS_CONTRACT_DRAFT_PARTS_HPP

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "test_framework.hpp"

#include "dccp/power_topology/canonical.hpp"
#include "dccp/power_topology/model.hpp"
#include "dccp/power_topology/result.hpp"
#include "dccp/power_topology/topology.hpp"
#include "validate_internal.hpp"

namespace parts {

using namespace dccp::power_topology;

inline ExternalRef reference(ExternalRefKind kind, std::string identity, std::uint64_t generation = 0) {
  ExternalRef made;
  made.kind = kind;
  made.identity = std::move(identity);
  made.generation = ExternalGeneration(generation);
  return made;
}

inline Node node(std::string_view name, NodeAttributes attributes) {
  Node made;
  made.id = NodeId::parse(name).value();
  made.attributes = std::move(attributes);
  return made;
}

inline Node bus(std::string_view name, VoltageClass voltage = VoltageClass::LowVoltage) {
  BusAttributes attributes;
  attributes.voltage = voltage;
  return node(name, attributes);
}

inline Node feed(std::string_view name, std::optional<VoltageClass> voltage = std::nullopt) {
  UtilityFeedAttributes attributes;
  attributes.nominal_voltage = voltage;
  return node(name, attributes);
}

inline Node gear(std::string_view name, SwitchgearKind kind = SwitchgearKind::MainSwitchboard,
                 VoltageClass voltage = VoltageClass::LowVoltage) {
  SwitchgearAttributes attributes;
  attributes.kind = kind;
  attributes.voltage = voltage;
  return node(name, attributes);
}

inline Node transformer(std::string_view name, std::optional<VoltageClass> tertiary = std::nullopt) {
  TransformerAttributes attributes;
  attributes.primary_class = VoltageClass::MediumVoltage;
  attributes.secondary_class = VoltageClass::LowVoltage;
  attributes.tertiary_class = tertiary;
  return node(name, attributes);
}

inline Node circuit(std::string_view name, CircuitKind kind = CircuitKind::Branch) {
  CircuitAttributes attributes;
  attributes.kind = kind;
  return node(name, attributes);
}

inline Node load(std::string_view name, AttachmentKind attachment = AttachmentKind::SingleCorded) {
  LoadAttachmentPointAttributes attributes;
  attributes.attachment = attachment;
  attributes.consumer = reference(ExternalRefKind::Consumer, "rack-7");
  return node(name, attributes);
}

inline Endpoint at(std::string_view name, PortRole port) { return Endpoint{NodeId::parse(name).value(), port}; }

inline Edge edge(std::string_view name, EdgeKind kind, Endpoint from, Endpoint to) {
  Edge made;
  made.id = EdgeId::parse(name).value();
  made.kind = kind;
  made.from = std::move(from);
  made.to = std::move(to);
  return made;
}

inline Edge feeds(std::string_view name, std::string_view from, std::string_view to) {
  return edge(name, EdgeKind::Feeds, at(from, PortRole::Output), at(to, PortRole::Input));
}

inline Edge tie(std::string_view name, std::string_view from, std::string_view to) {
  return edge(name, EdgeKind::Tie, at(from, PortRole::Tie), at(to, PortRole::Tie));
}

inline Edge contains(std::string_view name, std::string_view container, std::string_view contained) {
  return edge(name, EdgeKind::Contains, at(container, PortRole::Enclosure), at(contained, PortRole::Enclosed));
}

inline Alias alias(std::string_view name, std::string_view target) {
  Alias made;
  made.id = AliasId::parse(name).value();
  made.target = NodeId::parse(target).value();
  return made;
}

inline RedundancyMember member(std::string_view name, std::optional<ExternalRef> domain = std::nullopt) {
  RedundancyMember made;
  made.node = NodeId::parse(name).value();
  made.declared = std::string(name);
  made.failure_domain = std::move(domain);
  return made;
}

inline RedundancyGroup group(std::string_view name, std::vector<RedundancyMember> members, bool distinct = false,
                             bool independent = false) {
  RedundancyGroup made;
  made.id = RedundancyGroupId::parse(name).value();
  made.scheme = RedundancyScheme::TwoN;
  made.members = std::move(members);
  made.require_distinct_failure_domains = distinct;
  made.require_independent_paths = independent;
  return made;
}

inline ExclusivityConstraint exclusive(std::string_view name, std::vector<Endpoint> members, std::uint32_t most = 1) {
  ExclusivityConstraint made;
  made.id = ExclusivityConstraintId::parse(name).value();
  made.members = std::move(members);
  made.max_energized = most;
  return made;
}

inline TopologyDraft draft(std::vector<Node> nodes, std::vector<Edge> edges = {}) {
  TopologyDraft made;
  made.facility = reference(ExternalRefKind::Facility, "dc-1", 7);
  made.provenance.producer = "contract";
  made.nodes = std::move(nodes);
  made.edges = std::move(edges);
  return made;
}

/// "CODE subject" of the primary issue, "valid" without one. The report and create() have to agree.
inline std::string verdict(const TopologyDraft& tested) {
  const ValidationReport report = Topology::validate_draft(tested);
  const Result<Topology> created = Topology::create_first(tested);
  if (report.valid()) {
    return created.has_value() ? std::string("valid") : "only the report is valid: " + created.error().to_string();
  }
  const ValidationIssue& primary = *report.primary();
  if (created.has_value()) {
    return "created in spite of " + std::string(error_code_name(primary.code));
  }
  if (created.error().code() != primary.code || created.error().subject() != primary.subject) {
    return "two answers: " + std::string(error_code_name(primary.code)) + " and " + created.error().to_string();
  }
  return std::string(error_code_name(primary.code)) + " " + primary.subject;
}

inline std::string expected(ErrorCode code, std::string_view subject) {
  return std::string(error_code_name(code)) + " " + std::string(subject);
}

/// "CODE subject" of every issue, in the order of the report.
inline std::vector<std::string> all_issues(const TopologyDraft& tested) {
  std::vector<std::string> found;
  const ValidationReport report = Topology::validate_draft(tested);
  for (const ValidationIssue& issue : report.issues) {
    found.push_back(expected(issue.code, issue.subject));
  }
  return found;
}

/// The bytes a store holds for a draft, whatever create() says about it today.
inline std::string stored_image(const TopologyDraft& content) {
  internal::CanonicalTables tables;
  internal::canonicalize_tables(content, tables);
  TopologyHeader header;
  header.generation = TopologyGeneration(1);
  header.facility = content.facility;
  header.provenance = content.provenance;
  const Result<std::string> bytes =
      encode_topology(header, tables.nodes, tables.edges, tables.groups, tables.aliases, tables.constraints);
  PT_REQUIRE_OK(bytes);
  return bytes.value();
}

}  // namespace parts

#endif  // POWER_TOPOLOGY_TESTS_CONTRACT_DRAFT_PARTS_HPP
