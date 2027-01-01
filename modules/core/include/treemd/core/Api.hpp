#pragma once

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "treemd/core/Vault.hpp"

/// The internal API: requests and answers in JSON, made like those of REST, for what works with the notes from within Tree MD.
/// A request is a call of answer() and nothing else. There is no server, and nothing here knows of a network or of the window.
/// While a window is open, requests go through ui::MainWindow::request(), which takes care of what is being written there.
/// docs/internal-api.md describes the requests.
namespace treemd::core::api
{
    /// What the one who asks may do. For one that only looks, or proposes changes that the user has to agree to, it is Read.
    enum class Access
    {
        Read,
        Write ///< and read
    };

    inline constexpr std::size_t MOST_JSON = 16 * 1024 * 1024; ///< bytes of a request
    inline constexpr std::size_t MOST_TOGETHER = 1000;         ///< requests in one POST /together

    struct Request
    {
        std::string method = "GET";
        std::string path; ///< "/notes/…"
        std::map<std::string, std::string> query;
        std::string body;
        std::string ifMatch; ///< the revision of the note that was seen; empty or "*" for any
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

    /// Whether a request wants to change something.
    [[nodiscard]] bool isChange(const Request& request);
    /// The requests that a request to /together consists of; of any other one the request itself. Empty if it cannot be read.
    [[nodiscard]] std::vector<Request> partsOf(const Request& request);
    [[nodiscard]] Response failure(int status, const std::string& code, const std::string& message);

    /// Does what is asked. No note, tree or file is ever removed for good, no protected note is changed, and the text of an
    /// encrypted note is not given away, also while it is unlocked. Throws nothing.
    [[nodiscard]] Response answer(Vault& vault, const Request& request, Access access);
}
