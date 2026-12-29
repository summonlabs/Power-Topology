// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// What README promises about ptopctl, asked of the program itself.

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "contract/run_program.hpp"
#include "contract/scratch.hpp"
#include "store_support.hpp"
#include "test_framework.hpp"
#include "test_support.hpp"

#include "dccp/power_topology/text.hpp"

namespace {

using ptest::Finished;
using ptest::Program;

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::vector<std::string> lines_of(const std::string& text) {
  std::vector<std::string> lines;
  std::string line;
  for (const char letter : text) {
    if (letter == '\n') {
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      lines.push_back(line);
      line.clear();
    } else {
      line.push_back(letter);
    }
  }
  if (!line.empty()) {
    lines.push_back(line);
  }
  return lines;
}

// A working folder with a store named "site" in it.
class Site {
 public:
  Finished run(const std::vector<std::string>& arguments, bool writable = true) {
    Program program(scratch, PROGRAM_PTOPCTL, arguments, ptest::Scratch::utf8(scratch.path()), writable);
    return program.finish();
  }
  // The same with "--root site" in front.
  Finished ask(std::vector<std::string> arguments, bool writable = true) {
    arguments.insert(arguments.begin(), {"--root", "site"});
    return run(arguments, writable);
  }
  void write(const std::string& name, const std::string& text) {
    PT_REQUIRE(ptest::write_bytes(scratch.file(name), text));
  }
  void publish(const std::string& document) {
    const std::string name = "plan-" + std::to_string(++documents_) + ".ptg";
    write(name, document);
    const Finished published = ask({"publish", "--file", name});
    PT_CHECK_EQ(published.code, 0);
    PT_CHECK_EQ(published.err, std::string());
  }
  // An initialized store with the given number of generations.
  void prepare(int generations) {
    PT_REQUIRE(ask({"init", "--facility", "facility:dc-1@1"}).code == 0);
    for (int number = 1; number <= generations; ++number) {
      publish(number == 1 ? std::string(ptest::reference_document())
                          : ptest::reference_document_with_note("note " + std::to_string(number)));
    }
  }
  std::string generation_file(const std::string& number) const {
    for (const std::string& name : scratch.names("site/generations")) {
      if (has(name, "0" + number + "-")) {
        return scratch.file("site/generations/" + name);
      }
    }
    return std::string();
  }
  // Every folder and every file of the store with its bytes.
  std::map<std::string, std::string> contents() const {
    std::map<std::string, std::string> found;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(ptest::from_utf8(scratch.file("site")))) {
      const std::string name = ptest::Scratch::utf8(entry.path());
      found[name] = entry.is_directory() ? std::string("a folder") : ptest::read_bytes(name);
    }
    return found;
  }

  ptest::Scratch scratch;

 private:
  int documents_ = 0;
};

// The documented form of a failure: exit code, "error: CODE: message", details, boundary, all on stderr.
void check_refused(const Finished& answer, int code, const std::string& name) {
  PT_CHECK_EQ(answer.code, code);
  const std::vector<std::string> lines = lines_of(answer.err);
  PT_REQUIRE(lines.size() >= 2);
  PT_CHECK_EQ(lines.front().substr(0, name.size() + 9), "error: " + name + ": ");
  PT_CHECK_EQ(lines.back().substr(0, 10), std::string("boundary: "));
  for (std::size_t index = 1; index + 1 < lines.size(); ++index) {
    PT_CHECK_EQ(lines[index].substr(0, 8), std::string("detail: "));
  }
}

// A strict reader of one flat JSON object; keys() are the names in their order.
class JsonObject {
 public:
  explicit JsonObject(const std::string& text) : text_(text) {
    good_ = dccp::power_topology::is_valid_utf8(text) && object() && at_ == text_.size();
  }
  bool good() const { return good_; }
  const std::vector<std::string>& keys() const { return keys_; }
  std::string value(const std::string& key) const {
    const auto found = values_.find(key);
    return found == values_.end() ? std::string("(absent)") : found->second;
  }

 private:
  bool take(char letter) {
    if (at_ < text_.size() && text_[at_] == letter) {
      ++at_;
      return true;
    }
    return false;
  }
  bool string(std::string& out) {
    if (!take('"')) {
      return false;
    }
    while (at_ < text_.size()) {
      const char letter = text_[at_++];
      if (letter == '"') {
        return true;
      }
      if (static_cast<unsigned char>(letter) < 0x20U) {
        return false;
      }
      if (letter != '\\') {
        out.push_back(letter);
        continue;
      }
      if (at_ >= text_.size()) {
        return false;
      }
      const char escape = text_[at_++];
      if (escape == 'u') {
        if (at_ + 4 > text_.size()) {
          return false;
        }
        for (std::size_t end = at_ + 4; at_ < end; ++at_) {
          if (std::isxdigit(static_cast<unsigned char>(text_[at_])) == 0) {
            return false;
          }
        }
        out.push_back('?');
      } else if (std::string("\"\\/bfnrt").find(escape) != std::string::npos) {
        out.push_back(escape == 'n' ? '\n' : (escape == 't' ? '\t' : (escape == 'r' ? '\r' : escape)));
      } else {
        return false;
      }
    }
    return false;
  }
  bool any(std::string& out) {
    if (at_ < text_.size() && text_[at_] == '"') {
      return string(out);
    }
    if (take('[')) {
      if (take(']')) {
        return true;
      }
      do {
        std::string member;
        if (!any(member)) {
          return false;
        }
        out += member + ";";
      } while (take(','));
      return take(']');
    }
    const std::size_t start = at_;
    while (at_ < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[at_])) != 0 || text_[at_] == '-')) {
      ++at_;
    }
    out = text_.substr(start, at_ - start);
    return out == "true" || out == "false" ||
           (!out.empty() && out.find_first_not_of("0123456789", out.front() == '-' ? 1 : 0) == std::string::npos);
  }
  bool object() {
    if (!take('{')) {
      return false;
    }
    do {
      std::string key;
      std::string member;
      if (!string(key) || !take(':') || !any(member) || !values_.emplace(key, member).second) {
        return false;
      }
      keys_.push_back(key);
    } while (take(','));
    return take('}');
  }

  std::string text_;
  std::size_t at_ = 0;
  bool good_ = false;
  std::vector<std::string> keys_;
  std::map<std::string, std::string> values_;
};

JsonObject only_object(const Finished& answer) {
  const std::vector<std::string> lines = lines_of(answer.out);
  PT_CHECK_EQ(answer.code, 0);
  PT_REQUIRE(lines.size() == 1);
  JsonObject object(lines.front());
  PT_CHECK(object.good());
  return object;
}

const std::vector<std::vector<std::string>>& reading_verbs() {
  static const std::vector<std::vector<std::string>> verbs = {
      {"show"},
      {"nodes"},
      {"nodes", "--kind", "pdu"},
      {"node", "lap-1"},
      {"edges"},
      {"edges", "--kind", "tie"},
      {"paths", "--from", "util-a", "--to", "lap-1"},
      {"upstream", "lap-1"},
      {"downstream", "util-a"},
      {"common", "pdu-a", "pdu-b"},
      {"spof", "lap-1"},
      {"groups"},
      {"group", "rg-1"},
      {"attachment", "lap-1"},
      {"blast", "sw-a"},
      {"diff", "--from", "1", "--to", "2"},
      {"history"},
      {"verify"},
      {"verify", "--shallow", "--no-idempotency"},
      {"info"}};
  return verbs;
}

}  // namespace

PT_TEST(contract_tool, names_outside_the_code_page_of_the_host_work) {
  Site site;
  const std::string root = "werk-\xD0\x96-\xE6\x97\xA5";
  const std::string plan = "plan-\xD0\x96.ptg";
  site.write(plan, ptest::reference_document());
  PT_CHECK_EQ(site.run({"--root", root, "init", "--facility", "facility:dc-1@1"}).code, 0);
  PT_CHECK(std::filesystem::exists(ptest::from_utf8(site.scratch.file(root + "/manifest"))));
  PT_CHECK_EQ(site.run({"--root", root, "publish", "--file", plan}).code, 0);
  PT_CHECK_EQ(only_object(site.run({"--root", root, "--json", "import", "--file", plan})).value("file"), plan);
  PT_CHECK_EQ(only_object(site.run({"--root", root, "--json", "info"})).value("root"), root);
}

PT_TEST(contract_tool, a_result_that_cannot_be_written_is_no_success) {
  Site site;
  site.prepare(0);
  site.write("plan.ptg", ptest::reference_document());
  check_refused(site.ask({"version"}, false), 5, "IO_ERROR");
  check_refused(site.ask({"--json", "info"}, false), 5, "IO_ERROR");
  check_refused(site.ask({"publish", "--file", "plan.ptg"}, false), 5, "IO_ERROR");
  // The publication itself stands, and the retry gets the receipt that was lost.
  const Finished retry = site.ask({"publish", "--file", "plan.ptg"});
  PT_CHECK_EQ(retry.code, 0);
  PT_CHECK(has(retry.out, "generation=1 ") && has(retry.out, "replayed=true"));
}

PT_TEST(contract_tool, a_damaged_floor_is_an_integrity_rejection) {
  Site site;
  site.prepare(1);
  const std::string floor = ptest::read_bytes(site.scratch.file("site/floor"));
  site.write("site/floor", "PWRT-FLOOR 1\nfloor 0\n" + floor.substr(floor.find("checksum ")));
  PT_CHECK_EQ(site.ask({"info"}).code, 5);
  PT_CHECK_EQ(site.ask({"verify"}).code, 5);
  PT_CHECK_EQ(site.ask({"publish", "--file", "plan-1.ptg"}).code, 5);
}

PT_TEST(contract_tool, a_damaged_generation_is_an_integrity_rejection) {
  Site site;
  site.prepare(2);
  const std::string file = site.generation_file("1");
  const std::string whole = ptest::read_bytes(file);
  PT_REQUIRE(whole.size() > 200);
  for (const std::string& damaged : {std::string(), whole.substr(0, 20), whole.substr(0, whole.size() / 2),
                                     whole.substr(0, whole.size() - 1) + "?", whole + "?"}) {
    PT_REQUIRE(ptest::write_bytes(file, damaged));
    PT_CHECK_EQ(site.ask({"show", "--generation", "1"}).code, 5);
    PT_CHECK_EQ(site.ask({"diff", "--from", "1", "--to", "2"}).code, 5);
  }
  PT_REQUIRE(ptest::write_bytes(file, whole));
  PT_CHECK_EQ(site.ask({"show", "--generation", "1"}).code, 0);
}

PT_TEST(contract_tool, recover_without_adoption_adopts_nothing) {
  Site site;
  site.prepare(2);
  PT_REQUIRE(ptest::write_bytes(site.generation_file("2"), "no generation"));
  const auto before = site.contents();
  check_refused(site.ask({"recover", "--no-adopt"}), 5, "RECOVERY_UNAVAILABLE");
  PT_CHECK(site.contents() == before);
}

PT_TEST(contract_tool, recover_names_the_adoption_it_made) {
  Site site;
  site.prepare(2);
  PT_REQUIRE(ptest::write_bytes(site.generation_file("2"), "no generation"));
  const JsonObject adopted = only_object(site.ask({"--json", "recover"}));
  PT_CHECK_EQ(adopted.value("outcome"), std::string("adopted_previous"));
  PT_CHECK_EQ(adopted.value("head_after"), std::string("1"));
  PT_CHECK(!has(adopted.value("explanation"), "nothing was changed"));
  const JsonObject healthy = only_object(site.ask({"--json", "recover", "--no-adopt"}));
  PT_CHECK_EQ(healthy.value("outcome"), std::string("no_action"));
  PT_CHECK_EQ(healthy.value("head_after"), std::string("1"));
}

PT_TEST(contract_tool, an_option_is_never_the_value_of_the_option_before_it) {
  Site site;
  check_refused(site.ask({"init", "--facility", "--store-id"}), 2, "INVALID_ARGUMENT");
  check_refused(site.run({"--root", "--quiet", "init"}), 2, "INVALID_ARGUMENT");
  check_refused(site.ask({"publish", "--file", "--mutation"}), 2, "INVALID_ARGUMENT");
  PT_CHECK(!std::filesystem::exists(ptest::from_utf8(site.scratch.file("site"))));
  PT_CHECK(!std::filesystem::exists(ptest::from_utf8(site.scratch.file("--quiet"))));
}

PT_TEST(contract_tool, a_repeated_option_is_refused_and_not_dropped) {
  Site site;
  site.prepare(1);
  site.write("other.ptg", ptest::reference_document_without_tie());
  const auto before = site.contents();
  check_refused(site.ask({"publish", "--file", "plan-1.ptg", "--file", "other.ptg"}), 2, "INVALID_ARGUMENT");
  check_refused(site.ask({"publish", "--file", "other.ptg", "--mutation", "m1", "--mutation", "m2"}), 2,
                "INVALID_ARGUMENT");
  check_refused(site.ask({"show", "--generation", "9", "--generation", "1"}), 2, "INVALID_ARGUMENT");
  check_refused(site.run({"--root", "elsewhere", "--root", "site", "info"}), 2, "INVALID_ARGUMENT");
  PT_CHECK(site.contents() == before);
}

PT_TEST(contract_tool, the_facility_keeps_every_byte_or_is_refused) {
  Site site;
  for (const char* facility : {"facility:dc#1", "facility:dc-1 # east", "facility:dc-1 ", " facility:dc-1",
                               "facility:dc-1\nfacility", "facility:dc-1\r", ""}) {
    check_refused(site.ask({"init", "--facility", facility}), 2, "INVALID_ARGUMENT");
  }
  PT_CHECK(!std::filesystem::exists(ptest::from_utf8(site.scratch.file("site"))));
  PT_CHECK_EQ(site.ask({"init", "--facility", "facility:\"dc#1\"@4"}).code, 0);
  PT_CHECK_EQ(only_object(site.ask({"--json", "info"})).value("facility"), std::string("facility:\"dc#1\"@4"));
}

PT_TEST(contract_tool, a_facility_of_the_documented_length_is_accepted) {
  Site site;
  const std::string longest(512, 'a');
  PT_CHECK_EQ(site.ask({"init", "--facility", "facility:" + longest + "@4"}).code, 0);
  PT_CHECK_EQ(only_object(site.ask({"--json", "info"})).value("facility"), "facility:" + longest + "@4");
  check_refused(site.run({"--root", "longer", "init", "--facility", "facility:" + longest + "a"}), 2,
                "INVALID_ARGUMENT");
}

PT_TEST(contract_tool, an_identity_never_starts_a_line_of_its_own) {
  Site site;
  site.prepare(1);
  std::string document = ptest::reference_document();
  const std::string witness = "witness=\"reference fixture\"";
  document.replace(document.find(witness), witness.size(),
                   witness + " source=registry:\"r1\\nfacility facility:forged@9\"@3");
  site.publish(document);
  const Finished shown = site.ask({"show"});
  PT_CHECK_EQ(shown.code, 0);
  PT_CHECK_EQ(lines_of(shown.out).size(), std::size_t{6});
  PT_CHECK(has(shown.out, "source=registry:\"r1\\nfacility facility:forged@9\"@3"));

  std::string foreign = ptest::reference_document();
  const std::string facility = "facility facility:dc-1@1";
  foreign.replace(foreign.find(facility), facility.size(), "facility facility:\"dc-1\\nerror: OK\"@1");
  site.write("foreign.ptg", foreign);
  const Finished refused = site.ask({"publish", "--file", "foreign.ptg"});
  check_refused(refused, 3, "FACILITY_MISMATCH");
  PT_CHECK_EQ(lines_of(refused.err).size(), std::size_t{2});
}

PT_TEST(contract_tool, a_long_subject_is_cut_between_characters) {
  Site site;
  std::string name = "a";
  for (int count = 0; count < 100; ++count) {
    name += "\xD0\x96";
  }
  const Finished refused = site.ask({"import", "--file", name});
  check_refused(refused, 2, "INVALID_ARGUMENT");
  PT_CHECK(has(refused.err, "[subject=a\xD0\x96"));
  PT_CHECK(dccp::power_topology::is_valid_utf8(refused.err));
}

PT_TEST(contract_tool, a_relative_root_never_becomes_an_absolute_one) {
  Site site;
  site.prepare(1);
  for (const char* root : {"./site", ".//site", "././site", ".///.//site"}) {
    const Finished answer = site.run({"--root", root, "info"});
    PT_CHECK_EQ(answer.code, 0);
    PT_CHECK(has(answer.out, "head 1 "));
  }
}

PT_TEST(contract_tool, node_says_when_its_count_is_only_a_prefix) {
  Site site;
  std::string document =
      "facility facility:dc-1@1\n"
      "node util-a utility_feed class=primary voltage=low_voltage\n"
      "node sw-a switchgear kind=main_switchboard voltage=low_voltage\n"
      "edge e-ua feeds util-a.source -> sw-a.input\n";
  constexpr int kUnits = 16390;  // six more than a query answers
  for (int unit = 0; unit < kUnits; ++unit) {
    const std::string number = std::to_string(unit);
    document += "node p" + number + " pdu kind=floor voltage=low_voltage\n";
    document += "edge e" + number + " feeds sw-a.output -> p" + number + ".input_a\n";
  }
  site.prepare(0);
  site.publish(document);
  const JsonObject bounded = only_object(site.ask({"--json", "node", "util-a"}));
  PT_CHECK_EQ(bounded.value("downstream_truncated"), std::string("true"));
  PT_CHECK_EQ(bounded.value("downstream_count"), std::string("16384"));
  PT_CHECK(has(site.ask({"node", "util-a"}).out, "downstream_count 16384 truncated=true"));
  PT_CHECK_EQ(only_object(site.ask({"--json", "node", "p0"})).value("downstream_truncated"), std::string("false"));
}

PT_TEST(contract_tool, json_is_one_well_formed_object_per_line) {
  Site site;
  site.prepare(1);
  std::string document = ptest::reference_document();
  document +=
      "node odd bus kind=distribution voltage=low_voltage name=\"S\xC3\xBC" "d \\\"A\\\" \\\\ \xE6\x97\xA5\"\n"
      "node c-odd circuit kind=branch in=pdu-a\n"
      "node lap-odd load_attachment_point attachment=single_corded consumer=asset:\"rack\\t\\x01 \\\"7\\\"\\n\\\\\"\n"
      "edge e-odd feeds pdu-a.output -> c-odd.line\n"
      "edge e-odd2 feeds c-odd.load -> lap-odd.attachment\n"
      "group rg-odd scheme=two_n name=\"\\\"odd\\\" \\\\\" pdu-a:failure_domain:\"fd \\\"a\\\"\\n\" pdu-b:failure_domain:fd-b\n";
  site.publish(document);
  std::vector<std::vector<std::string>> verbs = reading_verbs();
  verbs.push_back({"verbs"});
  verbs.push_back({"version"});
  verbs.push_back({"node", "lap-odd"});
  verbs.push_back({"node", "odd"});
  verbs.push_back({"group", "rg-odd"});
  verbs.push_back({"import", "--file", "plan-2.ptg"});
  verbs.push_back({"publish", "--file", "plan-2.ptg"});
  verbs.push_back({"recover"});
  for (std::vector<std::string> arguments : verbs) {
    arguments.push_back("--json");
    const Finished answer = site.ask(arguments);
    ptest::set_current_case_context(arguments.front());
    PT_CHECK_EQ(answer.code, 0);
    PT_CHECK_EQ(answer.err, std::string());
    const std::vector<std::string> lines = lines_of(answer.out);
    PT_CHECK(!lines.empty());
    for (const std::string& line : lines) {
      const JsonObject object(line);
      PT_CHECK(object.good());
      PT_CHECK(!object.keys().empty() && object.keys().front() == "verb");
    }
  }
  ptest::set_current_case_context("");
  const std::vector<std::string> receipt = {"verb",     "mutation",   "attempt",    "generation",        "parent_generation",
                                            "digest",   "durability", "replayed",   "head_after",        "head_digest_after",
                                            "posture"};
  PT_CHECK(only_object(site.ask({"--json", "publish", "--file", "plan-2.ptg"})).keys() == receipt);
}

PT_TEST(contract_tool, reading_changes_nothing_and_answers_byte_for_byte_the_same) {
  Site site;
  site.prepare(2);
  const auto before = site.contents();
  for (const std::vector<std::string>& arguments : reading_verbs()) {
    ptest::set_current_case_context(arguments.front());
    const Finished first = site.ask(arguments);
    const Finished second = site.ask(arguments);
    PT_CHECK_EQ(first.code, 0);
    PT_CHECK(!first.out.empty());
    PT_CHECK_EQ(first.out, second.out);
    PT_CHECK_EQ(first.err, std::string());
  }
  ptest::set_current_case_context("");
  PT_CHECK(site.contents() == before);
}

PT_TEST(contract_tool, a_wrong_command_line_is_a_usage_error) {
  Site site;
  site.prepare(1);
  const auto before = site.contents();
  const std::vector<std::vector<std::string>> wrong = {
      {},
      {"definitely-no-verb"},
      {"--jsn", "info"},
      {"info", "--jsn"},
      {"info", "surplus"},
      {"node"},
      {"node", "lap-1", "surplus"},
      {"node", ""},
      {"node", "-lap-1"},
      {"paths", "--from", "util-a"},
      {"paths", "--from", "util-a", "--to"},
      {"paths", "--from", "util-a", "--to", "lap-1", "--max-paths", "0"},
      {"paths", "--from", "util-a", "--to", "lap-1", "--max-paths", "513"},
      {"diff", "--from", "1"},
      {"show", "--generation", "12x"},
      {"show", "--generation", "-1"},
      {"show", "--generation", "+1"},
      {"show", "--generation", "1.0"},
      {"show", "--generation", "18446744073709551616"},
      {"publish"},
      {"publish", "--file", ""},
      {"publish", "--file", "absent.ptg"},
      {"publish", "--file", "plan-1.ptg", "--attempt", "0"},
      {"publish", "--file", "plan-1.ptg", "--attempt", "4294967296"},
      {"publish", "--file", "plan-1.ptg", "--mutation", "no blank"},
      {"nodes", "--kind", "generator"},
      {"verify", "--deeply"},
      {"recover", "--adopt"}};
  for (const std::vector<std::string>& arguments : wrong) {
    std::string words;
    for (const std::string& argument : arguments) {
      words += argument + " ";
    }
    ptest::set_current_case_context(words);
    const Finished answer = site.ask(arguments);
    check_refused(answer, 2, "INVALID_ARGUMENT");
    PT_CHECK_EQ(answer.out, std::string());
  }
  ptest::set_current_case_context("");
  PT_CHECK(site.contents() == before);
}

PT_TEST(contract_tool, every_class_of_failure_has_its_exit_code) {
  Site site;
  check_refused(site.ask({"info"}), 4, "STORE_NOT_FOUND");
  site.prepare(0);
  check_refused(site.ask({"show"}), 5, "HEAD_MISSING");
  check_refused(site.ask({"init"}), 4, "STORE_NOT_EMPTY");
  PT_CHECK_EQ(site.ask({"history"}).code, 0);
  PT_CHECK_EQ(site.ask({"verify"}).code, 0);
  site.publish(ptest::reference_document());
  site.publish(ptest::reference_document_without_tie());
  site.write("wrong.ptg", "facility facility:dc-1@1\nnode a utility_feed class=primary\nedge e feeds a.source -> b.input\n");
  check_refused(site.ask({"import", "--file", "wrong.ptg", "--explain"}), 3, "ENDPOINT_MISSING");
  check_refused(site.ask({"publish", "--file", "wrong.ptg"}), 3, "ENDPOINT_MISSING");
  check_refused(site.ask({"node", "nowhere"}), 3, "NOT_FOUND");
  check_refused(site.ask({"publish", "--file", "plan-2.ptg", "--mutation", "late", "--expect-generation", "1"}), 4,
                "STALE_BASE_GENERATION");
  PT_CHECK_EQ(site.ask({"publish", "--file", "plan-2.ptg", "--mutation", "once"}).code, 0);
  check_refused(site.ask({"publish", "--file", "plan-1.ptg", "--mutation", "once"}), 4, "IDEMPOTENCY_CONFLICT");
  check_refused(site.ask({"show", "--generation", "9"}), 5, "GENERATION_NOT_RETAINED");
  PT_REQUIRE(ptest::write_bytes(site.generation_file("2"), "no generation"));
  check_refused(site.ask({"verify"}), 5, "INTEGRITY_FAILURE");
}
