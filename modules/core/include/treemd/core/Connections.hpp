#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "treemd/core/Store.hpp"

/// Finds what notes have to do with each other although no link says so. Everything comes from the vault and its index of the
/// search; nothing is stored and nothing is sent anywhere. Only notes of the same tree are looked at, and the texts of encrypted
/// notes are not.
namespace treemd::core
{
    /// A name of a note, its title or an alias, that stands in a text as mere words.
    struct Mention
    {
        NoteInfo note;             ///< the other one: that is called so, or whose text mentions the one that was asked about
        std::string phrase;        ///< as the text has it
        std::string before, after; ///< a little of what stands around it in the same line
        bool canLink = true;       ///< false if the text belongs to a protected note
    };
    struct Mentions
    {
        std::vector<Mention> here;      ///< names of other notes in the text of the note, in the order of the text
        std::vector<Mention> elsewhere; ///< the names of the note in the texts of others, by their titles
        bool moreHere = false, moreElsewhere = false; ///< there may be more, that were not looked for
        std::vector<std::string> tooCommon; ///< names of the note that are ordinary words, so nobody was asked about them
    };
    /// Every other note once, with the first place, and none that has a link already. Names are compared without regard to case and
    /// diacritics, "copy-and-swap" being the same as "copy and swap", but only as they are, not in other forms of the word. A word
    /// with capitals inside, such as "RAII", must have them. Other single words do not count if many notes have them. What stands
    /// in code, in links and in addresses is left out, and so is a part of a longer name: "vector" in "std::vector".
    [[nodiscard]] Mentions unlinkedMentions(Store& store, Id noteId, std::size_t most = 20);

    /// Makes a link of the first mention of a note in the text of another one; the words that are read stay the same. The state before
    /// is kept in the history. Returns the words, or nothing if the text does not mention the note any more. Throws ModelError if
    /// the text cannot be changed.
    std::optional<std::string> linkMention(Store& store, Id source, Id target);

    struct SimilarNote
    {
        NoteInfo note;
        std::vector<std::string> words; ///< that both have, the most telling ones first
        std::vector<std::string> tags;  ///< that both have
    };
    /// Notes that share seldom words or tags with this one, the most similar first, without those that a link connects with it.
    [[nodiscard]] std::vector<SimilarNote> similarNotes(Store& store, Id noteId, std::size_t most = 8);
}
