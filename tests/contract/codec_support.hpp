// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.

#ifndef POWER_TOPOLOGY_TESTS_CONTRACT_CODEC_SUPPORT_HPP
#define POWER_TOPOLOGY_TESTS_CONTRACT_CODEC_SUPPORT_HPP

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "test_framework.hpp"
#include "store_support.hpp"

#include "dccp/power_topology/canonical.hpp"
#include "dccp/power_topology/model.hpp"
#include "dccp/power_topology/topology.hpp"

namespace ptest {

namespace pt = dccp::power_topology;

inline pt::ExternalRef raw_reference(pt::ExternalRefKind kind, std::string identity, std::uint64_t generation) {
  pt::ExternalRef reference;
  reference.kind = kind;
  reference.identity = std::move(identity);
  reference.generation = pt::ExternalGeneration(generation);
  return reference;
}

inline pt::Node& node_named(pt::TopologyDraft& draft, std::string_view name) {
  for (pt::Node& node : draft.nodes) {
    if (node.id.value() == name) {
      return node;
    }
  }
  PT_FAIL("no node " + std::string(name));
  throw TestAborted{};
}

/// A valid draft with every node kind, every optional field, and at least two
/// rows in every table.
inline pt::TopologyDraft rich_draft() {
  auto parsed = parse_document(reference_document());
  PT_REQUIRE_OK(parsed);
  pt::TopologyDraft draft = std::move(parsed).value();
  draft.provenance.origin = pt::ProvenanceOrigin::Reconciled;
  draft.provenance.source_reference = raw_reference(pt::ExternalRefKind::Registry, "inventory", 9);
  draft.provenance.authority_epoch = pt::AuthorityEpoch(5);

  std::get<pt::TransformerAttributes>(node_named(draft, "xfmr-1").attributes).tertiary_class =
      pt::VoltageClass::MediumVoltage;
  node_named(draft, "sw-a").references = {raw_reference(pt::ExternalRefKind::Location, "room 1", 0),
                                          raw_reference(pt::ExternalRefKind::Rack, "R\xC3\xA9 7", 3)};
  pt::Node ups;
  ups.id = pt::NodeId::parse("ups-1").value();
  ups.attributes = pt::UpsAttributes{pt::UpsTopology::LineInteractive, pt::VoltageClass::LowVoltage};
  ups.display_name = "UPS one";
  draft.nodes.push_back(ups);
  pt::Node link;
  link.id = pt::NodeId::parse("link-1").value();
  link.attributes = pt::TransferLinkAttributes{pt::TransferKind::Static, pt::TransferTransition::MakeBeforeBreak,
                                               pt::VoltageClass::LowVoltage};
  draft.nodes.push_back(link);

  pt::Alias alias;
  alias.id = pt::AliasId::parse("bus-b-old").value();
  alias.target = pt::NodeId::parse("bus-b").value();
  draft.aliases.push_back(alias);

  pt::RedundancyGroup group;
  group.id = pt::RedundancyGroupId::parse("rg-2").value();
  group.scheme = pt::RedundancyScheme::NPlusOne;
  group.display_name = "buses";
  for (const char* name : {"bus-a", "bus-b"}) {
    pt::RedundancyMember member;
    member.node = pt::NodeId::parse(name).value();
    member.declared = name;
    group.members.push_back(member);
  }
  draft.groups.push_back(group);

  pt::ExclusivityConstraint transfer;
  transfer.id = pt::ExclusivityConstraintId::parse("x-1").value();
  transfer.display_name = "transfer inputs";
  transfer.members = {pt::Endpoint{link.id, pt::PortRole::InputA}, pt::Endpoint{link.id, pt::PortRole::InputB}};
  transfer.max_energized = 1;
  draft.constraints.push_back(transfer);
  pt::ExclusivityConstraint feeds = transfer;
  feeds.id = pt::ExclusivityConstraintId::parse("x-2").value();
  feeds.display_name.clear();
  feeds.members = {pt::Endpoint{pt::NodeId::parse("util-a").value(), pt::PortRole::Source},
                   pt::Endpoint{pt::NodeId::parse("util-b").value(), pt::PortRole::Source}};
  draft.constraints.push_back(feeds);
  return draft;
}

struct DraftChange {
  std::string what;
  std::function<void(pt::TopologyDraft&)> apply;
};

template <class Attributes>
Attributes& attributes_of(pt::TopologyDraft& draft, std::string_view name) {
  return std::get<Attributes>(node_named(draft, name).attributes);
}

/// The first value behind the last one of the enumeration.
inline constexpr auto kNoVoltage = static_cast<pt::VoltageClass>(4);
inline constexpr auto kNoReference = static_cast<pt::ExternalRefKind>(7);

/// One value the decoder refuses, in every place a draft can hold one.
inline std::vector<DraftChange> undecodable_values() {
  using namespace dccp::power_topology;
  std::vector<DraftChange> changes;
  const auto add = [&changes](std::string what, std::function<void(TopologyDraft&)> apply) {
    changes.push_back(DraftChange{std::move(what), std::move(apply)});
  };
  add("feed class", [](TopologyDraft& d) {
    attributes_of<UtilityFeedAttributes>(d, "util-a").feed_class = static_cast<FeedClass>(4);
  });
  add("feed voltage", [](TopologyDraft& d) {
    attributes_of<UtilityFeedAttributes>(d, "util-a").nominal_voltage = kNoVoltage;
    attributes_of<SwitchgearAttributes>(d, "sw-a").voltage = kNoVoltage;
    attributes_of<SwitchgearAttributes>(d, "sw-b").voltage = kNoVoltage;
    attributes_of<UtilityFeedAttributes>(d, "util-b").nominal_voltage = kNoVoltage;
  });
  add("switchgear kind", [](TopologyDraft& d) {
    attributes_of<SwitchgearAttributes>(d, "sw-a").kind = static_cast<SwitchgearKind>(5);
  });
  add("transformer primary", [](TopologyDraft& d) {
    attributes_of<TransformerAttributes>(d, "xfmr-1").primary_class = kNoVoltage;
  });
  add("transformer tertiary", [](TopologyDraft& d) {
    attributes_of<TransformerAttributes>(d, "xfmr-1").tertiary_class = kNoVoltage;
  });
  add("transformer winding", [](TopologyDraft& d) {
    attributes_of<TransformerAttributes>(d, "xfmr-1").winding = static_cast<WindingConfiguration>(5);
  });
  add("ups topology", [](TopologyDraft& d) {
    attributes_of<UpsAttributes>(d, "ups-1").topology = static_cast<UpsTopology>(4);
  });
  add("ups voltage", [](TopologyDraft& d) { attributes_of<UpsAttributes>(d, "ups-1").voltage = kNoVoltage; });
  add("bus kind", [](TopologyDraft& d) {
    attributes_of<BusAttributes>(d, "bus-a").kind = static_cast<BusKind>(3);
  });
  add("pdu kind", [](TopologyDraft& d) {
    attributes_of<PduAttributes>(d, "pdu-a").kind = static_cast<PduKind>(3);
  });
  add("transfer kind", [](TopologyDraft& d) {
    attributes_of<TransferLinkAttributes>(d, "link-1").kind = static_cast<TransferKind>(3);
  });
  add("transfer transition", [](TopologyDraft& d) {
    attributes_of<TransferLinkAttributes>(d, "link-1").transition = static_cast<TransferTransition>(2);
  });
  add("transfer voltage", [](TopologyDraft& d) {
    attributes_of<TransferLinkAttributes>(d, "link-1").voltage = kNoVoltage;
  });
  add("attachment kind", [](TopologyDraft& d) {
    // Anything but dual corded has one circuit.
    attributes_of<LoadAttachmentPointAttributes>(d, "lap-1").attachment = static_cast<AttachmentKind>(2);
    std::erase_if(d.edges, [](const Edge& edge) { return edge.id.value() == "e-lb"; });
  });
  add("consumer kind", [](TopologyDraft& d) {
    attributes_of<LoadAttachmentPointAttributes>(d, "lap-1").consumer.kind = kNoReference;
  });
  add("node reference kind", [](TopologyDraft& d) { node_named(d, "sw-a").references.front().kind = kNoReference; });
  add("edge kind", [](TopologyDraft& d) {
    for (Edge& edge : d.edges) {
      if (edge.id.value() == "e-tie") {
        edge.kind = static_cast<EdgeKind>(3);
      }
    }
  });
  add("group scheme", [](TopologyDraft& d) { d.groups.back().scheme = static_cast<RedundancyScheme>(4); });
  add("failure domain kind", [](TopologyDraft& d) {
    d.groups.front().members.front().failure_domain->kind = kNoReference;
  });
  add("provenance origin", [](TopologyDraft& d) { d.provenance.origin = static_cast<ProvenanceOrigin>(4); });
  add("source reference kind", [](TopologyDraft& d) { d.provenance.source_reference->kind = kNoReference; });
  add("empty source reference", [](TopologyDraft& d) { d.provenance.source_reference->identity.clear(); });
  add("source reference that is no UTF-8",
      [](TopologyDraft& d) { d.provenance.source_reference->identity = "a\xC3"; });
  add("constraint name with a control character",
      [](TopologyDraft& d) { d.constraints.front().display_name = "a\x01"; });
  add("constraint name that is no UTF-8", [](TopologyDraft& d) { d.constraints.front().display_name = "a\xFF"; });
  add("constraint name above the bound", [](TopologyDraft& d) {
    d.constraints.front().display_name = std::string(limits::kMaxDisplayNameBytes + 1, 'n');
  });
  add("member spelling above the bound", [](TopologyDraft& d) {
    d.groups.front().members.front().declared = std::string(limits::kMaxIdentifierBytes + 1, 'm');
  });
  return changes;
}

}  // namespace ptest

#endif  // POWER_TOPOLOGY_TESTS_CONTRACT_CODEC_SUPPORT_HPP
