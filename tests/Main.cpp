#include <gtest/gtest.h>

#include <cstdlib>
#include <iostream>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "treemd/core/ai/AiAgent.hpp"

int fakeClaude(int argc, char** argv, const std::string& scene); // AiAgentTests.cpp

/// The tests start this program again: as Claude Code, which must not be used by a test, and as the Tree MD that Claude Code
/// starts for its tools.
int main(int argc, char** argv)
{
#ifdef _WIN32
    const auto binary = [] {
        _setmode(_fileno(stdin), _O_BINARY);
        _setmode(_fileno(stdout), _O_BINARY);
    };
#else
    const auto binary = [] {};
#endif
    if (argc == 3 && std::string(argv[1]) == treemd::core::ai::TOOLS_OPTION)
    {
        binary();
        treemd::core::ai::serveTools(argv[2], std::cin, std::cout);
        return 0;
    }
    if (const char* scene = std::getenv("TREEMD_FAKE_CLAUDE"); scene != nullptr && *scene != 0)
    {
        binary();
        return fakeClaude(argc, argv, scene);
    }
    // Without a scene it must not run all tests, one of which would start it again.
    if (argc > 1 && std::string(argv[1]) == "-p")
        return 1;
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
