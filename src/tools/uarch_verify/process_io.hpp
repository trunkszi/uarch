#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace uarch::verify {
struct Command {
  bool ok{false};
  std::string output{};
};
std::string temporary_pattern(std::string_view);
std::string read(const std::filesystem::path&);
std::string shell_quote(std::string_view);
Command command(const std::vector<std::string>&, std::string_view input = {});
}  // namespace uarch::verify
