#include <fstream>
#include <iostream>

#include "verify.hpp"

int main(int argc, char** argv) {
  using namespace uarch;
  if (argc < 3) return 2;
  auto ctx = verify::default_context();
  ctx.objects.assign(argv + 2, argv + argc);
  if (std::string_view(argv[1]) == "aapcs") {
    auto result = verify::abi_gate(ctx);
    std::cout << result.detail;
    return result.status != verify::Status::Pass;
  }
  auto assembly = verify::asm_gate(ctx);
  if (assembly.status != verify::Status::Pass) {
    std::cerr << assembly.detail;
    return 1;
  }
  auto sizes = verify::size_gate(ctx);
  if (sizes.status != verify::Status::Pass) {
    std::cerr << sizes.detail;
    return 1;
  }
  std::ofstream("footprint.txt") << sizes.detail;
  std::string ir;
  for (auto& path : ctx.objects) {
    auto obj = verify::inspect_object(ctx, path);
    if (!obj.ok) return 1;
    for (auto& g : probes::gates) {
      if (g.abi != probes::AbiRule::Registers && g.abi != probes::AbiRule::GprCallback) continue;
      auto it = obj.functions.find(std::string(g.symbol));
      if (it != obj.functions.end() &&
          (verify::stack_parameter(it->second) || (!g.pointer_args && verify::indirect_parameter(it->second)))) {
        std::cerr << "Indirect or stack parameter: " << g.symbol;
        return 1;
      }
    }
    if (std::string_view(argv[1]) == "ir") {
      std::ifstream file(path + ".ll");
      if (!file) return 2;
      ir.append(std::istreambuf_iterator<char>(file), {});
    }
  }
  if (std::string_view(argv[1]) == "ir") {
    for (auto& g : probes::gates) {
      if (g.abi != probes::AbiRule::None && !verify::check_signature(verify::ir_signature(ir, g.symbol), g.abi)) {
        std::cerr << "Signature mismatch: " << g.symbol;
        return 1;
      }
    }
  }
  std::cout << probes::gates.size() << '\n';
}
