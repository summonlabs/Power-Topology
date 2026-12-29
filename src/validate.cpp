// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.

#include "validate_internal.hpp"

#include <algorithm>
#include <cstddef>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

#include "dccp/power_topology/limits.hpp"
#include "dccp/power_topology/text.hpp"

namespace dccp::power_topology::internal {
namespace {

void add(ValidationReport& report, ErrorCode code, std::string message, std::string subject) {
  ValidationIssue issue;
  issue.code = code;
  issue.message = std::move(message);
  issue.subject = std::move(subject);
  report.issues.push_back(std::move(issue));
}

bool is_class_change_port(NodeKind kind, PortRole port) noexcept {
  return kind == NodeKind::Transformer && port == PortRole::Primary;
}

bool is_distribution_kind(NodeKind kind) noexcept {
  switch (kind) {
    case NodeKind::Switchgear:
    case NodeKind::Transformer:
    case NodeKind::Ups:
    case NodeKind::Bus:
    case NodeKind::Pdu:
    case NodeKind::TransferLink:
      return true;
    default:
      return false;
  }
}

bool is_feeder_target(NodeKind kind, PortRole port) noexcept {
  if (!is_distribution_kind(kind)) {
    return false;
  }
  return is_input_port(port) && port != PortRole::Attachment;
}

/// False for a value outside its enumeration, which no canonical image can hold.
template <class Enum>
bool is_defined(Enum value) noexcept {
  return to_token(value) != "unknown";
}

template <class Enum>
bool is_defined(const std::optional<Enum>& value) noexcept {
  return !value.has_value() || is_defined(*value);
}

bool attributes_defined(const Node& node) noexcept {
  switch (node.kind()) {
    case NodeKind::UtilityFeed:
      return is_defined(node.as_utility_feed()->feed_class) && is_defined(node.as_utility_feed()->nominal_voltage);
    case NodeKind::Switchgear:
      return is_defined(node.as_switchgear()->kind) && is_defined(node.as_switchgear()->voltage);
    case NodeKind::Transformer:
      return is_defined(node.as_transformer()->primary_class) && is_defined(node.as_transformer()->secondary_class) &&
             is_defined(node.as_transformer()->tertiary_class) && is_defined(node.as_transformer()->winding);
    case NodeKind::Ups:
      return is_defined(node.as_ups()->topology) && is_defined(node.as_ups()->voltage);
    case NodeKind::Bus:
      return is_defined(node.as_bus()->kind) && is_defined(node.as_bus()->voltage);
    case NodeKind::Pdu:
      return is_defined(node.as_pdu()->kind) && is_defined(node.as_pdu()->voltage);
    case NodeKind::Circuit:
      return is_defined(node.as_circuit()->kind) && is_defined(node.as_circuit()->voltage);
    case NodeKind::TransferLink:
      return is_defined(node.as_transfer_link()->kind) && is_defined(node.as_transfer_link()->transition) &&
             is_defined(node.as_transfer_link()->voltage);
    case NodeKind::LoadAttachmentPoint:
      return is_defined(node.as_load_attachment_point()->attachment) &&
             is_defined(node.as_load_attachment_point()->consumer.kind);
  }
  return false;
}

/// False for a port the kind allows but this node does not have: the tertiary
/// of a transformer that declares none, a second input of a switchgear that is
/// no transfer switch.
bool port_present(const Node& node, PortRole port) noexcept {
  if (const auto* transformer = node.as_transformer(); transformer != nullptr && port == PortRole::Tertiary) {
    return transformer->tertiary_class.has_value();
  }
  if (const auto* gear = node.as_switchgear();
      gear != nullptr && (port == PortRole::InputA || port == PortRole::InputB)) {
    return gear->kind == SwitchgearKind::AutomaticTransferSwitch || gear->kind == SwitchgearKind::StaticTransferSwitch;
  }
  return true;
}

struct StageContext {
  const CanonicalTables& tables;
  ValidationReport& report;
  /// Edges in identity order, the order in which the stages report them.
  const std::vector<const Edge*>& edges_by_id;
  /// A stored generation is held to the rules it was published under.
  bool stored = false;
  bool stop = false;
};

/// Puts the issues of one stage into subject order.
void order_issues(ValidationReport& report, std::size_t first) {
  std::stable_sort(report.issues.begin() + static_cast<std::ptrdiff_t>(first), report.issues.end(),
                   [](const ValidationIssue& lhs, const ValidationIssue& rhs) {
                     return std::tie(lhs.subject, lhs.code, lhs.message) < std::tie(rhs.subject, rhs.code, rhs.message);
                   });
}

// -- stage 0: shape ---------------------------------------------------------

void stage_shape(StageContext& context, const TopologyDraft& draft) {
  const CanonicalTables& tables = context.tables;
  const std::size_t first_issue = context.report.issues.size();
  if (tables.nodes.size() > limits::kMaxNodeCount) {
    add(context.report, ErrorCode::LimitExceeded, "node count exceeds the configured bound", "nodes");
  }
  if (tables.edges.size() > limits::kMaxEdgeCount) {
    add(context.report, ErrorCode::LimitExceeded, "edge count exceeds the configured bound", "edges");
  }
  if (tables.groups.size() > limits::kMaxRedundancyGroupCount) {
    add(context.report, ErrorCode::LimitExceeded, "redundancy group count exceeds the configured bound", "groups");
  }
  if (tables.aliases.size() > limits::kMaxAliasCount) {
    add(context.report, ErrorCode::LimitExceeded, "alias count exceeds the configured bound", "aliases");
  }
  if (tables.constraints.size() > limits::kMaxExclusivityConstraintCount) {
    add(context.report, ErrorCode::LimitExceeded, "exclusivity constraint count exceeds the configured bound",
        "constraints");
  }

  for (const Node& node : tables.nodes) {
    const std::string subject = node.id.str();
    if (node.id.empty()) {
      add(context.report, ErrorCode::MalformedIdentifier, "node identity must not be empty", subject);
      continue;
    }
    if (!is_valid_identifier_syntax(node.id.value())) {
      add(context.report, ErrorCode::MalformedIdentifier, "node identity does not match the identifier grammar",
          subject);
    }
    if (!node.display_name.empty() && !is_valid_display_text(node.display_name, limits::kMaxDisplayNameBytes)) {
      add(context.report, ErrorCode::TextTooLong, "node display name is invalid or exceeds the configured bound",
          subject);
    }
    if (node.references.size() > limits::kMaxNodeReferences) {
      add(context.report, ErrorCode::LimitExceeded, "node carries more external references than the bound", subject);
    }
    if (!attributes_defined(node)) {
      add(context.report, ErrorCode::MalformedRecord, "node attribute is not a value of its enumeration", subject);
    }
    for (const ExternalRef& reference : node.references) {
      if (!is_defined(reference.kind) ||
          !is_valid_external_identity(reference.identity, limits::kMaxExternalIdentityBytes)) {
        add(context.report, ErrorCode::MalformedRecord, "node external reference identity is malformed", subject);
      }
    }
    if (const auto* lap = node.as_load_attachment_point(); lap != nullptr) {
      if (!is_valid_external_identity(lap->consumer.identity, limits::kMaxExternalIdentityBytes)) {
        add(context.report, ErrorCode::MissingField,
            "load attachment point requires a valid external consumer identity", subject);
      }
    }
  }

  for (const Edge& edge : tables.edges) {
    const std::string subject = edge.id.str();
    if (edge.id.empty() || !is_valid_identifier_syntax(edge.id.value())) {
      add(context.report, ErrorCode::MalformedIdentifier, "edge identity does not match the identifier grammar",
          subject);
    }
    if (!is_defined(edge.kind)) {
      add(context.report, ErrorCode::MalformedRecord, "edge kind is not a value of its enumeration", subject);
    }
  }

  for (const Alias& alias : tables.aliases) {
    if (alias.id.empty() || !is_valid_identifier_syntax(alias.id.value())) {
      add(context.report, ErrorCode::MalformedIdentifier, "alias identity does not match the identifier grammar",
          alias.id.str());
    }
  }

  for (const RedundancyGroup& group : tables.groups) {
    const std::string subject = group.id.str();
    if (group.id.empty() || !is_valid_identifier_syntax(group.id.value())) {
      add(context.report, ErrorCode::MalformedIdentifier,
          "redundancy group identity does not match the identifier grammar", subject);
    }
    if (!is_defined(group.scheme)) {
      add(context.report, ErrorCode::MalformedRecord, "redundancy scheme is not a value of its enumeration", subject);
    }
    if (group.members.empty()) {
      add(context.report, ErrorCode::GroupEmpty, "redundancy group must declare at least one member", subject);
    }
    if (group.members.size() > limits::kMaxGroupMemberCount) {
      add(context.report, ErrorCode::LimitExceeded, "redundancy group exceeds the member bound", subject);
    }
    if (!group.display_name.empty() && !is_valid_display_text(group.display_name, limits::kMaxDisplayNameBytes)) {
      add(context.report, ErrorCode::TextTooLong, "redundancy group display name is invalid or too long", subject);
    }
    for (const RedundancyMember& member : group.members) {
      if (member.failure_domain.has_value() &&
          (!is_defined(member.failure_domain->kind) ||
           !is_valid_external_identity(member.failure_domain->identity, limits::kMaxExternalIdentityBytes))) {
        add(context.report, ErrorCode::MalformedRecord, "member failure-domain reference is malformed", subject);
      }
    }
  }

  for (const ExclusivityConstraint& constraint : tables.constraints) {
    const std::string subject = constraint.id.str();
    if (constraint.id.empty() || !is_valid_identifier_syntax(constraint.id.value())) {
      add(context.report, ErrorCode::MalformedIdentifier,
          "exclusivity constraint identity does not match the identifier grammar", subject);
    }
    if (!constraint.display_name.empty() &&
        !is_valid_display_text(constraint.display_name, limits::kMaxDisplayNameBytes)) {
      add(context.report, ErrorCode::TextTooLong, "exclusivity constraint display name is invalid or too long", subject);
    }
    if (constraint.members.size() > limits::kMaxExclusivityMemberCount) {
      add(context.report, ErrorCode::LimitExceeded, "exclusivity constraint exceeds the member bound", subject);
    }
  }

  if (draft.provenance.producer.empty()) {
    add(context.report, ErrorCode::MissingField, "provenance producer must not be empty", "provenance");
  } else if (!is_valid_display_text(draft.provenance.producer, limits::kMaxProducerBytes)) {
    add(context.report, ErrorCode::TextTooLong, "provenance producer is invalid or too long", "provenance");
  }
  if (!draft.provenance.witness.empty() &&
      !is_valid_display_text(draft.provenance.witness, limits::kMaxWitnessBytes)) {
    add(context.report, ErrorCode::TextTooLong, "provenance witness is invalid or too long", "provenance");
  }
  if (!is_defined(draft.provenance.origin)) {
    add(context.report, ErrorCode::MalformedRecord, "provenance origin is not a value of its enumeration", "provenance");
  }
  if (draft.provenance.source_reference.has_value() &&
      (!is_defined(draft.provenance.source_reference->kind) ||
       !is_valid_external_identity(draft.provenance.source_reference->identity, limits::kMaxExternalIdentityBytes))) {
    add(context.report, ErrorCode::MalformedRecord, "provenance source reference is malformed", "provenance");
  }
  order_issues(context.report, first_issue);
}

// -- stage 1: identity ------------------------------------------------------

/// Where the targets of one alias lead: to a node, round in a circle or nowhere.
struct AliasEnd {
  std::optional<std::uint32_t> node;
  bool cycle = false;
};

/// Follows every alias to its end, in table order. A chain is walked once,
/// however many aliases lead into it.
std::vector<AliasEnd> resolve_aliases(const CanonicalTables& tables) {
  enum class State : std::uint8_t { Unseen, OnPath, Known };
  std::vector<AliasEnd> ends(tables.aliases.size());
  std::vector<State> states(tables.aliases.size(), State::Unseen);
  std::vector<std::size_t> path;
  for (std::size_t start = 0; start < tables.aliases.size(); ++start) {
    AliasEnd end;
    path.clear();
    std::size_t current = start;
    while (true) {
      if (states[current] == State::Known) {
        end = ends[current];
        break;
      }
      if (states[current] == State::OnPath) {
        end.cycle = true;
        break;
      }
      states[current] = State::OnPath;
      path.push_back(current);
      const std::string_view target = tables.aliases[current].target.value();
      end.node = lookup_node_only(tables, target);
      if (end.node.has_value()) {
        break;
      }
      const auto next = std::lower_bound(tables.aliases.begin(), tables.aliases.end(), target,
                                         [](const Alias& alias, std::string_view key) { return alias.id.value() < key; });
      if (target.empty() || next == tables.aliases.end() || next->id.value() != target) {
        break;
      }
      current = static_cast<std::size_t>(next - tables.aliases.begin());
    }
    for (const std::size_t index : path) {
      ends[index] = end;
      states[index] = State::Known;
    }
  }
  return ends;
}

void stage_identity(StageContext& context) {
  const CanonicalTables& tables = context.tables;
  const std::size_t first_issue = context.report.issues.size();

  for (std::size_t index = 1; index < tables.nodes.size(); ++index) {
    if (tables.nodes[index].id == tables.nodes[index - 1].id) {
      add(context.report, ErrorCode::DuplicateIdentifier, "node identity is declared more than once",
          tables.nodes[index].id.str());
      context.stop = true;
    }
  }
  // The edge table is sorted by kind and endpoints, so equal identities are only
  // neighbours in the identity order. The released check compared neighbours of
  // the table.
  for (std::size_t index = 1; index < tables.edges.size(); ++index) {
    const EdgeId& id = context.stored ? tables.edges[index].id : context.edges_by_id[index]->id;
    const EdgeId& previous = context.stored ? tables.edges[index - 1].id : context.edges_by_id[index - 1]->id;
    if (id == previous) {
      add(context.report, ErrorCode::DuplicateIdentifier, "edge identity is declared more than once", id.str());
      context.stop = true;
    }
  }
  for (std::size_t index = 1; index < tables.groups.size(); ++index) {
    if (tables.groups[index].id == tables.groups[index - 1].id) {
      add(context.report, ErrorCode::DuplicateIdentifier, "redundancy group identity is declared more than once",
          tables.groups[index].id.str());
      context.stop = true;
    }
  }
  for (std::size_t index = 1; index < tables.constraints.size(); ++index) {
    if (tables.constraints[index].id == tables.constraints[index - 1].id) {
      add(context.report, ErrorCode::DuplicateIdentifier,
          "exclusivity constraint identity is declared more than once", tables.constraints[index].id.str());
      context.stop = true;
    }
  }
  for (std::size_t index = 1; index < tables.aliases.size(); ++index) {
    if (tables.aliases[index].id == tables.aliases[index - 1].id) {
      add(context.report, ErrorCode::DuplicateAlias, "alias identity is declared more than once",
          tables.aliases[index].id.str());
      context.stop = true;
    }
  }
  if (context.stop) {
    order_issues(context.report, first_issue);
    return;  // where an alias leads is only decided once every identity is unique
  }

  // An alias may target a node or another alias; a self reference and a chain
  // that loops or ends nowhere are refused.
  const std::vector<AliasEnd> ends = resolve_aliases(tables);
  for (std::size_t index = 0; index < tables.aliases.size(); ++index) {
    const Alias& alias = tables.aliases[index];
    if (lookup_node_only(tables, alias.id.value()).has_value()) {
      add(context.report, ErrorCode::IdentityConflict,
          "alias identity collides with a node identity and would make references ambiguous", alias.id.str());
      context.stop = true;
    } else if (alias.id.value() == alias.target.value()) {
      add(context.report, ErrorCode::AliasCycle, "an alias cannot target itself", alias.id.str());
      context.stop = true;
    } else if (ends[index].cycle) {
      add(context.report, ErrorCode::AliasCycle, "alias targets lead back to an alias and never to a node",
          alias.id.str());
      context.stop = true;
    } else if (!ends[index].node.has_value()) {
      add(context.report, ErrorCode::AliasTargetMissing, "alias target identity does not exist", alias.id.str());
      context.stop = true;
    }
  }
}

// -- stage 2: endpoints -----------------------------------------------------

/// Marks every edge (by its position in identity order) that repeats the
/// connection of an edge before it.
std::vector<bool> repeated_connections(const StageContext& context) {
  if (context.stored) {
    // The released check compared neighbours of the edge table, so a stored
    // generation may hold a tie in both directions when another tie of the
    // same element lies between the two.
    const std::vector<Edge>& edges = context.tables.edges;
    std::vector<bool> repeated;
    repeated.reserve(edges.size());
    for (const Edge* const edge : context.edges_by_id) {
      repeated.push_back(edge != edges.data() && EdgeKey::of(*edge) == EdgeKey::of(*(edge - 1)));
    }
    return repeated;
  }
  struct Connection {
    EdgeKind kind;
    const Endpoint* first;
    const Endpoint* second;
    std::size_t position;
  };
  const auto same = [](const Connection& lhs, const Connection& rhs) {
    return lhs.kind == rhs.kind && *lhs.first == *rhs.first && *lhs.second == *rhs.second;
  };
  std::vector<Connection> connections;
  connections.reserve(context.edges_by_id.size());
  for (std::size_t position = 0; position < context.edges_by_id.size(); ++position) {
    const Edge& edge = *context.edges_by_id[position];
    const bool reversed = edge.kind == EdgeKind::Tie && edge.to < edge.from;
    connections.push_back(Connection{edge.kind, reversed ? &edge.to : &edge.from, reversed ? &edge.from : &edge.to,
                                     position});
  }
  std::sort(connections.begin(), connections.end(), [&same](const Connection& lhs, const Connection& rhs) {
    if (same(lhs, rhs)) {
      return lhs.position < rhs.position;
    }
    return std::tie(lhs.kind, *lhs.first, *lhs.second) < std::tie(rhs.kind, *rhs.first, *rhs.second);
  });

  std::vector<bool> repeated(connections.size(), false);
  for (std::size_t index = 1; index < connections.size(); ++index) {
    if (same(connections[index - 1], connections[index])) {
      repeated[connections[index].position] = true;
    }
  }
  return repeated;
}

void stage_endpoints(StageContext& context) {
  const CanonicalTables& tables = context.tables;

  const std::vector<bool> repeated = repeated_connections(context);

  for (std::size_t position = 0; position < context.edges_by_id.size(); ++position) {
    const Edge& edge = *context.edges_by_id[position];
    const std::string subject = edge.id.str();
    const std::optional<std::uint32_t> from_index = lookup_node(tables, edge.from.node);
    const std::optional<std::uint32_t> to_index = lookup_node(tables, edge.to.node);
    if (!from_index.has_value()) {
      add(context.report, ErrorCode::EndpointMissing, "edge source endpoint does not exist", subject);
      context.stop = true;
      continue;
    }
    if (!to_index.has_value()) {
      add(context.report, ErrorCode::EndpointMissing, "edge target endpoint does not exist", subject);
      context.stop = true;
      continue;
    }
    const Node& from_node = tables.nodes[*from_index];
    const Node& to_node = tables.nodes[*to_index];

    if (edge.from.node == edge.to.node) {
      add(context.report, ErrorCode::SelfEdge, "an element cannot be connected to itself", subject);
      context.stop = true;
      continue;
    }
    if (!port_allowed_for_kind(from_node.kind(), edge.from.port)) {
      add(context.report, ErrorCode::InvalidPortForKind, "port is not legal on the source node kind", subject);
      context.stop = true;
      continue;
    }
    if (!port_allowed_for_kind(to_node.kind(), edge.to.port)) {
      add(context.report, ErrorCode::InvalidPortForKind, "port is not legal on the target node kind", subject);
      context.stop = true;
      continue;
    }

    switch (edge.kind) {
      case EdgeKind::Feeds:
        if (!is_output_port(edge.from.port) || !is_input_port(edge.to.port)) {
          add(context.report, ErrorCode::InvalidEdgeEndpointPair,
              "a feeds edge must run from a delivering port to a receiving port", subject);
          context.stop = true;
          continue;
        }
        break;
      case EdgeKind::Tie:
        if (!is_tie_port(edge.from.port) || !is_tie_port(edge.to.port)) {
          add(context.report, ErrorCode::InvalidEdgeEndpointPair,
              "a tie edge must connect two tie-capable ports", subject);
          context.stop = true;
          continue;
        }
        break;
      case EdgeKind::Contains:
        if (edge.from.port != PortRole::Enclosure || edge.to.port != PortRole::Enclosed) {
          add(context.report, ErrorCode::ContainmentKindInvalid,
              "a containment edge must run from an enclosure port to an enclosed port", subject);
          context.stop = true;
          continue;
        }
        break;
    }
    if (repeated[position]) {
      add(context.report, ErrorCode::DuplicateEdge,
          "the same connection is declared more than once (tie endpoints are symmetric)", subject);
      context.stop = true;
    }
  }
}

// -- stage 3: roles ---------------------------------------------------------

void stage_roles(StageContext& context) {
  const CanonicalTables& tables = context.tables;

  for (const Edge* const entry : context.edges_by_id) {
    const Edge& edge = *entry;
    if (edge.kind == EdgeKind::Contains) {
      continue;
    }
    const Node& from_node = tables.nodes.at(lookup_node(tables, edge.from.node).value());
    const Node& to_node = tables.nodes.at(lookup_node(tables, edge.to.node).value());

    if (const auto* gear = from_node.as_switchgear(); gear != nullptr) {
      const bool dual_input = edge.from.port == PortRole::InputA || edge.from.port == PortRole::InputB;
      const bool transfer_capable = gear->kind == SwitchgearKind::AutomaticTransferSwitch ||
                                    gear->kind == SwitchgearKind::StaticTransferSwitch;
      if (dual_input && !transfer_capable) {
        add(context.report, ErrorCode::UnsupportedRoleCombination,
            "only automatic and static transfer switches have two independent inputs", edge.id.str());
        context.stop = true;
        continue;
      }
    }
    if (const auto* gear = to_node.as_switchgear(); gear != nullptr) {
      const bool dual_input = edge.to.port == PortRole::InputA || edge.to.port == PortRole::InputB;
      const bool transfer_capable = gear->kind == SwitchgearKind::AutomaticTransferSwitch ||
                                    gear->kind == SwitchgearKind::StaticTransferSwitch;
      if (dual_input && !transfer_capable) {
        add(context.report, ErrorCode::UnsupportedRoleCombination,
            "only automatic and static transfer switches have two independent inputs", edge.id.str());
        context.stop = true;
        continue;
      }
    }
    // A tertiary winding only exists when the transformer declares one. The
    // winding delivers power outwards, so the check must look at the endpoint
    // that carries PortRole::Tertiary as its source: checking the target would
    // be unreachable, because Tertiary is not a receiving port.
    if (from_node.kind() == NodeKind::Transformer && edge.from.port == PortRole::Tertiary) {
      const auto* transformer = from_node.as_transformer();
      if (transformer != nullptr && !transformer->tertiary_class.has_value()) {
        add(context.report, ErrorCode::UnsupportedRoleCombination,
            "a transformer without a declared tertiary winding class cannot host a tertiary connection",
            edge.id.str());
        context.stop = true;
        continue;
      }
    }

    // Circuit kind rules.
    if (edge.kind == EdgeKind::Feeds) {
      if (from_node.kind() == NodeKind::Circuit && edge.from.port == PortRole::Load) {
        const auto* circuit = from_node.as_circuit();
        const CircuitKind circuit_kind = circuit != nullptr ? circuit->kind : CircuitKind::Branch;
        if (circuit_kind == CircuitKind::Branch) {
          if (to_node.kind() != NodeKind::LoadAttachmentPoint) {
            add(context.report, ErrorCode::AttachmentTargetInvalid,
                "a branch circuit may only deliver to a load attachment point", edge.id.str());
            context.stop = true;
            continue;
          }
        } else if (!is_feeder_target(to_node.kind(), edge.to.port)) {
          add(context.report, ErrorCode::AttachmentTargetInvalid,
              "a feeder circuit may only deliver to a distribution element input", edge.id.str());
          context.stop = true;
          continue;
        }
      }
      if (to_node.kind() == NodeKind::LoadAttachmentPoint) {
        const bool from_branch = from_node.kind() == NodeKind::Circuit && edge.from.port == PortRole::Load &&
                                 from_node.as_circuit() != nullptr &&
                                 from_node.as_circuit()->kind == CircuitKind::Branch;
        if (!from_branch) {
          add(context.report, ErrorCode::AttachmentSourceInvalid,
              "a load attachment point may only be fed by a branch circuit load side", edge.id.str());
          context.stop = true;
          continue;
        }
      }
    }

    // Voltage-class transitions: only a transformer primary winding may change
    // class. Two declared classes that disagree elsewhere are impossible.
    if (edge.kind == EdgeKind::Feeds || edge.kind == EdgeKind::Tie) {
      const std::optional<VoltageClass> from_class = declared_voltage_class(from_node, edge.from.port);
      const std::optional<VoltageClass> to_class = declared_voltage_class(to_node, edge.to.port);
      if (from_class.has_value() && to_class.has_value() && *from_class != *to_class) {
        if (edge.kind == EdgeKind::Tie || !is_class_change_port(to_node.kind(), edge.to.port)) {
          add(context.report, ErrorCode::VoltageClassMismatch,
              "the connection joins two different declared voltage classes and is not a transformer winding",
              edge.id.str());
          context.stop = true;
          continue;
        }
      }
    }
  }
}

// -- stage 4: containment ---------------------------------------------------

void stage_containment(StageContext& context) {
  const CanonicalTables& tables = context.tables;
  const std::size_t first_issue = context.report.issues.size();

  std::unordered_map<std::uint32_t, std::uint32_t> parent_of;
  for (const Edge* const entry : context.edges_by_id) {
    const Edge& edge = *entry;
    if (edge.kind != EdgeKind::Contains) {
      continue;
    }
    const std::uint32_t from_index = lookup_node(tables, edge.from.node).value();
    const std::uint32_t to_index = lookup_node(tables, edge.to.node).value();
    const Node& container = tables.nodes[from_index];
    const Node& contained = tables.nodes[to_index];

    if (!is_container_kind(container.kind()) || !is_contained_kind(contained.kind()) ||
        !containment_pair_allowed(container.kind(), contained.kind())) {
      add(context.report, ErrorCode::ContainmentKindInvalid,
          "containment pair is not legal (only a switchgear or PDU may contain a PDU, bus or circuit)",
          edge.id.str());
      context.stop = true;
      continue;
    }
    const auto existing = parent_of.find(to_index);
    if (existing != parent_of.end()) {
      add(context.report, ErrorCode::AmbiguousParentage,
          "an element already has a container; parentage must be unambiguous", edge.id.str());
      context.stop = true;
      continue;
    }
    parent_of.emplace(to_index, from_index);
  }

  for (std::size_t index = 0; index < tables.nodes.size(); ++index) {
    const Node& node = tables.nodes[index];
    if (node.kind() == NodeKind::Circuit && parent_of.find(static_cast<std::uint32_t>(index)) == parent_of.end()) {
      add(context.report, ErrorCode::MissingContainer,
          "a circuit must be contained by exactly one switchgear or PDU", node.id.str());
      context.stop = true;
      continue;
    }
  }
  if (context.stop) {
    order_issues(context.report, first_issue);
    return;
  }

  // Containment is a forest by kind; the walk proves it rather than assuming.
  for (std::size_t index = 0; index < tables.nodes.size(); ++index) {
    std::uint32_t cursor = static_cast<std::uint32_t>(index);
    std::size_t steps = 0;
    std::unordered_set<std::uint32_t> seen;
    while (true) {
      const auto parent = parent_of.find(cursor);
      if (parent == parent_of.end()) {
        break;
      }
      if (!seen.insert(cursor).second || steps > limits::kMaxNodeCount) {
        add(context.report, ErrorCode::ContainmentCycle, "containment relationships form a cycle",
            tables.nodes[index].id.str());
        context.stop = true;
        return;
      }
      cursor = parent->second;
      ++steps;
    }
  }
}

// -- stage 5: attachment ----------------------------------------------------

void stage_attachment(StageContext& context) {
  const CanonicalTables& tables = context.tables;

  std::unordered_map<std::uint32_t, std::size_t> attachment_count;
  for (const Edge& edge : tables.edges) {
    if (edge.kind != EdgeKind::Feeds) {
      continue;
    }
    const std::uint32_t to_index = lookup_node(tables, edge.to.node).value();
    if (tables.nodes[to_index].kind() == NodeKind::LoadAttachmentPoint) {
      ++attachment_count[to_index];
    }
  }

  for (std::size_t index = 0; index < tables.nodes.size(); ++index) {
    const Node& node = tables.nodes[index];
    const auto* lap = node.as_load_attachment_point();
    if (lap == nullptr) {
      continue;
    }
    const auto found = attachment_count.find(static_cast<std::uint32_t>(index));
    const std::size_t observed = found == attachment_count.end() ? 0 : found->second;
    const std::size_t expected = lap->attachment == AttachmentKind::DualCorded ? 2u : 1u;
    if (observed != expected) {
      add(context.report, ErrorCode::AttachmentCardinality,
          lap->attachment == AttachmentKind::DualCorded
              ? "a dual-corded load attachment point must be fed by exactly two branch circuits"
              : "a single-corded load attachment point must be fed by exactly one branch circuit",
          node.id.str());
      context.stop = true;
    }
  }
}

// -- stage 6: redundancy ----------------------------------------------------

constexpr std::uint32_t kNobody = 0xFFFFFFFFu;

/// Walks the electrical graph upstream (Feeds reversed, Tie both ways) over an
/// index built once, so a walk costs what it reaches and not the whole table.
class UpstreamWalk {
 public:
  explicit UpstreamWalk(const CanonicalTables& tables)
      : begin_(tables.nodes.size() + 1, 0), seen_(tables.nodes.size(), 0), owner_(tables.nodes.size(), kNobody) {
    std::vector<std::pair<std::uint32_t, std::uint32_t>> steps;
    steps.reserve(tables.edges.size());
    for (const Edge& edge : tables.edges) {
      if (edge.kind == EdgeKind::Contains) {
        continue;
      }
      const std::optional<std::uint32_t> from = lookup_node(tables, edge.from.node);
      const std::optional<std::uint32_t> to = lookup_node(tables, edge.to.node);
      if (!from.has_value() || !to.has_value()) {
        continue;
      }
      steps.emplace_back(*to, *from);
      if (edge.kind == EdgeKind::Tie) {
        steps.emplace_back(*from, *to);
      }
    }
    std::stable_sort(steps.begin(), steps.end(),
                     [](const std::pair<std::uint32_t, std::uint32_t>& lhs,
                        const std::pair<std::uint32_t, std::uint32_t>& rhs) { return lhs.first < rhs.first; });
    feeders_.reserve(steps.size());
    for (const std::pair<std::uint32_t, std::uint32_t>& step : steps) {
      ++begin_[step.first + 1];
      feeders_.push_back(step.second);
    }
    for (std::size_t index = 1; index < begin_.size(); ++index) {
      begin_[index] += begin_[index - 1];
    }
  }

  /// The elements reached within max_depth steps, the start included.
  std::vector<std::uint32_t> closure(std::uint32_t start, std::size_t max_depth) {
    ++round_;
    std::vector<std::uint32_t> reached{start};
    seen_[start] = round_;
    std::size_t cursor = 0;
    for (std::size_t depth = 0; depth < max_depth && cursor < reached.size(); ++depth) {
      const std::size_t level_end = reached.size();
      for (; cursor < level_end; ++cursor) {
        const std::uint32_t current = reached[cursor];
        for (std::size_t step = begin_[current]; step < begin_[current + 1]; ++step) {
          const std::uint32_t feeder = feeders_[step];
          if (seen_[feeder] != round_) {
            seen_[feeder] = round_;
            reached.push_back(feeder);
          }
        }
      }
    }
    return reached;
  }

  /// Which member of the group under test depends on an element.
  std::vector<std::uint32_t>& owner() noexcept { return owner_; }

 private:
  std::vector<std::size_t> begin_;
  std::vector<std::uint32_t> feeders_;
  std::vector<std::uint64_t> seen_;
  std::vector<std::uint32_t> owner_;
  std::uint64_t round_ = 0;
};

/// Reports two members that depend on each other or on one common element.
/// Members that share nothing have disjoint closures, so all walks together
/// visit an element at most twice.
void check_independence(StageContext& context, const RedundancyGroup& group,
                        const std::vector<std::uint32_t>& member_indices, UpstreamWalk& walk) {
  // The released check stopped at the depth bound of the queries.
  const std::size_t max_depth = context.stored ? limits::kMaxQueryDepth : context.tables.nodes.size();
  std::vector<std::uint32_t>& owner = walk.owner();
  std::vector<std::uint32_t> owned;
  for (std::size_t second = 0; second < member_indices.size(); ++second) {
    const std::vector<std::uint32_t> closure = walk.closure(member_indices[second], max_depth);
    std::uint32_t first = kNobody;
    for (const std::uint32_t element : closure) {
      first = std::min(first, owner[element]);
    }
    if (first != kNobody) {
      const bool ancestor =
          owner[member_indices[second]] == first ||
          std::find(closure.begin(), closure.end(), member_indices[first]) != closure.end();
      add(context.report, ErrorCode::GroupRedundancyUnproven,
          ancestor ? "one member is a structural upstream dependency of another, so the group cannot be independent"
                   : "two members share a structural upstream dependency, so the group cannot be independent",
          group.id.str() + ":" + group.members[first].declared + "+" + group.members[second].declared);
      context.stop = true;
      break;
    }
    for (const std::uint32_t element : closure) {
      owner[element] = static_cast<std::uint32_t>(second);
      owned.push_back(element);
    }
  }
  for (const std::uint32_t element : owned) {
    owner[element] = kNobody;
  }
}

/// Reports the first defect of one group.
void check_group(StageContext& context, const RedundancyGroup& group, std::optional<UpstreamWalk>& walk) {
  const CanonicalTables& tables = context.tables;
  const std::string subject = group.id.str();
  std::vector<std::uint32_t> member_indices;
  member_indices.reserve(group.members.size());
  for (const RedundancyMember& member : group.members) {
    const std::optional<std::uint32_t> index = lookup_node(tables, member.node);
    // A spelling that names nothing or another element would be exported as a
    // different group. Released generations may hold one.
    if (!index.has_value() || (!context.stored && lookup_node_text(tables, member.declared) != index)) {
      add(context.report, ErrorCode::GroupMemberMissing,
          index.has_value() ? "the declared spelling of a redundancy member does not name that member"
                            : "redundancy member does not resolve to a node",
          subject + ":" + member.declared);
      context.stop = true;
      return;
    }
    if (!is_redundancy_member_kind(tables.nodes[*index].kind())) {
      add(context.report, ErrorCode::GroupMemberKindInvalid,
          "this element kind cannot be a redundancy group member", subject + ":" + member.declared);
      context.stop = true;
      return;
    }
    member_indices.push_back(*index);
  }

  constexpr std::size_t kNoPair = static_cast<std::size_t>(-1);
  std::size_t first = kNoPair;
  std::size_t second = kNoPair;
  std::unordered_map<std::uint32_t, std::size_t> first_use;
  for (std::size_t index = 0; index < member_indices.size(); ++index) {
    const auto use = first_use.emplace(member_indices[index], index);
    if (!use.second && use.first->second < first) {
      first = use.first->second;
      second = index;
    }
  }
  if (first != kNoPair) {
    const bool same_spelling = group.members[first].declared == group.members[second].declared;
    add(context.report,
        same_spelling ? ErrorCode::GroupMemberDuplicate : ErrorCode::GroupAliasDoubleCount,
        same_spelling
            ? "redundancy group declares the same member twice"
            : "redundancy group counts one physical member twice through different spellings",
        subject + ":" + group.members[first].declared + "+" + group.members[second].declared);
    context.stop = true;
    return;
  }

  if (group.require_distinct_failure_domains) {
    for (const RedundancyMember& member : group.members) {
      if (!member.failure_domain.has_value() ||
          (!context.stored && member.failure_domain->kind != ExternalRefKind::FailureDomain)) {
        add(context.report, ErrorCode::GroupRedundancyUnproven,
            "the group requires distinct failure domains but this member declares none",
            subject + ":" + member.declared);
        context.stop = true;
        return;
      }
    }
    std::map<ExternalRef, std::size_t> first_domain;
    for (std::size_t index = 0; index < group.members.size(); ++index) {
      ExternalRef domain = *group.members[index].failure_domain;
      if (!context.stored) {
        // One domain read from two generations of its registry is still one domain.
        domain.generation = ExternalGeneration{};
      }
      const auto use = first_domain.emplace(std::move(domain), index);
      if (!use.second && use.first->second < first) {
        first = use.first->second;
        second = index;
      }
    }
    if (first != kNoPair) {
      add(context.report, ErrorCode::GroupRedundancyUnproven,
          "two members declare the same failure domain, so the group is not redundant",
          subject + ":" + group.members[first].declared + "+" + group.members[second].declared);
      context.stop = true;
      return;
    }
  }

  if (group.require_independent_paths) {
    if (!walk.has_value()) {
      walk.emplace(tables);
    }
    check_independence(context, group, member_indices, *walk);
  }
}

void stage_redundancy(StageContext& context) {
  std::optional<UpstreamWalk> walk;
  for (const RedundancyGroup& group : context.tables.groups) {
    check_group(context, group, walk);
  }
}

// -- stage 7: exclusivity ---------------------------------------------------

/// Reports the first defect of one constraint.
void check_constraint(StageContext& context, const ExclusivityConstraint& constraint) {
  const CanonicalTables& tables = context.tables;
  const std::string subject = constraint.id.str();
  std::vector<std::pair<std::uint32_t, PortRole>> resolved;
  resolved.reserve(constraint.members.size());
  for (const Endpoint& member : constraint.members) {
    const std::optional<std::uint32_t> index = lookup_node(tables, member.node);
    if (!index.has_value()) {
      add(context.report, ErrorCode::ExclusivityMemberInvalid,
          "exclusivity member does not resolve to a node", subject + ":" + member.node.str());
      context.stop = true;
      return;
    }
    const Node& node = tables.nodes[*index];
    if (!port_allowed_for_kind(node.kind(), member.port) || (!context.stored && !port_present(node, member.port))) {
      add(context.report, ErrorCode::ExclusivityMemberInvalid,
          "exclusivity member port is not legal on that node", subject + ":" + member.node.str());
      context.stop = true;
      return;
    }
    resolved.emplace_back(*index, member.port);
  }
  std::sort(resolved.begin(), resolved.end());
  if (std::adjacent_find(resolved.begin(), resolved.end()) != resolved.end()) {
    add(context.report, ErrorCode::ExclusivityMemberDuplicate,
        "exclusivity constraint lists the same endpoint twice", subject);
    context.stop = true;
    return;
  }
  const char* unsound = nullptr;
  if (constraint.members.size() < 2) {
    unsound = "exclusivity constraint needs at least two members";
  } else if (constraint.max_energized == 0) {
    unsound = "exclusivity constraint must permit at least one energization";
  } else if (constraint.max_energized >= constraint.members.size()) {
    unsound = "exclusivity constraint must forbid at least one simultaneous energization";
  }
  if (unsound != nullptr) {
    add(context.report, ErrorCode::ExclusivityCardinality, unsound, subject);
    context.stop = true;
  }
}

void stage_exclusivity(StageContext& context) {
  for (const ExclusivityConstraint& constraint : context.tables.constraints) {
    check_constraint(context, constraint);
  }
}

// -- stage 8: binding -------------------------------------------------------

void stage_binding(StageContext& context, const TopologyDraft& draft) {
  if (draft.facility.kind != ExternalRefKind::Facility) {
    add(context.report, ErrorCode::FacilityMismatch,
        "the topology facility binding must be a facility reference", "facility");
  }
  if (!is_valid_external_identity(draft.facility.identity, limits::kMaxExternalIdentityBytes)) {
    add(context.report, ErrorCode::MalformedRecord, "the topology facility identity is malformed", "facility");
  }
  if (draft.provenance.producer.empty()) {
    add(context.report, ErrorCode::MissingField, "provenance producer must not be empty", "provenance");
  }
}

}  // namespace

std::optional<std::uint32_t> lookup_node_only(const CanonicalTables& tables, std::string_view identity) noexcept {
  if (identity.empty()) {
    return std::nullopt;
  }
  const auto found = std::lower_bound(tables.node_lookup.begin(), tables.node_lookup.end(), identity,
                                      [](const std::pair<std::string, std::uint32_t>& entry, std::string_view key) {
                                        return entry.first < key;
                                      });
  if (found != tables.node_lookup.end() && found->first == identity) {
    return found->second;
  }
  return std::nullopt;
}

std::optional<std::uint32_t> lookup_alias_only(const CanonicalTables& tables, std::string_view identity) noexcept {
  if (identity.empty()) {
    return std::nullopt;
  }
  const auto found = std::lower_bound(tables.alias_lookup.begin(), tables.alias_lookup.end(), identity,
                                      [](const std::pair<std::string, std::uint32_t>& entry, std::string_view key) {
                                        return entry.first < key;
                                      });
  if (found != tables.alias_lookup.end() && found->first == identity) {
    return found->second;
  }
  return std::nullopt;
}

std::optional<std::uint32_t> lookup_node_text(const CanonicalTables& tables, std::string_view identity) noexcept {
  if (const auto node = lookup_node_only(tables, identity); node.has_value()) {
    return node;
  }
  return lookup_alias_only(tables, identity);
}

std::optional<std::uint32_t> lookup_node(const CanonicalTables& tables, const NodeId& identity) noexcept {
  return lookup_node_text(tables, identity.value());
}

void canonicalize_tables(const TopologyDraft& draft, CanonicalTables& tables) {
  tables.nodes = draft.nodes;
  tables.edges = draft.edges;
  tables.groups = draft.groups;
  tables.aliases = draft.aliases;
  tables.constraints = draft.constraints;

  const auto by_node_id = [](const Node& lhs, const Node& rhs) { return lhs.id < rhs.id; };
  std::stable_sort(tables.nodes.begin(), tables.nodes.end(), by_node_id);
  std::stable_sort(tables.aliases.begin(), tables.aliases.end(),
                   [](const Alias& lhs, const Alias& rhs) { return lhs.id < rhs.id; });
  std::stable_sort(tables.groups.begin(), tables.groups.end(),
                   [](const RedundancyGroup& lhs, const RedundancyGroup& rhs) { return lhs.id < rhs.id; });
  std::stable_sort(tables.constraints.begin(), tables.constraints.end(),
                   [](const ExclusivityConstraint& lhs, const ExclusivityConstraint& rhs) { return lhs.id < rhs.id; });

  tables.node_lookup.clear();
  tables.node_lookup.reserve(tables.nodes.size());
  for (std::size_t index = 0; index < tables.nodes.size(); ++index) {
    tables.node_lookup.emplace_back(tables.nodes[index].id.str(), static_cast<std::uint32_t>(index));
  }
  std::stable_sort(tables.node_lookup.begin(), tables.node_lookup.end(),
                   [](const std::pair<std::string, std::uint32_t>& lhs,
                      const std::pair<std::string, std::uint32_t>& rhs) {
                     if (lhs.first == rhs.first) {
                       return lhs.second < rhs.second;
                     }
                     return lhs.first < rhs.first;
                   });

  tables.alias_lookup.clear();
  tables.alias_lookup.reserve(tables.aliases.size());
  const std::vector<AliasEnd> alias_ends = resolve_aliases(tables);
  for (std::size_t index = 0; index < tables.aliases.size(); ++index) {
    if (alias_ends[index].node.has_value()) {
      tables.alias_lookup.emplace_back(tables.aliases[index].id.str(), *alias_ends[index].node);
    }  // every other end is reported by the identity stage
  }
  std::stable_sort(tables.alias_lookup.begin(), tables.alias_lookup.end(),
                   [](const std::pair<std::string, std::uint32_t>& lhs,
                      const std::pair<std::string, std::uint32_t>& rhs) {
                     if (lhs.first == rhs.first) {
                       return lhs.second < rhs.second;
                     }
                     return lhs.first < rhs.first;
                   });

  // Resolve references to canonical identities so that duplicate detection and
  // every later stage see one spelling per physical element.
  const auto resolve = [&tables](NodeId& identity) {
    const auto index = lookup_node(tables, identity);
    if (index.has_value()) {
      identity = tables.nodes[*index].id;
    }
  };
  for (Edge& edge : tables.edges) {
    resolve(edge.from.node);
    resolve(edge.to.node);
  }
  for (ExclusivityConstraint& constraint : tables.constraints) {
    for (Endpoint& member : constraint.members) {
      resolve(member.node);
    }
  }
  for (RedundancyGroup& group : tables.groups) {
    for (RedundancyMember& member : group.members) {
      NodeId canonical = member.node;
      resolve(canonical);
      member.node = canonical;
    }
  }

  std::stable_sort(tables.edges.begin(), tables.edges.end(), [](const Edge& lhs, const Edge& rhs) {
    if (lhs.kind != rhs.kind) {
      return static_cast<std::uint8_t>(lhs.kind) < static_cast<std::uint8_t>(rhs.kind);
    }
    if (lhs.from != rhs.from) {
      return lhs.from < rhs.from;
    }
    if (lhs.to != rhs.to) {
      return lhs.to < rhs.to;
    }
    return lhs.id < rhs.id;
  });
}

void validate_tables(const CanonicalTables& tables, const TopologyDraft& draft, ValidationReport& report,
                     bool stored) {
  std::vector<const Edge*> edges_by_id;
  edges_by_id.reserve(tables.edges.size());
  for (const Edge& edge : tables.edges) {
    edges_by_id.push_back(&edge);
  }
  std::stable_sort(edges_by_id.begin(), edges_by_id.end(),
                   [](const Edge* lhs, const Edge* rhs) { return lhs->id < rhs->id; });
  StageContext context{tables, report, edges_by_id, stored, false};
  stage_shape(context, draft);
  if (context.stop) {
    return;
  }
  stage_identity(context);
  if (context.stop) {
    return;
  }
  stage_endpoints(context);
  if (context.stop) {
    return;
  }
  stage_roles(context);
  if (context.stop) {
    return;
  }
  stage_containment(context);
  if (context.stop) {
    return;
  }
  stage_attachment(context);
  if (context.stop) {
    return;
  }
  stage_redundancy(context);
  if (context.stop) {
    return;
  }
  stage_exclusivity(context);
  if (context.stop) {
    return;
  }
  stage_binding(context, draft);
}

std::vector<std::uint32_t> upstream_closure(const CanonicalTables& tables, std::uint32_t node_index,
                                            std::size_t max_depth) {
  UpstreamWalk walk(tables);
  std::vector<std::uint32_t> visited = walk.closure(node_index, max_depth);
  std::sort(visited.begin(), visited.end());
  return visited;
}

void build_index(const std::vector<Node>& nodes, const std::vector<Edge>& edges,
                 std::vector<std::size_t>& out_edge_index, std::vector<std::size_t>& in_edge_index,
                 std::vector<EdgeId>& out_edges, std::vector<EdgeId>& in_edges) {
  const std::size_t node_count = nodes.size();
  std::vector<std::size_t> out_counts(node_count + 1, 0);
  std::vector<std::size_t> in_counts(node_count + 1, 0);

  std::unordered_map<std::string_view, std::uint32_t> index_of;
  index_of.reserve(node_count * 2);
  for (std::size_t index = 0; index < node_count; ++index) {
    index_of.emplace(nodes[index].id.value(), static_cast<std::uint32_t>(index));
  }

  for (const Edge& edge : edges) {
    const auto from = index_of.find(edge.from.node.value());
    const auto to = index_of.find(edge.to.node.value());
    if (from != index_of.end()) {
      ++out_counts[from->second];
    }
    if (to != index_of.end()) {
      ++in_counts[to->second];
    }
  }

  out_edge_index.assign(node_count + 1, 0);
  in_edge_index.assign(node_count + 1, 0);
  for (std::size_t index = 0; index < node_count; ++index) {
    out_edge_index[index + 1] = out_edge_index[index] + out_counts[index];
    in_edge_index[index + 1] = in_edge_index[index] + in_counts[index];
  }

  out_edges.assign(edges.size(), EdgeId{});
  in_edges.assign(edges.size(), EdgeId{});
  std::vector<std::size_t> out_cursor(out_edge_index.begin(), out_edge_index.end() - 1);
  std::vector<std::size_t> in_cursor(in_edge_index.begin(), in_edge_index.end() - 1);
  for (const Edge& edge : edges) {
    const auto from = index_of.find(edge.from.node.value());
    const auto to = index_of.find(edge.to.node.value());
    if (from != index_of.end()) {
      out_edges[out_cursor[from->second]++] = edge.id;
    }
    if (to != index_of.end()) {
      in_edges[in_cursor[to->second]++] = edge.id;
    }
  }

  // Edge identity order inside each adjacency list, so queries that traverse
  // adjacency are order-independent by construction.
  for (std::size_t index = 0; index < node_count; ++index) {
    std::sort(out_edges.begin() + static_cast<std::ptrdiff_t>(out_edge_index[index]),
              out_edges.begin() + static_cast<std::ptrdiff_t>(out_edge_index[index + 1]));
    std::sort(in_edges.begin() + static_cast<std::ptrdiff_t>(in_edge_index[index]),
              in_edges.begin() + static_cast<std::ptrdiff_t>(in_edge_index[index + 1]));
  }
}

}  // namespace dccp::power_topology::internal
