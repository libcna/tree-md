#pragma once

#include <atomic>
#include <map>
#include <string>
#include <vector>

#include "core/Sources.hpp"

/// Brings the cards of Memory Galaxy, a program that is given up, into a vault. It is only for this one time: when the cards
/// are here, these two files, ui/MemoryGalaxyDialog.cpp, the item of the menu and the tests are to be removed.
namespace treemd::galaxy
{
    struct Server
    {
        std::string address = "http://127.0.0.1", port = "8000", token;
        /// "http://127.0.0.1:8000"; throws std::runtime_error if the address or the port cannot be one.
        [[nodiscard]] std::string url() const;
    };
    struct Space
    {
        std::string id, name;
    };
    struct Card
    {
        /// From which source it has something, by the identifier there.
        struct Place
        {
            std::string source, page, chapter;
        };
        std::string id; ///< "20261221130729"
        std::string title, content, disambiguation;
        std::vector<std::string> tags, aliases;
        std::vector<Place> places;
        std::int64_t createdAt = 0, updatedAt = 0; ///< milliseconds; 0 if not known
    };
    struct Cards
    {
        std::vector<Card> cards;               ///< without those that were deleted there
        std::map<std::string, Source> sources; ///< by their identifiers there
    };

    /// These wait for the answers and throw std::runtime_error if there is none that can be used.
    [[nodiscard]] std::vector<Space> spaces(const Server& server, const std::atomic<bool>& cancelled);
    [[nodiscard]] Cards cards(const Server& server, const std::string& space, const std::atomic<bool>& cancelled);
    /// The cards of a space in an export of Memory Galaxy in JSON.
    [[nodiscard]] Cards cardsIn(const std::string& json, const std::string& space);

    /// The property of a note that has the identifier of its card, by which a card is known that is here already.
    inline constexpr const char* ID_PROPERTY = "memory-galaxy-id";

    /// The note that a card comes below: "cIMPORTMG" for "cache locality", and "vIMPORTMG" for "std::vector".
    [[nodiscard]] std::string groupOf(const std::string& title);
    /// What a link to a card becomes a link to.
    struct Target
    {
        std::string title, uuid;
        bool isUnique = true; ///< nothing else has this name; if not, the link needs the UUID
    };
    /// A text with the names of cards in its links: "[[std::list]]" for "[[std::list 20261221130729]]" and "[[constructor]]
    /// (constructors)" for "[[constructors 20261221135148]]". A link to a card that is not among @p targets keeps its identifier behind it.
    [[nodiscard]] std::string withNames(const std::string& content, const std::map<std::string, Target>& targets);

    struct Outcome
    {
        int made = 0;                   ///< notes for cards; without groups
        int groups = 0;                 ///< notes that were made for the first signs
        int there = 0;                  ///< cards that a note was made for before
        std::vector<std::string> twice; ///< names of cards that other notes had already, as a title or an alias
    };
    /// What bring() would do.
    [[nodiscard]] Outcome look(Store& store, const Cards& cards);
    /// Makes a note for each card, all or none. Throws ModelError if nothing can be put below this note.
    Outcome bring(Store& store, Id below, const Cards& cards);
}
