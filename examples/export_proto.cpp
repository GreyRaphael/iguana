#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "iguana/pb.hpp"
#include "protocols.h"

int main() {
  const auto output_path =
      std::filesystem::path(__FILE__).parent_path() / "protocols.proto";
  const std::string proto =
      iguana::pb::to_proto<protocols::RequestMessage,
                           protocols::ResponseMessage>({.package = "protocols"});

  std::ofstream out(output_path, std::ios::binary | std::ios::trunc);
  if (!out || !(out << proto)) {
    std::cerr << "Failed to write: " << output_path.string() << '\n';
    return 1;
  }

  std::cout << "Generated " << output_path.string() << " (" << proto.size()
            << " bytes)\n";
  return 0;
}
