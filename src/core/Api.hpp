#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/Vault.hpp"

/// The notes for other programs, as requests and answers in JSON. Nothing here knows of a network or of the window.
/// docs/rest-api.md describes the requests.
namespace treemd::api
{
    enum class Access
    {
        Read,
        Write ///< and read
    };

    inline constexpr const char* ROOT = "/api/v1"; ///< all addresses begin so
    inline constexpr std::size_t MOST_JSON = 16 * 1024 * 1024, MOST_FILE = 64 * 1024 * 1024; ///< bytes of a request

    struct Request
    {
        std::string method = "GET";
        std::string path; ///< behind ROOT
        std::map<std::string, std::string> query;
        std::string body;
        std::string ifMatch; ///< the revision that the program has seen; "*" for any
    };
    struct Response
    {
        int status = 200;
        std::string body;     ///< JSON; empty if there is none, or a file instead
        std::string revision; ///< of the note, if the answer is one
        std::string location; ///< of what was made
        std::string allow;    ///< the methods that there are, if it was another one
        std::filesystem::path file;
        std::string fileName;
        bool changed = false; ///< something in the vault is different now
    };

    /// Whether a request wants to change something. @p path is that behind ROOT.
    [[nodiscard]] bool isChange(std::string_view method, std::string_view path);
    [[nodiscard]] Response failure(int status, const std::string& code, const std::string& message);

    /// Does what is asked. No note, tree or file is ever removed for good, no protected note is changed, and the text of an
    /// encrypted note is not given away, also while it is unlocked. Throws nothing.
    [[nodiscard]] Response answer(Vault& vault, const Request& request, Access access);
}
