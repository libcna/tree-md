// A page cannot start programs.
#include "core/Process.hpp"

#include <stdexcept>

namespace treemd
{
    struct Process::State
    {
    };
    Process::Process(const std::vector<std::string>&, const std::filesystem::path&, const Quiet*) { throw std::runtime_error("A browser cannot run programs. Tree MD for Linux and Windows can."); }
    Process::~Process() = default;
    std::string Process::read() { return {}; }
    void Process::write(const std::string&) {}
    void Process::closeInput() {}
    void Process::stop() {}
    std::optional<int> Process::exitCode() const { return -1; }
    bool Process::echoes() { return false; }
}
