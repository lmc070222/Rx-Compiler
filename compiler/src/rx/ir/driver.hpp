#pragma once 
#include <string>
namespace rx::ir {
struct DriverOptions{
  std::string outputPath ;
  bool keepIR = false ;
  std::string clang ;
};
bool emitAssembly(const std::string& ir, const DriverOptions& options,
                  std::string& error);

}