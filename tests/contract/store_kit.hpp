// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 Summon Software Labs.
//
// What the store suites share: small stores in a folder of their own, and records written by hand
// that agree with themselves in everything but the one thing a case is about.

#ifndef POWER_TOPOLOGY_TESTS_CONTRACT_STORE_KIT_HPP
#define POWER_TOPOLOGY_TESTS_CONTRACT_STORE_KIT_HPP

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "contract/scratch.hpp"
#include "dccp/power_topology/digest.hpp"
#include "store_support.hpp"
#include "test_framework.hpp"
#include "test_support.hpp"

namespace ptest {

[[nodiscard]] inline StoreOptions options_for(const std::string& root, std::size_t retained = 8) {
  StoreOptions options;
  options.root = root;
  options.mode = StoreMode::ReadWrite;
  options.create_if_missing = true;
  options.retained_generations = retained;
  options.durable_flush = false;
  return options;
}

[[nodiscard]] inline Result<Store> new_store(const std::string& root, std::size_t retained = 8) {
  return Store::create(options_for(root, retained), *StoreId::parse("test-store-1"),
                       *ExternalRef::create(ExternalRefKind::Facility, "dc-1", ExternalGeneration(1)));
}

[[nodiscard]] inline Result<Store> reopen(const std::string& root, std::size_t retained = 8) {
  return Store::open(options_for(root, retained));
}

/// Publishes content number `number` under this mutation.
[[nodiscard]] inline Result<dccp::power_topology::PublicationReceipt> publish_number(
    Store& store, const std::string& mutation, int number, unsigned attempt = 1) {
  return publish_document(store, mutation, reference_document_with_note("content " + std::to_string(number)),
                          attempt);
}

/// A closed store with these many generations: mutation "m-<n>" published content n.
inline void make_store(const std::string& root, int generations, std::size_t retained = 8) {
  auto store = new_store(root, retained);
  PT_REQUIRE_OK(store);
  for (int number = 1; number <= generations; ++number) {
    PT_REQUIRE_OK(publish_number(store.value(), "m-" + std::to_string(number), number));
  }
  PT_REQUIRE(store.value().close().has_value());
}

/// The path of the file of this generation.
[[nodiscard]] inline std::string generation_file(const Scratch& scratch, const std::string& store, int number) {
  std::string wanted = std::to_string(number);
  wanted = "g" + std::string(16 - wanted.size(), '0') + wanted + "-";
  for (const std::string& name : scratch.names(store + "/generations")) {
    if (name.rfind(wanted, 0) == 0) {
      return scratch.file(store) + "/generations/" + name;
    }
  }
  return std::string();
}

/// Replaces one line of a record and writes its checksum again.
[[nodiscard]] inline std::string with_line(const std::string& record, const std::string& key,
                                           const std::string& value) {
  const std::size_t start = record.find("\n" + key + " ") + 1;
  std::string changed = record.substr(0, start) + key + " " + value + record.substr(record.find('\n', start));
  changed.resize(changed.rfind("checksum "));
  return changed + "checksum " + dccp::power_topology::digest_bytes(changed).to_hex() + "\n";
}

#if defined(_WIN32)
/// Opens a file as another program may: with share 0 nobody else gets at it meanwhile, with
/// FILE_SHARE_READ others can read it but neither replace nor remove it.
class Held {
 public:
  Held(const std::string& path, DWORD share)
      : handle_(CreateFileW(from_utf8(path).c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL, nullptr)) {
    PT_REQUIRE(handle_ != INVALID_HANDLE_VALUE);
  }
  ~Held() { release(); }
  Held(const Held&) = delete;
  Held& operator=(const Held&) = delete;
  void release() {
    if (handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
      handle_ = INVALID_HANDLE_VALUE;
    }
  }

 private:
  HANDLE handle_;
};
#endif

/// Makes `link` lead to the directory `target`. False when this host makes no such links.
[[nodiscard]] inline bool link_directory(const std::string& link, const std::string& target) {
#if defined(_WIN32)
  // SYMBOLIC_LINK_FLAG_DIRECTORY and SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
  if (CreateSymbolicLinkW(from_utf8(link).c_str(), from_utf8(target).c_str(), 0x3) != 0) {
    return true;
  }
  const std::wstring command =
      L"cmd /c mklink /J \"" + from_utf8(link).wstring() + L"\" \"" + from_utf8(target).wstring() + L"\" > nul 2>&1";
  return _wsystem(command.c_str()) == 0;
#else
  std::error_code error;
  std::filesystem::create_directory_symlink(from_utf8(target), from_utf8(link), error);
  return !error;
#endif
}

}  // namespace ptest

#endif  // POWER_TOPOLOGY_TESTS_CONTRACT_STORE_KIT_HPP
