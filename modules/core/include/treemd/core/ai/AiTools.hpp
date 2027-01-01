#pragma once

#include <map>
#include <set>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "treemd/core/ai/AiTalk.hpp"

/// What the conversation with Claude and the proposals have in common. Only AiTalk.cpp, AiProposals.cpp and AiTools.cpp use it.
namespace treemd::core::ai::tools
{
    using json = nlohmann::ordered_json; // the same bytes each time, so that what was sent before is read from the cache

    /// The most parts that a note is split into: to take it back is one request for each new note and one for the note itself, done together.
    inline constexpr std::size_t MOST_PARTS = api::MOST_TOGETHER - 1;

    /// What Claude, or the user, is told when something cannot be done.
    struct Problem : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    /// @name Requests to the internal API; they throw a Problem if one is refused
    /// @{
    struct Seen
    {
        json note;
        std::string revision;
    };
    [[nodiscard]] json bodyOf(const api::Response& response);
    [[nodiscard]] json get(const Ask& ask, const std::string& path, std::map<std::string, std::string> query = {});
    [[nodiscard]] Seen getNote(const Ask& ask, const std::string& id);
    /// Sends a change; the answer and the revision after it.
    Seen change(const Ask& ask, const std::string& method, const std::string& path, const json& body, const std::string& revision = {});
    /// @}

    /// What Claude may see: all trees or one.
    struct Sight
    {
        Ask ask;
        std::string tree; ///< the identifier of the only one; empty for all
        [[nodiscard]] bool has(const json& note) const { return tree.empty() || note.at("tree") == tree; }
        [[nodiscard]] Seen see(const std::string& id) const;
        /// A tree by its identifier.
        [[nodiscard]] json seeTree(const std::string& id) const;
        /// The parameters of a request, with the tree if there is only one.
        [[nodiscard]] std::map<std::string, std::string> only(std::map<std::string, std::string> query = {}) const;
    };
    /// What Claude has seen of a text. Numbers of lines mean something for exactly this text only.
    struct Read
    {
        std::string text; ///< its fingerprint
        std::set<std::size_t> lines;
    };
    using Reads = std::map<std::string, Read>; ///< by the note

    /// Makes a proposal of what Claude has given to a tool. @p read is what it has read of the notes, @p known the same when it
    /// began its present answer. Throws a Problem if it cannot be.
    [[nodiscard]] Proposal propose(const std::string& tool, const json& input, const Sight& sight, const Reads& read, const Reads& known);

    /// @name Notes
    /// @{
    [[nodiscard]] std::string textOf(const json& value, const char* key);
    [[nodiscard]] std::string contentOf(const json& note);
    void requireChangeable(const json& note);
    [[nodiscard]] std::string parentOf(const json& note);
    /// All notes that are below one, at any depth.
    [[nodiscard]] std::vector<json> notesBelow(const Ask& ask, const json& note);
    /// Which one it is among those beside it, from 0.
    [[nodiscard]] std::size_t positionOf(const Ask& ask, const json& note);
    using Pairs = std::vector<std::pair<std::string, std::string>>;
    [[nodiscard]] Pairs propertiesOf(const json& note);
    [[nodiscard]] json objectOf(const Pairs& properties);
    /// The properties of a note with those that are set and without those that are removed.
    [[nodiscard]] Pairs changed(Pairs present, const Proposal& proposal);
    /// @}

    /// @name What Claude gives to a tool
    /// @{
    [[nodiscard]] std::string text(const json& input, const char* key);
    [[nodiscard]] std::string textOr(const json& input, const char* key);
    [[nodiscard]] bool isThere(const json& input, const char* key);
    [[nodiscard]] std::size_t numberOf(const json& input, const char* key, std::int64_t least = 1);
    [[nodiscard]] std::vector<std::string> texts(const json& input, const char* key);
    [[nodiscard]] const json& list(const json& input, const char* key);
    /// @}

    /// @name Texts
    /// @{
    [[nodiscard]] std::string dump(const json& value);
    [[nodiscard]] std::string quotedList(const std::vector<std::string>& names);
    [[nodiscard]] std::string shortened(const std::string& text);
    [[nodiscard]] std::vector<std::string> linesOf(const std::string& text);
    /// The addresses of the pictures of a text that are not in the vault.
    [[nodiscard]] std::set<std::string> outerPictures(const std::string& markdown);
    /// A new text must not load anything from the web that the one before did not.
    void requireNoNewPictures(const std::string& before, const std::string& after);
    /// The text with the passages replaced, @p afterOf telling by what. They must not overlap.
    [[nodiscard]] std::string replaced(const std::string& content, const std::vector<Proposal::Passage>& passages, const std::function<std::string(std::size_t)>& afterOf);
    /// A passage that becomes a note: without a heading that says the same as the title, and without empty lines around.
    [[nodiscard]] std::string asNote(const std::string& passage, const std::string& title);
    /// The empty lines at the end of a passage stay where it was.
    [[nodiscard]] std::string linkLine(const std::string& passage, const std::string& link);
    /// @}
}
