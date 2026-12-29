// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// The queries against an independent reference. The reference knows the README and
// the header comments only: feeds edges conduct one way, ties both ways, containment
// never; a source is an element nothing leads to; a path visits no element twice.
// Everything it answers is found by trying it out on small random facilities.

#include <algorithm>
#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "contract/query_support.hpp"
#include "test_rng.hpp"

namespace {

using namespace dccp::power_topology;
using ptest::id;
using ptest::names;

#if defined(__SANITIZE_ADDRESS__) || !defined(NDEBUG)
constexpr int kRounds = 25;
#else
constexpr int kRounds = 250;
#endif

struct Element {
  std::string name;
  std::string kind;  // feed, gear, transfer, link, xfmr, ups, bus, pdu, feeder, branch, single, dual
  std::string container;
};

struct Link {
  std::string name;
  std::size_t from = 0;
  std::string from_port;
  std::size_t to = 0;
  std::string to_port;
  bool tie = false;
};

struct Rule {
  std::string name;
  std::size_t allowed = 1;
  std::vector<std::string> members;
};

struct Facility {
  std::vector<Element> elements;
  std::vector<Link> links;
  std::vector<Rule> rules;
};

std::vector<std::string> inputs_of(const std::string& kind) {
  if (kind == "gear" || kind == "bus") return {"input"};
  if (kind == "transfer" || kind == "link" || kind == "pdu") return {"input_a", "input_b"};
  if (kind == "xfmr") return {"primary"};
  if (kind == "ups") return {"input", "bypass"};
  if (kind == "feeder" || kind == "branch") return {"line"};
  return {};
}

std::vector<std::string> outputs_of(const std::string& kind) {
  if (kind == "feed") return {"source"};
  if (kind == "xfmr") return {"secondary", "tertiary"};
  if (kind == "feeder") return {"load"};
  if (kind == "branch" || kind == "single" || kind == "dual") return {};
  return {"output"};
}

Facility random_facility(ptest::Rng& rng) {
  Facility facility;
  const std::vector<std::string> kinds{"gear", "transfer", "link", "xfmr", "ups", "bus", "bus", "pdu", "pdu", "feeder", "gear"};
  const auto add = [&facility](const std::string& kind) {
    const std::size_t index = facility.elements.size();
    // The identities do not follow the order of the elements.
    facility.elements.push_back({"n" + std::to_string((index * 7 + 3) % 29) + "-" + kind, kind, ""});
    return index;
  };
  const std::size_t feeds = 1 + static_cast<std::size_t>(rng.uniform_below(3));
  for (std::size_t index = 0; index < feeds; ++index) {
    add("feed");
  }
  const std::size_t box = add("pdu");
  const std::size_t middle = 3 + static_cast<std::size_t>(rng.uniform_below(6));
  for (std::size_t index = 0; index < middle; ++index) {
    add(kinds[static_cast<std::size_t>(rng.uniform_below(kinds.size()))]);
  }
  const std::size_t branches = 2 + static_cast<std::size_t>(rng.uniform_below(2));
  std::vector<std::size_t> branch;
  for (std::size_t index = 0; index < branches; ++index) {
    branch.push_back(add("branch"));
  }
  std::set<std::string> used;
  const auto connect = [&](std::size_t from, const std::string& from_port, std::size_t to, const std::string& to_port) {
    if (from == to || !used.insert(std::to_string(from) + from_port + ">" + std::to_string(to) + to_port).second) {
      return;
    }
    const std::size_t index = facility.links.size();
    facility.links.push_back({"e" + std::to_string((index * 11 + 5) % 97), from, from_port, to, to_port, false});
  };
  const auto pick = [&rng](const std::vector<std::string>& ports) {
    return ports[static_cast<std::size_t>(rng.uniform_below(ports.size()))];
  };
  const std::size_t distribution = facility.elements.size();
  const std::size_t wanted = distribution + static_cast<std::size_t>(rng.uniform_below(6));
  for (std::size_t step = 0; step < wanted; ++step) {
    const std::size_t from = static_cast<std::size_t>(rng.uniform_below(distribution));
    const std::size_t to = static_cast<std::size_t>(rng.uniform_below(distribution));
    const auto outputs = outputs_of(facility.elements[from].kind);
    const auto inputs = inputs_of(facility.elements[to].kind);
    const bool feeder_to_circuit = facility.elements[from].kind == "feeder" && inputs == std::vector<std::string>{"line"};
    if (!outputs.empty() && !inputs.empty() && !feeder_to_circuit) {
      connect(from, pick(outputs), to, pick(inputs));
    }
  }
  // Ties between switchboards and buses. An element with a tie always has a feed as well.
  std::vector<std::size_t> tied;
  for (std::size_t index = 0; index < distribution; ++index) {
    const std::string& kind = facility.elements[index].kind;
    if (kind == "gear" || kind == "transfer" || kind == "bus") {
      tied.push_back(index);
    }
  }
  std::set<std::pair<std::size_t, std::size_t>> pairs;
  for (std::size_t step = 0; tied.size() > 1 && step < 3; ++step) {
    const std::size_t one = tied[static_cast<std::size_t>(rng.uniform_below(tied.size()))];
    const std::size_t two = tied[static_cast<std::size_t>(rng.uniform_below(tied.size()))];
    if (one == two || !pairs.insert(std::minmax(one, two)).second) {
      continue;
    }
    const std::size_t index = facility.links.size();
    facility.links.push_back({"e" + std::to_string((index * 11 + 5) % 97), one, "tie", two, "tie", true});
    for (const std::size_t end : {one, two}) {
      const bool has_feed = std::any_of(facility.links.begin(), facility.links.end(),
                                        [end](const Link& link) { return !link.tie && link.to == end; });
      if (!has_feed) {
        connect(static_cast<std::size_t>(rng.uniform_below(feeds)), "source", end, pick(inputs_of(facility.elements[end].kind)));
      }
    }
  }
  // Loads: one on the first branch circuit, one on the first two.
  const std::size_t single = add("single");
  connect(branch[0], "load", single, "attachment");
  const std::size_t dual = add("dual");
  connect(branch[0], "load", dual, "attachment");
  connect(branch[1], "load", dual, "attachment");
  for (Element& element : facility.elements) {
    if (element.kind == "feeder" || element.kind == "branch") {
      element.container = facility.elements[box].name;
    } else if (element.kind == "bus" && rng.chance(1, 3)) {
      element.container = facility.elements[box].name;
    }
  }
  // Exclusivity rules over endpoints that links use.
  for (std::size_t rule = 0; rule < 2; ++rule) {
    std::set<std::string> members;
    for (std::size_t step = 0; step < 4; ++step) {
      const Link& link = facility.links[static_cast<std::size_t>(rng.uniform_below(facility.links.size()))];
      members.insert(rng.chance(1, 2) ? facility.elements[link.from].name + "." + link.from_port
                                      : facility.elements[link.to].name + "." + link.to_port);
    }
    if (members.size() > 1) {
      facility.rules.push_back({"x" + std::to_string(rule), 1 + static_cast<std::size_t>(rng.uniform_below(members.size() - 1)),
                                {members.begin(), members.end()}});
    }
  }
  return facility;
}

std::string document_of(const Facility& facility, const std::function<bool(std::size_t)>& reversed) {
  static const std::map<std::string, std::string> text{
      {"feed", "utility_feed class=primary voltage=low_voltage"},
      {"gear", "switchgear kind=main_switchboard voltage=low_voltage"},
      {"transfer", "switchgear kind=static_transfer_switch voltage=low_voltage"},
      {"link", "transfer_link kind=automatic voltage=low_voltage"},
      {"xfmr", "transformer primary=low_voltage secondary=low_voltage tertiary=low_voltage"},
      {"ups", "ups topology=rotary voltage=low_voltage"},
      {"bus", "bus kind=main voltage=low_voltage"},
      {"pdu", "pdu kind=floor voltage=low_voltage"},
      {"feeder", "circuit kind=feeder"},
      {"branch", "circuit kind=branch"},
      {"single", "load_attachment_point attachment=single_corded consumer=asset:s"},
      {"dual", "load_attachment_point attachment=dual_corded consumer=asset:d"}};
  std::string out = ptest::document_head();
  for (const Element& element : facility.elements) {
    out += "node " + element.name + " " + text.at(element.kind);
    if (!element.container.empty() && element.kind != "bus") {
      out += " in=" + element.container;
    }
    out += "\n";
    if (!element.container.empty() && element.kind == "bus") {
      out += "edge k-" + element.name + " contains " + element.container + ".enclosure -> " + element.name + ".enclosed\n";
    }
  }
  for (std::size_t index = 0; index < facility.links.size(); ++index) {
    const Link& link = facility.links[index];
    std::string from = facility.elements[link.from].name + "." + link.from_port;
    std::string to = facility.elements[link.to].name + "." + link.to_port;
    if (link.tie && reversed(index)) {
      std::swap(from, to);
    }
    out += "edge " + link.name + (link.tie ? " tie " : " feeds ") + from + " -> " + to + "\n";
  }
  for (const Rule& rule : facility.rules) {
    out += "exclusive " + rule.name + " max=" + std::to_string(rule.allowed);
    for (const std::string& member : rule.members) {
      out += " " + member;
    }
    out += "\n";
  }
  return out;
}

constexpr std::size_t kNobody = static_cast<std::size_t>(-1);

/// The reference: every question is answered by trying.
class Reference {
 public:
  Reference(const Facility& facility, bool ties) : facility_(facility), ties_(ties) {}

  std::size_t size() const { return facility_.elements.size(); }
  const std::string& name(std::size_t index) const { return facility_.elements[index].name; }

  /// True when power can pass over the link from the one element to the other.
  bool conducts(const Link& link, std::size_t from, std::size_t to) const {
    return (link.from == from && link.to == to) || (link.tie && link.from == to && link.to == from);
  }
  bool usable(const Link& link) const { return !link.tie || ties_; }

  bool is_source(std::size_t index) const {
    return std::none_of(facility_.links.begin(), facility_.links.end(), [index](const Link& link) {
      return link.to == index || (link.tie && link.from == index);
    });
  }

  /// Fewest links from one element to every other, without the removed one.
  std::vector<std::size_t> steps_from(std::size_t origin, std::size_t removed = kNobody) const {
    std::vector<std::size_t> steps(size(), kNobody);
    if (origin != removed) {
      steps[origin] = 0;
    }
    for (std::size_t round = 0; round < size(); ++round) {
      for (std::size_t from = 0; from < size(); ++from) {
        for (std::size_t to = 0; to < size(); ++to) {
          if (to == removed || steps[from] != round || steps[to] != kNobody) {
            continue;
          }
          for (const Link& link : facility_.links) {
            if (usable(link) && conducts(link, from, to)) {
              steps[to] = round + 1;
            }
          }
        }
      }
    }
    return steps;
  }

  std::set<std::string> sources_of(std::size_t element, std::size_t removed = kNobody) const {
    std::set<std::string> out;
    for (std::size_t source = 0; source < size(); ++source) {
      if (is_source(source) && steps_from(source, removed)[element] != kNobody) {
        out.insert(name(source));
      }
    }
    return out;
  }

  /// Every path that visits no element twice, as lists of links.
  std::vector<std::vector<std::size_t>> paths(std::size_t from, std::size_t to) const {
    std::vector<std::vector<std::size_t>> out;
    std::vector<bool> visited(size(), false);
    std::vector<std::size_t> links;
    const std::function<void(std::size_t)> walk = [&](std::size_t current) {
      if (current == to) {
        out.push_back(links);
        return;
      }
      visited[current] = true;
      for (std::size_t index = 0; index < facility_.links.size(); ++index) {
        const Link& link = facility_.links[index];
        for (std::size_t next = 0; usable(link) && next < size(); ++next) {
          if (!visited[next] && conducts(link, current, next)) {
            links.push_back(index);
            walk(next);
            links.pop_back();
          }
        }
      }
      visited[current] = false;
    };
    walk(from);
    return out;
  }

  std::set<std::string> endpoints(const std::vector<std::size_t>& path) const {
    std::set<std::string> out;
    for (const std::size_t index : path) {
      const Link& link = facility_.links[index];
      out.insert(name(link.from) + "." + link.from_port);
      out.insert(name(link.to) + "." + link.to_port);
    }
    return out;
  }

  bool has_exclusive_inputs(std::size_t element) const {
    const std::string& kind = facility_.elements[element].kind;
    if (kind == "transfer" || kind == "link") {
      return true;
    }
    const auto fed = [&](const std::string& port) {
      return std::any_of(facility_.links.begin(), facility_.links.end(),
                         [&](const Link& link) { return !link.tie && link.to == element && link.to_port == port; });
    };
    return kind == "pdu" && fed("input_a") && fed("input_b");
  }

  const Facility& facility() const { return facility_; }

 private:
  const Facility& facility_;
  bool ties_;
};

struct World {
  Facility facility;
  std::string document;
  Topology topology;
};

/// Runs a check on many facilities; the document of the first that fails is shown.
void on_random_facilities(std::uint64_t seed, const std::function<void(const World&, ptest::Rng&)>& check) {
  ptest::Rng rng(seed);
  for (int round = 0; round < kRounds; ++round) {
    World world;
    world.facility = random_facility(rng);
    world.document = document_of(world.facility, [&rng](std::size_t) { return rng.chance(1, 2); });
    world.topology = ptest::build(world.document);
    ptest::set_current_case_context("round " + std::to_string(round) + "\n" + world.document);
    check(world, rng);
  }
  ptest::set_current_case_context("");
}

QueryOptions random_options(ptest::Rng& rng) {
  QueryOptions options;
  options.follow_ties = rng.chance(3, 4);
  if (rng.chance(1, 2)) {
    options.max_depth = static_cast<std::size_t>(rng.uniform_below(8));
  }
  if (rng.chance(1, 3)) {
    options.max_results = static_cast<std::size_t>(rng.uniform_below(6));
  }
  return options;
}

const char* claim_text(bool possible) { return possible ? "structurally_possible" : "structurally_impossible"; }

/// A closure as the reference finds it: nearest first, then by identity.
void check_closure(const Reference& reference, std::size_t origin, bool upstream, const QueryOptions& options,
                   const std::vector<ReachedElement>& elements, bool truncated, ClaimClass claim) {
  std::vector<std::size_t> steps(reference.size(), kNobody);
  if (upstream) {
    for (std::size_t other = 0; other < reference.size(); ++other) {
      steps[other] = reference.steps_from(other)[origin];
    }
  } else {
    steps = reference.steps_from(origin);
  }
  std::vector<std::pair<std::size_t, std::string>> all;
  for (std::size_t other = 0; other < reference.size(); ++other) {
    if (other != origin && steps[other] != kNobody) {
      all.emplace_back(steps[other], reference.name(other));
    }
  }
  std::sort(all.begin(), all.end());
  std::vector<std::pair<std::size_t, std::string>> expected;
  for (const auto& entry : all) {
    if (entry.first <= options.max_depth && expected.size() < options.max_results) {
      expected.push_back(entry);
    }
  }
  std::vector<std::pair<std::size_t, std::string>> actual;
  for (const ReachedElement& element : elements) {
    actual.emplace_back(element.depth, element.node.str());
    // The arriving link leads from an element one step nearer and ends on the reported port.
    std::size_t here = kNobody;
    for (std::size_t other = 0; other < reference.size(); ++other) {
      here = reference.name(other) == element.node.str() ? other : here;
    }
    PT_REQUIRE(here != kNobody);
    bool explained = false;
    for (const Link& link : reference.facility().links) {
      for (std::size_t other = 0; link.name == element.via_edge.str() && other < reference.size(); ++other) {
        const bool arrives = upstream ? reference.conducts(link, here, other) : reference.conducts(link, other, here);
        const std::string& port = link.from == here ? link.from_port : link.to_port;
        explained = explained || (arrives && reference.usable(link) && steps[other] != kNobody &&
                                  steps[other] + 1 == steps[here] && port == to_token(element.entered_port));
      }
    }
    PT_CHECK(explained);
  }
  PT_CHECK(actual == expected);
  PT_CHECK_EQ(truncated, expected.size() < all.size());
  PT_CHECK_EQ(std::string(to_token(claim)), std::string(claim_text(!all.empty())));
}

PT_TEST(contract_model, closures_and_sources_agree_with_the_reference) {
  on_random_facilities(2321, [](const World& world, ptest::Rng& rng) {
    const QueryOptions options = random_options(rng);
    const Reference reference(world.facility, options.follow_ties);
    for (std::size_t origin = 0; origin < reference.size(); ++origin) {
      const NodeId name = id(reference.name(origin));
      auto up = upstream_of(world.topology, name, options);
      PT_REQUIRE_OK(up);
      check_closure(reference, origin, true, options, up.value().elements, up.value().truncated, up.value().claim);
      auto down = downstream_of(world.topology, name, options);
      PT_REQUIRE_OK(down);
      check_closure(reference, origin, false, options, down.value().elements, down.value().truncated, down.value().claim);
      auto blast = blast_radius(world.topology, name, options);
      PT_REQUIRE_OK(blast);
      std::string loads;
      std::vector<std::string> reached_loads;
      for (const ReachedElement& element : down.value().elements) {
        if (element.node.str().find("-single") != std::string::npos || element.node.str().find("-dual") != std::string::npos) {
          reached_loads.push_back(element.node.str());
        }
      }
      std::sort(reached_loads.begin(), reached_loads.end());
      for (const std::string& load : reached_loads) {
        loads += (loads.empty() ? "" : ",") + load;
      }
      PT_CHECK_EQ(names(blast.value().electrically_downstream), names(down.value().elements));
      PT_CHECK_EQ(names(blast.value().affected_attachment_points), loads);
      auto sources = sources_serving(world.topology, name, options);
      PT_REQUIRE_OK(sources);
      std::set<std::string> found;
      for (const NodeId& source : sources.value()) {
        found.insert(source.str());
      }
      PT_CHECK(found == reference.sources_of(origin));
      PT_CHECK_EQ(found.size(), sources.value().size());
    }
  });
}

PT_TEST(contract_model, paths_agree_with_the_reference) {
  on_random_facilities(2322, [](const World& world, ptest::Rng& rng) {
    const QueryOptions options = random_options(rng);
    const Reference reference(world.facility, options.follow_ties);
    const std::vector<Link>& links = world.facility.links;
    for (int query = 0; query < 6; ++query) {
      const std::size_t from = static_cast<std::size_t>(rng.uniform_below(reference.size()));
      const std::size_t to = query % 2 == 0 ? reference.size() - 1 : static_cast<std::size_t>(rng.uniform_below(reference.size()));
      std::map<std::string, std::vector<std::size_t>> all;
      std::size_t allowed = 0;
      for (const std::vector<std::size_t>& path : reference.paths(from, to)) {
        std::string text;
        for (const std::size_t link : path) {
          text += links[link].name + " ";
        }
        all.emplace(text, path);
        allowed += path.size() <= options.max_depth ? 1u : 0u;
      }
      auto answer = possible_paths(world.topology, id(reference.name(from)), id(reference.name(to)), options);
      PT_REQUIRE_OK(answer);
      const PathQueryResult& result = answer.value();
      const std::size_t bound = std::min(options.max_results, limits::kMaxPathCount);
      PT_CHECK_EQ(result.paths.size(), std::min(allowed, bound));
      PT_CHECK_EQ(result.truncated, result.paths.size() < all.size());
      PT_CHECK_EQ(std::string(to_token(result.claim)), std::string(claim_text(!all.empty())));
      std::set<std::string> served;
      for (const NodeId& source : result.reachable_sources) {
        served.insert(source.str());
      }
      PT_CHECK(served == reference.sources_of(to));

      std::vector<std::vector<std::size_t>> listed;
      std::set<std::string> seen;
      for (const PowerPath& path : result.paths) {
        std::string text;
        for (const EdgeId& edge : path.edges) {
          text += edge.str() + " ";
        }
        PT_CHECK(seen.insert(text).second);
        const auto known = all.find(text);
        PT_REQUIRE(known != all.end());
        listed.push_back(known->second);
        PT_CHECK(path.edges.size() <= options.max_depth);
        PT_REQUIRE(path.nodes.size() == path.edges.size() + 1);
        PT_CHECK_EQ(path.nodes.front().str(), reference.name(from));
        PT_CHECK_EQ(path.nodes.back().str(), reference.name(to));
        bool uses_tie = false;
        bool crosses = false;
        for (std::size_t step = 0; step < known->second.size(); ++step) {
          const Link& link = links[known->second[step]];
          uses_tie = uses_tie || link.tie;
          crosses = crosses || reference.has_exclusive_inputs(link.from) || reference.has_exclusive_inputs(link.to);
          const bool forward = path.nodes[step].str() == reference.name(link.from) && path.nodes[step + 1].str() == reference.name(link.to);
          const bool backward = path.nodes[step].str() == reference.name(link.to) && path.nodes[step + 1].str() == reference.name(link.from);
          PT_CHECK(forward || (link.tie && backward));
        }
        PT_CHECK_EQ(path.uses_tie, uses_tie);
        PT_CHECK_EQ(path.crosses_transfer, crosses);
        PT_CHECK_EQ(path.origin_source_count, reference.sources_of(from).size());
      }

      // Pairs that cannot both be energized, tried out one by one.
      std::vector<std::string> expected;
      for (std::size_t first = 0; first < listed.size(); ++first) {
        const std::set<std::string> one = reference.endpoints(listed[first]);
        for (std::size_t second = first + 1; second < listed.size(); ++second) {
          const std::set<std::string> two = reference.endpoints(listed[second]);
          const std::string pair = std::to_string(first) + "/" + std::to_string(second) + " ";
          for (const Rule& rule : world.facility.rules) {
            std::size_t in_one = 0;
            std::size_t in_two = 0;
            std::size_t in_any = 0;
            for (const std::string& member : rule.members) {
              in_one += one.count(member);
              in_two += two.count(member);
              in_any += one.count(member) + two.count(member) > 0 ? 1u : 0u;
            }
            if (in_one > 0 && in_two > 0 && in_any > rule.allowed) {
              expected.push_back(pair + "shared_explicit_constraint " + rule.name);
            }
          }
          for (const Element& element : world.facility.elements) {
            if (element.kind != "transfer" && element.kind != "link" && element.kind != "pdu") {
              continue;
            }
            const std::string a = element.name + ".input_a";
            const std::string b = element.name + ".input_b";
            if ((one.count(a) != 0 && two.count(b) != 0) || (one.count(b) != 0 && two.count(a) != 0)) {
              expected.push_back(pair + (element.kind == "pdu" ? "shared_dual_input_device " : "shared_transfer_inputs ") + element.name);
            }
          }
        }
      }
      std::vector<std::string> actual;
      for (const PathPairExclusivity& pair : result.exclusive_pairs) {
        actual.push_back(std::to_string(pair.first) + "/" + std::to_string(pair.second) + " " + std::string(to_token(pair.reason)) +
                         " " + pair.witness);
      }
      std::sort(expected.begin(), expected.end());
      std::sort(actual.begin(), actual.end());
      PT_CHECK_EQ(actual, expected);
    }
  });
}

PT_TEST(contract_model, common_dependencies_and_single_points_agree_with_the_reference) {
  on_random_facilities(2323, [](const World& world, ptest::Rng& rng) {
    QueryOptions options = random_options(rng);
    const Reference reference(world.facility, options.follow_ties);
    const std::size_t count = reference.size();
    std::vector<std::vector<std::size_t>> steps;
    for (std::size_t origin = 0; origin < count; ++origin) {
      steps.push_back(reference.steps_from(origin));
    }
    for (int query = 0; query < 5; ++query) {
      std::set<std::size_t> chosen;
      const std::uint64_t wanted = 1 + rng.uniform_below(3);
      for (std::uint64_t step = 0; step < wanted; ++step) {
        chosen.insert(static_cast<std::size_t>(rng.uniform_below(count)));
      }
      std::vector<NodeId> subjects;
      for (const std::size_t subject : chosen) {
        subjects.push_back(id(reference.name(subject)));
      }

      std::vector<std::string> near;
      std::size_t shared = 0;
      std::vector<std::string> candidates;
      std::size_t upstream_elements = 0;
      for (std::size_t element = 0; element < count; ++element) {
        bool of_all = chosen.count(element) == 0;
        bool within = true;
        bool of_any = false;
        bool of_any_within = false;
        for (const std::size_t subject : chosen) {
          const std::size_t distance = steps[element][subject];
          of_all = of_all && distance != kNobody;
          within = within && distance <= options.max_depth;
          of_any = of_any || (element != subject && distance != kNobody);
          of_any_within = of_any_within || (element != subject && distance <= options.max_depth && distance != kNobody);
        }
        shared += of_all ? 1u : 0u;
        if (of_all && within) {
          near.push_back(reference.name(element));
        }
        upstream_elements += of_any ? 1u : 0u;
        if (of_any_within) {
          candidates.push_back(reference.name(element));
        }
      }
      std::sort(near.begin(), near.end());
      near.resize(std::min(near.size(), options.max_results));
      auto common = common_dependencies(world.topology, subjects, options);
      PT_REQUIRE_OK(common);
      std::vector<std::string> found;
      for (const NodeId& element : common.value().dependencies) {
        found.push_back(element.str());
      }
      PT_CHECK_EQ(found, near);
      PT_CHECK_EQ(common.value().truncated, near.size() < shared);
      PT_CHECK_EQ(std::string(to_token(common.value().claim)), std::string(claim_text(shared > 0)));

      // Take every candidate out and see who loses the last source.
      std::vector<std::string> expected;
      std::sort(candidates.begin(), candidates.end());
      for (const std::string& candidate : candidates) {
        std::size_t removed = 0;
        while (reference.name(removed) != candidate) {
          ++removed;
        }
        std::vector<std::string> lost;
        for (const std::size_t subject : chosen) {
          if (!reference.sources_of(subject).empty() && reference.sources_of(subject, removed).empty()) {
            lost.push_back(reference.name(subject));
          }
        }
        std::sort(lost.begin(), lost.end());
        if (!lost.empty()) {
          std::string text = candidate + (reference.is_source(removed) ? " source" : "") + (lost.size() == chosen.size() ? " all" : "");
          for (const std::string& subject : lost) {
            text += " " + subject;
          }
          expected.push_back(text);
        }
      }
      const bool cut = expected.size() > options.max_results || candidates.size() < upstream_elements;
      expected.resize(std::min(expected.size(), options.max_results));
      auto points = single_points_of_structural_dependency(world.topology, subjects, options);
      PT_REQUIRE_OK(points);
      std::vector<std::string> actual;
      for (const DependencyPoint& point : points.value().points) {
        std::string text = point.node.str() + (point.is_structural_source ? " source" : "") + (point.disconnects_all_subjects ? " all" : "");
        for (const NodeId& subject : point.disconnected_subjects) {
          text += " " + subject.str();
        }
        actual.push_back(text);
      }
      PT_CHECK_EQ(actual, expected);
      PT_CHECK_EQ(points.value().truncated, cut);
      PT_CHECK_EQ(std::string(to_token(points.value().claim)),
                  std::string(claim_text(!expected.empty() || cut)));
    }
  });
}

PT_TEST(contract_model, attachment_reports_agree_with_the_reference) {
  on_random_facilities(2324, [](const World& world, ptest::Rng& rng) {
    QueryOptions options;
    options.follow_ties = rng.chance(1, 2);
    const Reference reference(world.facility, options.follow_ties);
    for (std::size_t load = reference.size() - 2; load < reference.size(); ++load) {
      auto answer = validate_attachment(world.topology, id(reference.name(load)), options);
      PT_REQUIRE_OK(answer);
      const AttachmentReport& report = answer.value();
      std::map<std::string, std::size_t> circuits;
      for (const Link& link : world.facility.links) {
        if (link.to == load) {
          circuits.emplace(reference.name(link.from), link.from);
        }
      }
      PT_REQUIRE(report.circuits.size() == circuits.size());
      PT_CHECK_EQ(report.expected_circuit_count, circuits.size());
      std::vector<std::set<std::string>> sources;
      std::vector<std::set<std::string>> upstream;
      std::size_t position = 0;
      for (const auto& [name, circuit] : circuits) {
        const AttachmentCircuit& reported = report.circuits[position++];
        PT_CHECK_EQ(reported.circuit.str(), name);
        PT_CHECK_EQ(reported.container.str(), world.facility.elements[circuit].container);
        sources.push_back(reference.sources_of(circuit));
        PT_CHECK_EQ(reported.feasible, !sources.back().empty());
        std::set<std::string> found;
        for (const NodeId& source : reported.sources) {
          found.insert(source.str());
        }
        PT_CHECK(found == sources.back());
        upstream.emplace_back();
        for (std::size_t element = 0; element < reference.size(); ++element) {
          if (reference.steps_from(element)[circuit] != kNobody) {
            upstream.back().insert(reference.name(element));
          }
        }
      }
      std::string expected = "well_formed";
      bool shares = false;
      if (circuits.size() == 2) {
        for (const std::string& element : upstream[0]) {
          shares = shares || upstream[1].count(element) != 0;
        }
        expected = shares ? "non_independent_sources"
                   : sources[0].empty() || sources[1].empty() ? "source_diversity_unproven" : "well_formed";
      }
      PT_CHECK_EQ(std::string(to_token(report.verdict)), expected);
      PT_CHECK_EQ(report.shared_dependencies.empty(), !shares);
      for (const NodeId& element : report.shared_dependencies) {
        PT_CHECK(upstream[0].count(element.str()) != 0 && upstream[1].count(element.str()) != 0);
      }
    }
  });
}

PT_TEST(contract_model, a_tie_written_the_other_way_round_gives_the_same_answers) {
  on_random_facilities(2325, [](const World& world, ptest::Rng& rng) {
    const Topology turned = ptest::build(document_of(world.facility, [&rng](std::size_t) { return rng.chance(1, 2); }));
    const QueryOptions options = random_options(rng);
    const auto answers = [&](const Topology& topology) {
      std::string out;
      for (const Element& element : world.facility.elements) {
        auto up = upstream_of(topology, id(element.name), options);
        auto down = downstream_of(topology, id(element.name), options);
        auto paths = possible_paths(topology, id(element.name), id(world.facility.elements.back().name), options);
        PT_REQUIRE_OK(up);
        PT_REQUIRE_OK(down);
        PT_REQUIRE_OK(paths);
        for (const auto* list : {&up.value().elements, &down.value().elements}) {
          for (const ReachedElement& reached : *list) {
            out += reached.node.str() + "<" + reached.via_edge.str() + " ";
          }
        }
        for (const PowerPath& path : paths.value().paths) {
          for (const EdgeId& edge : path.edges) {
            out += edge.str() + ">";
          }
          out += " ";
        }
        out += "\n";
      }
      return out;
    };
    PT_CHECK_EQ(answers(world.topology), answers(turned));
  });
}

}  // namespace
