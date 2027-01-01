#pragma once

#include <optional>
#include <string>
#include <vector>

#include "treemd/core/Store.hpp"

namespace treemd::core
{
    /// Where knowledge comes from: a book, a page of the web. It belongs to the whole vault, and any number of notes refer to it.
    struct Source
    {
        /// What it can be; the first one is that of a new source.
        static constexpr const char* KINDS[] = {"Book", "Article", "Website", "Video", "Paper", "Other"};
        Id id = 0;
        std::string uuid;
        std::string title;
        std::string kind = KINDS[0];
        std::string author, year; ///< as the user writes them; may be empty
        std::string url;          ///< of http or https, or empty
        std::string description;
        std::int64_t createdAt = 0, updatedAt = 0;
        int notes = 0; ///< how many refer to it, without those in the trash

        /// "Bjarne Stroustrup: The C++ Programming Language (2013)"
        [[nodiscard]] std::string text() const;
    };

    /// That a note has something from a source, and from which place in it.
    struct Citation
    {
        Id id = 0;
        std::string uuid;
        Id noteId = 0;
        Source source;             ///< its id is enough for Sources::cite()
        std::string page, chapter; ///< "42", "12–15", "IV"; may be empty
        std::string remark;

        /// "p. 42, chapter 3"; empty for the whole source.
        [[nodiscard]] std::string place() const;
        /// The source with the place: "The Hobbit (1937), p. 42"
        [[nodiscard]] std::string text() const;
    };

    /// The sources of a vault, and which notes refer to them.
    class Sources
    {
    public:
        explicit Sources(Store& store) : store_(store) {}

        /// Stores a new source (id 0) or the changes of one, and gives its id. Throws ModelError without a title, for a kind that
        /// there is not, or for an address that is not one of the web.
        Id save(const Source& source);
        /// Throws ModelError if a note still refers to it, also one in the trash, which could come back.
        void remove(Id id);
        [[nodiscard]] std::optional<Source> source(Id id);
        [[nodiscard]] std::optional<Source> sourceByUuid(const std::string& uuid);
        /// By their titles; with @p text those that have all its words in the title, the author, the year, the address or the
        /// description.
        [[nodiscard]] std::vector<Source> all(const std::string& text = {});

        /// Stores a new reference (id 0) or the changes of one, and gives its id. A note can refer to several places of a source.
        /// Throws ModelError if the note is protected or refers to this place already.
        Id cite(const Citation& citation);
        void removeCitation(Id id);
        [[nodiscard]] std::optional<Citation> citation(Id id);
        [[nodiscard]] std::optional<Citation> citationByUuid(const std::string& uuid);
        /// Those of a note, in the order in which they were added.
        [[nodiscard]] std::vector<Citation> of(Id noteId);
        /// The references to a source, by the titles of the notes. Without those of notes in the trash.
        [[nodiscard]] std::vector<Citation> to(Id sourceId);

    private:
        [[nodiscard]] std::vector<Citation> read(Statement rows) const;
        Store& store_;
    };
}
