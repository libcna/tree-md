#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "core/Api.hpp"

/// Requests written as a text, in the format of the ".http" files that many editors know:
///
///     ### tree
///     POST /trees
///     {"name": "Recipes"}
///
///     ### soup
///     POST /trees/{{tree.id}}/notes
///     {"title": "Soup"}
///
/// "###" begins a request and may give it a name, by which later ones use its answer.
namespace treemd::api
{
    struct Step
    {
        std::string name; ///< may be empty
        Request request;
    };
    /// Throws std::runtime_error with the number of the line that cannot be understood.
    [[nodiscard]] std::vector<Step> readRequests(const std::string& text);
    /// A request in this format, without the "###".
    [[nodiscard]] std::string written(const Request& request);
    /// The path and the query of "/notes?find=a%20b", which may also be a whole address of the server.
    void setAddress(Request& request, const std::string& address);
    /// The other way round.
    [[nodiscard]] std::string addressOf(const Request& request);

    struct Outcome
    {
        Request request; ///< as it was asked, with the answers of others in it
        Response response;
    };
    /// Does them one after the other and stops behind the first that fails. What was done before it stays.
    [[nodiscard]] std::vector<Outcome> run(const std::vector<Step>& steps, const std::function<Response(const Request&)>& answer);

    /// An answer for people: its status, what else is known of it, and its JSON on many lines.
    [[nodiscard]] std::string described(const Response& response);
}
