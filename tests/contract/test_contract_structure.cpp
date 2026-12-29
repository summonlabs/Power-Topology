// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// Identities, aliases, containment, attachment, exclusivity and binding, and the value a valid
// draft becomes.

#include <functional>
#include <locale>

#include "contract/draft_parts.hpp"

#include "dccp/power_topology/limits.hpp"

namespace {

using namespace parts;

PT_TEST(contract_structure, an_edge_identity_is_unique_wherever_its_edges_lie) {
  const std::vector<Node> nodes = {bus("b1"), bus("b2"), bus("b3"), bus("b4")};
  PT_CHECK_EQ(verdict(draft(nodes, {feeds("e1", "b1", "b2"), feeds("e2", "b2", "b3"), feeds("e1", "b3", "b4")})),
              expected(ErrorCode::DuplicateIdentifier, "e1"));
  PT_CHECK_EQ(verdict(draft(nodes, {feeds("e1", "b1", "b2"), feeds("e2", "b2", "b3"), tie("e1", "b3", "b4")})),
              expected(ErrorCode::DuplicateIdentifier, "e1"));
}

PT_TEST(contract_structure, a_tie_written_in_both_directions_is_one_tie) {
  const std::vector<Node> nodes = {bus("b1"), bus("b2"), bus("b3"), gear("b4")};
  PT_CHECK_EQ(verdict(draft(nodes, {tie("e1", "b1", "b2"), tie("e2", "b2", "b1")})),
              expected(ErrorCode::DuplicateEdge, "e2"));
  PT_CHECK_EQ(verdict(draft(nodes, {tie("e1", "b1", "b2"), tie("e2", "b1", "b3"), tie("e3", "b2", "b1")})),
              expected(ErrorCode::DuplicateEdge, "e3"));
  PT_CHECK_EQ(verdict(draft(nodes, {tie("e3", "b1", "b4"), tie("e2", "b2", "b3"), tie("e1", "b4", "b1")})),
              expected(ErrorCode::DuplicateEdge, "e3"));
  // Under an alias it is still the same tie.
  TopologyDraft renamed = draft(nodes, {tie("e1", "b1", "b2"), tie("e2", "b1", "b3"), tie("e3", "old", "b1")});
  renamed.aliases = {alias("old", "b2")};
  PT_CHECK_EQ(verdict(renamed), expected(ErrorCode::DuplicateEdge, "e3"));
  // Two feeds in opposite directions are two connections.
  PT_CHECK_EQ(verdict(draft(nodes, {feeds("e1", "b1", "b2"), feeds("e2", "b2", "b1")})), std::string("valid"));
}

PT_TEST(contract_structure, a_stored_generation_the_released_rules_accepted_stays_readable) {
  const std::vector<Node> nodes = {bus("b1"), bus("b2"), bus("b3"), bus("b4")};
  for (const TopologyDraft& content :
       {draft(nodes, {feeds("e1", "b1", "b2"), feeds("e2", "b2", "b3"), feeds("e1", "b3", "b4")}),
        draft(nodes, {tie("e1", "b1", "b2"), tie("e2", "b1", "b3"), tie("e3", "b2", "b1")})}) {
    const std::string image = stored_image(content);
    const Result<Topology> read = Topology::decode(image);
    PT_REQUIRE_OK(read);
    PT_CHECK(read.value().canonical_bytes().value() == image);
    PT_CHECK(read.value().digest() == digest_bytes(image));
  }
  // What the released rules refused is refused in an image as well.
  PT_CHECK_ERROR(Topology::decode(stored_image(draft(nodes, {tie("e1", "b1", "b2"), tie("e2", "b2", "b1")}))),
                 ErrorCode::DuplicateEdge);
}

/// b1 with the aliases a0 -> b1, a1 -> a0, a2 -> a1 and so on.
TopologyDraft alias_chain(std::size_t length) {
  TopologyDraft made = draft({bus("b1"), bus("b2")});
  std::string target = "b1";
  for (std::size_t index = 0; index < length; ++index) {
    const std::string name = "a" + std::to_string(index);
    made.aliases.push_back(alias(name, target));
    target = name;
  }
  return made;
}

PT_TEST(contract_structure, an_alias_names_its_node_over_any_number_of_aliases) {
  for (const std::size_t length : {std::size_t{1}, std::size_t{2}, std::size_t{3}, std::size_t{4}, std::size_t{40},
                                   std::size_t{5000}}) {
    TopologyDraft tested = alias_chain(length);
    const std::string last = "a" + std::to_string(length - 1);
    PT_CHECK_EQ(verdict(tested), std::string("valid"));
    // The name is as good as the node wherever a reference may stand.
    tested.edges = {feeds("e1", last, "b2")};
    tested.groups = {group("g1", {member(last), member("b2")})};
    tested.constraints = {exclusive("x1", {at(last, PortRole::Tie), at("b2", PortRole::Tie)})};
    const Result<Topology> made = Topology::create_first(tested);
    PT_REQUIRE_OK(made);
    const NodeId canonical = NodeId::parse("b1").value();
    const Result<NodeId> resolved = made.value().resolve(NodeId::parse(last).value());
    PT_REQUIRE_OK(resolved);
    PT_CHECK(resolved.value() == canonical);
    PT_CHECK(made.value().find_node(NodeId::parse(last).value()) == made.value().find_node(canonical));
    PT_CHECK(made.value().edges().front().from.node == canonical);
    PT_CHECK(made.value().groups().front().members.front().node == canonical);
    PT_CHECK(made.value().constraints().front().members.front().node == canonical);
    PT_CHECK_OK(Topology::decode(made.value().canonical_bytes().value()));
  }
}

PT_TEST(contract_structure, an_alias_that_never_reaches_a_node_is_refused_for_what_it_is) {
  const auto answer = [](std::vector<Alias> aliases) {
    TopologyDraft tested = draft({bus("b1")});
    tested.aliases = std::move(aliases);
    return all_issues(tested);
  };
  using Issues = std::vector<std::string>;
  PT_CHECK(answer({alias("a1", "a2"), alias("a2", "ghost")}) ==
           (Issues{expected(ErrorCode::AliasTargetMissing, "a1"), expected(ErrorCode::AliasTargetMissing, "a2")}));
  PT_CHECK(answer({alias("a1", "a2"), alias("a2", "a3"), alias("a3", "a2"), alias("a4", "b1")}) ==
           (Issues{expected(ErrorCode::AliasCycle, "a1"), expected(ErrorCode::AliasCycle, "a2"),
                   expected(ErrorCode::AliasCycle, "a3")}));
  PT_CHECK(answer({alias("a1", "a1")}) == Issues{expected(ErrorCode::AliasCycle, "a1")});
  PT_CHECK(answer({alias("b1", "b1")}) == Issues{expected(ErrorCode::IdentityConflict, "b1")});
}

PT_TEST(contract_structure, a_value_no_image_can_hold_is_refused_in_the_shape_stage) {
  const TopologyDraft sound = draft({feed("n1"), gear("n2"), transformer("n3"), node("n4", UpsAttributes{}), bus("n5"),
                                     node("n6", PduAttributes{}), circuit("n7", CircuitKind::Feeder),
                                     node("n8", TransferLinkAttributes{}), load("n9"), circuit("m1")},
                                    {contains("k1", "n2", "n7"), contains("k2", "n2", "m1"),
                                     edge("e1", EdgeKind::Feeds, at("m1", PortRole::Load), at("n9", PortRole::Attachment))});
  PT_CHECK_EQ(verdict(sound), std::string("valid"));

  const VoltageClass voltage = static_cast<VoltageClass>(9);
  const ExternalRefKind kind = static_cast<ExternalRefKind>(9);
  const auto change = [&sound](std::size_t index, const std::function<void(NodeAttributes&)>& spoil) {
    TopologyDraft made = sound;
    spoil(made.nodes[index].attributes);
    return made;
  };
  std::vector<std::pair<TopologyDraft, std::string>> rows;
  const auto spoiled = [&](std::size_t index, const char* name, const std::function<void(NodeAttributes&)>& spoil) {
    rows.emplace_back(change(index, spoil), expected(ErrorCode::MalformedRecord, name));
  };
  spoiled(0, "n1", [](NodeAttributes& a) { std::get<UtilityFeedAttributes>(a).feed_class = static_cast<FeedClass>(9); });
  spoiled(0, "n1", [&](NodeAttributes& a) { std::get<UtilityFeedAttributes>(a).nominal_voltage = voltage; });
  spoiled(1, "n2", [](NodeAttributes& a) { std::get<SwitchgearAttributes>(a).kind = static_cast<SwitchgearKind>(9); });
  spoiled(1, "n2", [&](NodeAttributes& a) { std::get<SwitchgearAttributes>(a).voltage = voltage; });
  spoiled(2, "n3", [&](NodeAttributes& a) { std::get<TransformerAttributes>(a).primary_class = voltage; });
  spoiled(2, "n3", [&](NodeAttributes& a) { std::get<TransformerAttributes>(a).secondary_class = voltage; });
  spoiled(2, "n3", [&](NodeAttributes& a) { std::get<TransformerAttributes>(a).tertiary_class = voltage; });
  spoiled(2, "n3", [](NodeAttributes& a) {
    std::get<TransformerAttributes>(a).winding = static_cast<WindingConfiguration>(9);
  });
  spoiled(3, "n4", [](NodeAttributes& a) { std::get<UpsAttributes>(a).topology = static_cast<UpsTopology>(9); });
  spoiled(3, "n4", [&](NodeAttributes& a) { std::get<UpsAttributes>(a).voltage = voltage; });
  spoiled(4, "n5", [](NodeAttributes& a) { std::get<BusAttributes>(a).kind = static_cast<BusKind>(9); });
  spoiled(4, "n5", [&](NodeAttributes& a) { std::get<BusAttributes>(a).voltage = voltage; });
  spoiled(5, "n6", [](NodeAttributes& a) { std::get<PduAttributes>(a).kind = static_cast<PduKind>(9); });
  spoiled(5, "n6", [&](NodeAttributes& a) { std::get<PduAttributes>(a).voltage = voltage; });
  spoiled(6, "n7", [](NodeAttributes& a) { std::get<CircuitAttributes>(a).kind = static_cast<CircuitKind>(9); });
  spoiled(6, "n7", [&](NodeAttributes& a) { std::get<CircuitAttributes>(a).voltage = voltage; });
  spoiled(7, "n8", [](NodeAttributes& a) { std::get<TransferLinkAttributes>(a).kind = static_cast<TransferKind>(9); });
  spoiled(7, "n8", [](NodeAttributes& a) {
    std::get<TransferLinkAttributes>(a).transition = static_cast<TransferTransition>(9);
  });
  spoiled(7, "n8", [&](NodeAttributes& a) { std::get<TransferLinkAttributes>(a).voltage = voltage; });
  spoiled(8, "n9", [](NodeAttributes& a) {
    std::get<LoadAttachmentPointAttributes>(a).attachment = static_cast<AttachmentKind>(9);
  });
  spoiled(8, "n9", [&](NodeAttributes& a) { std::get<LoadAttachmentPointAttributes>(a).consumer.kind = kind; });
  const auto other = [&](const std::string& answer, const std::function<void(TopologyDraft&)>& spoil) {
    TopologyDraft made = sound;
    spoil(made);
    rows.emplace_back(std::move(made), answer);
  };
  other(expected(ErrorCode::MalformedRecord, "n1"),
        [&](TopologyDraft& d) { d.nodes[0].references = {reference(kind, "r")}; });
  other(expected(ErrorCode::MalformedRecord, "e2"), [](TopologyDraft& d) {
    d.edges.push_back(edge("e2", static_cast<EdgeKind>(9), at("n1", PortRole::Source), at("n5", PortRole::Input)));
  });
  other(expected(ErrorCode::MalformedRecord, "g1"), [](TopologyDraft& d) {
    d.groups = {group("g1", {member("n1")})};
    d.groups[0].scheme = static_cast<RedundancyScheme>(9);
  });
  other(expected(ErrorCode::MalformedRecord, "g1"),
        [&](TopologyDraft& d) { d.groups = {group("g1", {member("n1", reference(kind, "r"))})}; });
  other(expected(ErrorCode::MalformedRecord, "provenance"),
        [](TopologyDraft& d) { d.provenance.origin = static_cast<ProvenanceOrigin>(9); });
  other(expected(ErrorCode::MalformedRecord, "provenance"),
        [&](TopologyDraft& d) { d.provenance.source_reference = reference(kind, "r"); });
  other(expected(ErrorCode::MalformedRecord, "provenance"),
        [](TopologyDraft& d) { d.provenance.source_reference = reference(ExternalRefKind::Registry, ""); });
  for (const char* name : {"a\x01", "\xFF", "a\nb"}) {
    other(expected(ErrorCode::TextTooLong, "x1"), [name](TopologyDraft& d) {
      d.constraints = {exclusive("x1", {at("n1", PortRole::Source), at("n5", PortRole::Tie)})};
      d.constraints[0].display_name = name;
    });
  }
  for (std::size_t index = 0; index < rows.size(); ++index) {
    const std::string answer = verdict(rows[index].first);
    if (answer != rows[index].second) {
      PT_FAIL("row " + std::to_string(index) + ": " + answer + " instead of " + rows[index].second);
    }
  }
}

PT_TEST(contract_structure, the_origins_do_not_depend_on_the_end_a_tie_is_written_from) {
  const std::vector<Node> nodes = {feed("u1"), bus("b1"), bus("b2"), bus("b3")};
  const Edge supply = edge("e1", EdgeKind::Feeds, at("u1", PortRole::Source), at("b1", PortRole::Input));
  for (const bool turned : {false, true}) {
    const Edge between = turned ? tie("t1", "b2", "b1") : tie("t1", "b1", "b2");
    const Topology made = Topology::create_first(draft(nodes, {supply, between})).value();
    std::string origins;
    for (const NodeId& source : made.structural_sources()) {
      origins += source.str() + " ";
    }
    // b2 is supplied over the tie; nothing at all leads to b3.
    PT_CHECK_EQ(origins, std::string("b3 u1 "));
  }
}

PT_TEST(contract_structure, the_edges_of_an_element_are_found_under_every_name) {
  TopologyDraft tested = draft({bus("b1"), bus("b2"), bus("b3")}, {feeds("e1", "b1", "b2"), feeds("e2", "b2", "b3")});
  tested.aliases = {alias("old", "b2")};
  const Topology made = Topology::create_first(tested).value();
  for (const char* name : {"b2", "old"}) {
    const NodeId id = NodeId::parse(name).value();
    PT_REQUIRE(made.out_edges(id).size() == 1);
    PT_REQUIRE(made.in_edges(id).size() == 1);
    PT_CHECK_EQ(made.out_edges(id)[0].str(), std::string("e2"));
    PT_CHECK_EQ(made.in_edges(id)[0].str(), std::string("e1"));
  }
  PT_CHECK(made.out_edges(NodeId::parse("nobody").value()).empty());
}

PT_TEST(contract_structure, containment_is_a_forest_of_the_documented_pairs) {
  const auto kinds = [](const char* name) {
    return std::vector<Node>{feed(name), gear(name), transformer(name), node(name, UpsAttributes{}), bus(name),
                             node(name, PduAttributes{}), circuit(name, CircuitKind::Feeder),
                             node(name, TransferLinkAttributes{}), load(name)};
  };
  for (const Node& container : kinds("outer")) {
    for (const Node& contained : kinds("inner")) {
      const NodeKind outer = container.kind();
      const NodeKind inner = contained.kind();
      const bool encloses = outer == NodeKind::Switchgear || outer == NodeKind::Pdu;
      const bool enclosed = inner == NodeKind::Pdu || inner == NodeKind::Bus || inner == NodeKind::Circuit;
      std::string wanted = "valid";
      if (!encloses || !enclosed) {
        wanted = expected(ErrorCode::InvalidPortForKind, "k1");
      } else if (outer == NodeKind::Pdu && inner == NodeKind::Pdu) {
        wanted = expected(ErrorCode::ContainmentKindInvalid, "k1");
      }
      PT_CHECK_EQ(verdict(draft({container, contained}, {contains("k1", "outer", "inner")})), wanted);
    }
  }
  // One container only, also when it is written under two names or is nested.
  TopologyDraft tested = draft({gear("g1"), gear("g2"), node("p1", PduAttributes{}), circuit("c1", CircuitKind::Feeder)},
                               {contains("k1", "g1", "p1"), contains("k2", "p1", "c1")});
  PT_CHECK_EQ(verdict(tested), std::string("valid"));
  tested.edges.push_back(contains("k3", "g1", "c1"));
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::AmbiguousParentage, "k3"));
  tested.aliases = {alias("old", "p1")};
  tested.edges.back() = contains("k3", "old", "c1");
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::DuplicateEdge, "k3"));
  tested.edges = {contains("k1", "g1", "p1")};
  PT_CHECK_EQ(verdict(tested), expected(ErrorCode::MissingContainer, "c1"));
}

PT_TEST(contract_structure, an_attachment_point_has_as_many_circuits_as_cords) {
  for (const AttachmentKind cords : {AttachmentKind::SingleCorded, AttachmentKind::DualCorded}) {
    for (std::size_t count = 0; count < 4; ++count) {
      TopologyDraft tested = draft({gear("g1"), load("l1", cords)});
      for (std::size_t index = 0; index < count; ++index) {
        const std::string name = "c" + std::to_string(index);
        tested.nodes.push_back(circuit(name));
        tested.edges.push_back(contains("k-" + name, "g1", name));
        tested.edges.push_back(edge("e-" + name, EdgeKind::Feeds, at(name, PortRole::Load), at("l1", PortRole::Attachment)));
      }
      const std::size_t wanted = cords == AttachmentKind::DualCorded ? 2 : 1;
      PT_CHECK_EQ(verdict(tested),
                  count == wanted ? std::string("valid") : expected(ErrorCode::AttachmentCardinality, "l1"));
    }
  }
}

PT_TEST(contract_structure, a_constraint_names_two_different_endpoints_and_a_bound_between) {
  TopologyDraft tested = draft({bus("b1"), bus("b2"), bus("b3")});
  tested.aliases = {alias("old", "b1")};
  const auto answer = [&tested](std::vector<Endpoint> members, std::uint32_t most) {
    tested.constraints = {exclusive("x1", std::move(members), most)};
    return verdict(tested);
  };
  const std::vector<Endpoint> three = {at("b1", PortRole::Tie), at("b2", PortRole::Tie), at("b3", PortRole::Input)};
  PT_CHECK_EQ(answer(three, 0), expected(ErrorCode::ExclusivityCardinality, "x1"));
  PT_CHECK_EQ(answer(three, 1), std::string("valid"));
  PT_CHECK_EQ(answer(three, 2), std::string("valid"));
  PT_CHECK_EQ(answer(three, 3), expected(ErrorCode::ExclusivityCardinality, "x1"));
  PT_CHECK_EQ(answer(three, 0xFFFFFFFFu), expected(ErrorCode::ExclusivityCardinality, "x1"));
  PT_CHECK_EQ(answer({at("b1", PortRole::Tie), at("b2", PortRole::Tie), at("old", PortRole::Tie)}, 1),
              expected(ErrorCode::ExclusivityMemberDuplicate, "x1"));
  PT_CHECK_EQ(answer({at("b1", PortRole::Tie), at("old", PortRole::Input)}, 1), std::string("valid"));
  PT_CHECK_EQ(answer({at("b1", PortRole::Tie), at("b2", PortRole::Source)}, 1),
              expected(ErrorCode::ExclusivityMemberInvalid, "x1:b2"));
}

PT_TEST(contract_structure, the_first_generation_is_create_without_a_parent) {
  const TopologyDraft content = draft({bus("b2"), bus("b1")}, {tie("e1", "b2", "b1")});
  const Topology first = Topology::create_first(content).value();
  const Topology same = Topology::create(TopologyGeneration(1), TopologyGeneration(0), Digest{}, content).value();
  PT_CHECK(first.digest() == same.digest());
  const Topology next = Topology::create(TopologyGeneration(4), first.generation(), first.digest(), content).value();
  const Topology read = Topology::decode(next.canonical_bytes().value()).value();
  PT_CHECK_EQ(read.generation().value(), std::uint64_t{4});
  PT_CHECK(read.parent_digest() == first.digest());
  PT_CHECK(read.facility() == next.facility());
  PT_CHECK(read.digest() == next.digest());
  PT_CHECK_EQ(read.parent_generation().value(), std::uint64_t{1});
  PT_CHECK(Topology::create_first(read.to_draft()).value().digest() == first.digest());
}

/// Groups digits, as many locales of the operating system do.
class GroupedDigits : public std::numpunct<char> {
 protected:
  char do_thousands_sep() const override { return '.'; }
  std::string do_grouping() const override { return "\3"; }
};

PT_TEST(contract_structure, the_rendering_does_not_follow_the_locale_of_the_program) {
  TopologyDraft content = draft({bus("b1")});
  content.facility.generation = ExternalGeneration(1234567);
  const Topology made = Topology::create(TopologyGeneration(9876), TopologyGeneration(0), Digest{}, content).value();
  const std::string plain = made.render_text();
  const std::locale before = std::locale::global(std::locale(std::locale::classic(), new GroupedDigits));
  const std::string grouped = made.render_text();
  std::locale::global(before);
  PT_CHECK_EQ(grouped, plain);
  PT_CHECK(plain.find("generation 9876\n") != std::string::npos);
}

}  // namespace
