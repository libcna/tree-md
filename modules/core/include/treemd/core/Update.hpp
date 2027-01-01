#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

/// Looks for a newer version among the releases of Tree MD on GitHub. Only a public page is read; nothing about the user,
/// the computer or the notes is sent.
namespace treemd::core::update
{
    inline constexpr const char* LATEST = "https://api.github.com/repos/libcna/tree-md/releases/latest";
    inline constexpr const char* PAGES = "https://github.com/robertvokac/tree-md/";

    struct Release
    {
        std::string version; ///< without the v
        std::string page;    ///< where it can be downloaded
        std::string notes;   ///< markdown
    };
    struct Answer
    {
        std::optional<Release> release;
        std::string error; ///< what went wrong, if there is no release
    };

    /// Whether the first version is later than the second one: 0.10.0 than 0.9.1. Texts that are no versions never are.
    [[nodiscard]] bool isNewer(std::string_view version, std::string_view than);
    /// Reads the answer of the server.
    [[nodiscard]] Answer read(long status, const std::string& body);

    /// One question to the server. When it is destroyed, done is not called any more.
    class Check
    {
    public:
        virtual ~Check() = default;
    };
    /// Asks in a thread. @p post runs a function in the thread of the window; there @p done gets the answer.
    [[nodiscard]] std::unique_ptr<Check> start(const std::string& address, std::function<void(std::function<void()>)> post, std::function<void(const Answer&)> done);
}
