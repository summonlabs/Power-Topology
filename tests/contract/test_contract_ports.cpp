// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Every pair of ports an edge can name, against the rules of README written down once more.

#include <set>

#include "contract/draft_parts.hpp"

namespace {

using namespace parts;

struct Sample {
  const char* label;
  Node made;
};

std::vector<Sample> samples(const char* name) {
  return {{"feed", feed(name)},
          {"board", gear(name)},
          {"ats", gear(name, SwitchgearKind::AutomaticTransferSwitch)},
          {"sts", gear(name, SwitchgearKind::StaticTransferSwitch)},
          {"transformer2", transformer(name)},
          {"transformer3", transformer(name, VoltageClass::LowVoltage)},
          {"ups", node(name, UpsAttributes{})},
          {"bus", bus(name)},
          {"pdu", node(name, PduAttributes{})},
          {"branch", circuit(name)},
          {"feeder", circuit(name, CircuitKind::Feeder)},
          {"link", node(name, TransferLinkAttributes{})},
          {"load", load(name)}};
}

const std::vector<PortRole> kPorts = {
    PortRole::Source,    PortRole::Input,   PortRole::Output,    PortRole::InputA,   PortRole::InputB,
    PortRole::Bypass,    PortRole::Primary, PortRole::Secondary, PortRole::Tertiary, PortRole::Line,
    PortRole::Load,      PortRole::Attachment, PortRole::Tie,    PortRole::Enclosure, PortRole::Enclosed};

/// The ports of a kind that deliver, receive, tie, enclose and are enclosed.
struct Ports {
  std::set<PortRole> out;
  std::set<PortRole> in;
  bool tie = false;
  bool encloses = false;
  bool enclosed = false;

  bool has(PortRole port) const {
    return out.count(port) != 0 || in.count(port) != 0 || (tie && port == PortRole::Tie) ||
           (encloses && port == PortRole::Enclosure) || (enclosed && port == PortRole::Enclosed);
  }
};

Ports ports_of(NodeKind kind) {
  switch (kind) {
    case NodeKind::UtilityFeed:
      return {{PortRole::Source}, {}, false, false, false};
    case NodeKind::Switchgear:
      return {{PortRole::Output}, {PortRole::Input, PortRole::InputA, PortRole::InputB}, true, true, false};
    case NodeKind::Transformer:
      return {{PortRole::Secondary, PortRole::Tertiary}, {PortRole::Primary}, false, false, false};
    case NodeKind::Ups:
      return {{PortRole::Output}, {PortRole::Input, PortRole::Bypass}, false, false, false};
    case NodeKind::Bus:
      return {{PortRole::Output}, {PortRole::Input}, true, false, true};
    case NodeKind::Pdu:
      return {{PortRole::Output}, {PortRole::InputA, PortRole::InputB}, false, true, true};
    case NodeKind::Circuit:
      return {{PortRole::Load}, {PortRole::Line}, false, false, true};
    case NodeKind::TransferLink:
      return {{PortRole::Output}, {PortRole::InputA, PortRole::InputB}, false, false, false};
    case NodeKind::LoadAttachmentPoint:
      return {{}, {PortRole::Attachment}, false, false, false};
  }
  return {};
}

bool second_input(PortRole port) { return port == PortRole::InputA || port == PortRole::InputB; }

/// The answer README gives for one edge between two different elements; Ok when the endpoint
/// and the role stage have nothing against it.
ErrorCode judged(EdgeKind kind, const Sample& from, PortRole from_port, const Sample& to, PortRole to_port) {
  const Ports source = ports_of(from.made.kind());
  const Ports target = ports_of(to.made.kind());
  if (!source.has(from_port) || !target.has(to_port)) {
    return ErrorCode::InvalidPortForKind;
  }
  const std::string_view giver = from.label;
  const std::string_view taker = to.label;
  switch (kind) {
    case EdgeKind::Feeds:
      if (source.out.count(from_port) == 0 || target.in.count(to_port) == 0) {
        return ErrorCode::InvalidEdgeEndpointPair;
      }
      if (taker == "board" && second_input(to_port)) {
        return ErrorCode::UnsupportedRoleCombination;
      }
      if (giver == "transformer2" && from_port == PortRole::Tertiary) {
        return ErrorCode::UnsupportedRoleCombination;
      }
      if (giver == "branch" && taker != "load") {
        return ErrorCode::AttachmentTargetInvalid;
      }
      if (giver == "feeder" && (taker == "load" || taker == "branch" || taker == "feeder")) {
        return ErrorCode::AttachmentTargetInvalid;
      }
      if (taker == "load" && giver != "branch") {
        return ErrorCode::AttachmentSourceInvalid;
      }
      return ErrorCode::Ok;
    case EdgeKind::Tie:
      return from_port == PortRole::Tie && to_port == PortRole::Tie ? ErrorCode::Ok : ErrorCode::InvalidEdgeEndpointPair;
    case EdgeKind::Contains:
      if (from_port != PortRole::Enclosure || to_port != PortRole::Enclosed) {
        return ErrorCode::ContainmentKindInvalid;
      }
      return giver == "pdu" && taker == "pdu" ? ErrorCode::ContainmentKindInvalid : ErrorCode::Ok;
  }
  return ErrorCode::InternalError;
}

PT_TEST(contract_ports, every_pair_of_ports_is_judged_as_documented) {
  const std::vector<Sample> givers = samples("n1");
  const std::vector<Sample> takers = samples("n2");
  std::size_t accepted = 0;
  for (const EdgeKind kind : {EdgeKind::Feeds, EdgeKind::Tie, EdgeKind::Contains}) {
    for (const Sample& from : givers) {
      for (const Sample& to : takers) {
#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
        if ((&from - givers.data() + (&to - takers.data())) % 3 != 0) {
          continue;
        }
#endif
        for (const PortRole from_port : kPorts) {
          for (const PortRole to_port : kPorts) {
            const TopologyDraft tested = draft({from.made, to.made},
                                               {edge("e1", kind, at("n1", from_port), at("n2", to_port))});
            const ValidationReport report = Topology::validate_draft(tested);
            // A lone circuit or attachment point is incomplete, which later stages say.
            const bool clean = report.valid() || report.primary()->code == ErrorCode::MissingContainer ||
                               report.primary()->code == ErrorCode::AttachmentCardinality;
            const ErrorCode answer = clean ? ErrorCode::Ok : report.primary()->code;
            const ErrorCode wanted = judged(kind, from, from_port, to, to_port);
            accepted += clean ? 1u : 0u;
            if (answer != wanted) {
              PT_FAIL(std::string(to_token(kind)) + " " + from.label + "." + std::string(to_token(from_port)) + " -> " +
                      to.label + "." + std::string(to_token(to_port)) + ": " + std::string(error_code_name(answer)) +
                      " instead of " + std::string(error_code_name(wanted)));
            }
          }
        }
      }
    }
  }
  PT_CHECK(accepted > 0);
}

PT_TEST(contract_ports, a_port_the_element_does_not_have_is_no_member_of_a_constraint) {
  TopologyDraft tested = draft({transformer("x2"), transformer("x3", VoltageClass::LowVoltage), gear("board"),
                                gear("ats", SwitchgearKind::AutomaticTransferSwitch)});
  const auto answer = [&tested](std::vector<Endpoint> members) {
    tested.constraints = {exclusive("c1", std::move(members))};
    return verdict(tested);
  };
  PT_CHECK_EQ(answer({at("x3", PortRole::Secondary), at("x3", PortRole::Tertiary)}), std::string("valid"));
  PT_CHECK_EQ(answer({at("ats", PortRole::InputA), at("ats", PortRole::InputB)}), std::string("valid"));
  PT_CHECK_EQ(answer({at("x2", PortRole::Secondary), at("x2", PortRole::Tertiary)}),
              expected(ErrorCode::ExclusivityMemberInvalid, "c1:x2"));
  PT_CHECK_EQ(answer({at("board", PortRole::Input), at("board", PortRole::InputB)}),
              expected(ErrorCode::ExclusivityMemberInvalid, "c1:board"));
  // A stored generation that names one stays readable.
  PT_CHECK_OK(Topology::decode(stored_image(tested)));
}

PT_TEST(contract_ports, voltage_classes_only_change_at_a_transformer_primary) {
  const std::vector<std::optional<VoltageClass>> classes = {std::nullopt, VoltageClass::LowVoltage,
                                                            VoltageClass::MediumVoltage, VoltageClass::HighVoltage,
                                                            VoltageClass::ExtraHighVoltage};
  for (const std::optional<VoltageClass>& above : classes) {
    for (const std::optional<VoltageClass>& below : classes) {
      const bool differ = above.has_value() && below.has_value() && *above != *below;
      UpsAttributes ups;
      ups.voltage = below;
      TopologyDraft tested = draft({feed("u1", above), node("n1", ups)},
                                   {edge("e1", EdgeKind::Feeds, at("u1", PortRole::Source), at("n1", PortRole::Bypass))});
      PT_CHECK_EQ(verdict(tested), differ ? expected(ErrorCode::VoltageClassMismatch, "e1") : std::string("valid"));

      if (below.has_value()) {
        TransformerAttributes windings;
        windings.primary_class = *below;
        windings.secondary_class = VoltageClass::HighVoltage;
        windings.tertiary_class = below;
        const Edge primary = edge("e1", EdgeKind::Feeds, at("u1", PortRole::Source), at("n1", PortRole::Primary));
        PT_CHECK_EQ(verdict(draft({feed("u1", above), node("n1", windings)}, {primary})), std::string("valid"));
        // The class of a winding counts for what leaves it.
        ups.voltage = above;
        for (const PortRole port : {PortRole::Secondary, PortRole::Tertiary}) {
          const VoltageClass winding = port == PortRole::Secondary ? VoltageClass::HighVoltage : *below;
          const Edge out = edge("e1", EdgeKind::Feeds, at("n1", port), at("u2", PortRole::Input));
          PT_CHECK_EQ(verdict(draft({node("n1", windings), node("u2", ups)}, {out})),
                      above.has_value() && *above != winding ? expected(ErrorCode::VoltageClassMismatch, "e1")
                                                             : std::string("valid"));
        }
        if (above.has_value()) {
          PT_CHECK_EQ(verdict(draft({bus("b1", *above), gear("b2", SwitchgearKind::Panelboard, *below)},
                                    {tie("e1", "b1", "b2")})),
                      differ ? expected(ErrorCode::VoltageClassMismatch, "e1") : std::string("valid"));
        }
      }
    }
  }
}

}  // namespace
