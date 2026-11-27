#include "process_io.hpp"

#include <sys/wait.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <iterator>
#include <uarch_verify_config.hpp>

namespace uarch::verify {
std::string temporary_pattern(std::string_view name) {
  const auto* configured = std::getenv("TMPDIR");
  const auto base =
      configured && *configured ? std::filesystem::path(configured) : std::filesystem::path(config::root) / "build/tmp";
  std::error_code error;
  std::filesystem::create_directories(base, error);
  if (error) return {};
  return (base / (std::string(name) + "-XXXXXX")).string();
}
std::string read(const std::filesystem::path& path) {
  std::ifstream stream(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(stream), {}};
}
std::string shell_quote(std::string_view text) {
  std::string out = "'";
  for (char c : text) out += c == '\'' ? "'\\''" : std::string(1, c);
  return out + "'";
}
Command command(const std::vector<std::string>& args, std::string_view input) {
  if (args.empty()) return {false, "empty command"};
  std::string pattern = temporary_pattern("uarch-verify");
  auto* made = ::mkdtemp(pattern.data());
  if (!made) return {false, "cannot create temporary command directory"};
  const std::filesystem::path dir(made);
  const auto in = dir / "input", out = dir / "output";
  {
    std::ofstream file(in);
    file << input;
    if (!file) {
      std::error_code ec;
      std::filesystem::remove_all(dir, ec);
      return {false, "cannot write command input"};
    }
  }
  std::string cmd;
  for (const auto& arg : args) {
    if (!cmd.empty()) cmd += ' ';
    cmd += shell_quote(arg);
  }
  cmd += " < " + shell_quote(in.string()) + " > " + shell_quote(out.string()) + " 2>&1";
  const int status = std::system(cmd.c_str());
  Command result{status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0, read(out)};
  std::error_code ec;
  std::filesystem::remove_all(dir, ec);
  return result;
}
}  // namespace uarch::verify
