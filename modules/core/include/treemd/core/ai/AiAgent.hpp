#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <iosfwd>
#include <string>

#include "treemd/core/ai/Ai.hpp"

/// Claude Code, the program of Anthropic that the user has installed and signed in to, works on a request in place of the API.
/// So the use counts towards the plan of the user. Tree MD starts the program as it is, once for each request, and has nothing
/// to do with the sign-in.
///
/// The program works in a directory of its own, which goes away with it. It gets none of its usual tools, so it cannot read
/// files or run commands, and none of the settings, rules and servers of the user. For a conversation about the notes it gets
/// the tools of ai::Talk. It asks for them as a server of the Model Context Protocol, for which it starts Tree MD once more
/// with the option --claude-tools; that one puts each call as a file into the directory, where the first Tree MD finds it and
/// puts the answer beside it. There is no port, and no other program can use this way.
namespace treemd::core::ai
{
    inline constexpr const char* AGENT = "claude";
    inline constexpr const char* TOOLS_OPTION = "--claude-tools";

    /// The program as it can be started: @p name, or AGENT without one, if it is a path; else it is looked for in $PATH, and
    /// where it is usually installed, because what the desktop starts often has another $PATH. Empty if it is not there.
    [[nodiscard]] std::string findAgent(const std::string& name);

    /// Runs Request::program and waits. The others as for run().
    [[nodiscard]] Result runAgent(const Request& request, const ToolUse& useTool, const std::function<void(const std::string& text)>& progress, const std::atomic<bool>& cancelled);

    /// What Tree MD does with TOOLS_OPTION: reads requests of the protocol, one in a line, and answers them until the input
    /// ends or the directory is gone.
    void serveTools(const std::filesystem::path& directory, std::istream& in, std::ostream& out);
}
