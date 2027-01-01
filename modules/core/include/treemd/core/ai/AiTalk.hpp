#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "treemd/core/ai/Ai.hpp"
#include "treemd/core/Api.hpp"

/// A conversation with Claude about the notes. Claude does not get them all: it is given tools with which it searches and
/// reads, and each use of one is a request to the internal API that can only read. So the text of an encrypted note never
/// goes out. Claude can also propose changes; nothing happens before the user agrees to one.
namespace treemd::core::ai
{
    /// Does a request to the internal API.
    using Ask = std::function<api::Response(const api::Request&)>;

    /// A change that Claude proposes. It is described by what it does, so that it still can be made after another change of
    /// the same note; if what it is about is not there any more, it is refused.
    struct Proposal
    {
        enum class Kind
        {
            Tags,       ///< adds and removes tags
            Title,      ///< another title
            Text,       ///< replaces passages of the text
            Split,      ///< moves passages into notes of their own below the note, with links in their places
            NewNote,
            Properties, ///< sets and removes properties
            Move,       ///< puts the note, with all that is below it, somewhere else
            Trash,      ///< puts it, with all that is below it, into the trash
            Merge,      ///< puts the texts of other notes into the note, and those notes into the trash
            Task,       ///< makes a task, changes one or ticks one off
            Reminder,
            NewTree,
            TreeName,
            TagName,    ///< another name for a tag, in all notes that have it
            Aliases     ///< removes aliases
        };
        enum class State
        {
            Open,
            Applied,
            Refused,
            TakenBack
        };
        struct Passage
        {
            std::string before; ///< stands in the text exactly once
            std::string after;  ///< Text: what takes its place; Split: the content of the new note
            std::string title;  ///< Split: of the new note
        };
        Kind kind = Kind::Tags;
        State state = State::Open;
        std::string note, noteTitle; ///< the identifier of the note that is changed, or below which the new one is; empty for a root
        std::string tree;            ///< in which a note is made, or to which one is moved, or that is changed itself
        std::string parent;          ///< Move: below which note; empty for the top of the tree
        std::optional<std::size_t> position; ///< Move: which one it is to be there, from 0; else the last
        std::string reason;          ///< why, in the words of Claude
        std::string remark;          ///< what the user should know besides, as that others link to the note
        std::string words;           ///< the summary, for the kinds that are described when they are made
        std::vector<std::string> add, remove;
        std::string title;           ///< the new one; Move: the name of the place; TreeName, NewTree and TagName: the new name
        std::string content;         ///< NewNote, Merge: the text; Trash: the one that is thrown away
        std::vector<Passage> passages;
        std::vector<std::pair<std::string, std::string>> properties; ///< to be set
        std::size_t below = 0;       ///< Trash: how many notes go with it
        std::string former;          ///< TreeName and TagName: the name of before
        std::string task;            ///< the identifier of the one that is changed; empty for a new one
        std::string body;            ///< Task, Reminder: what is sent, as JSON; empty to tick a task off
        struct Version
        {
            std::string note, revision;
        };
        std::vector<Version> merged; ///< Merge: the note itself and the others, with the fingerprints of their texts
        std::set<std::string> scope; ///< Move, Trash, Merge, TagName: what else is concerned, such as the notes below; the user agrees to no more than this, and no more is taken back

        /// "Add the tags 'garden' and 'food'": what it does, in a line.
        [[nodiscard]] std::string summary() const;
        /// Whether there is a text to be looked at; see textsOf().
        [[nodiscard]] bool hasText() const { return kind == Kind::Text || kind == Kind::Split || kind == Kind::NewNote || kind == Kind::Trash || kind == Kind::Merge; }

        /// @name What was there before, to take the change back
        /// @{
        std::string revision, formerTitle, formerContent;
        std::vector<std::string> formerTags, formerAliases;
        std::vector<std::pair<std::string, std::string>> formerProperties;
        std::string formerTree, formerParent;
        std::size_t formerPosition = 0;
        std::vector<Version> made;
        std::vector<api::Request> undo; ///< Merge, TagName: done together
        std::string mark;               ///< Task, Reminder: how it was after the change
        /// @}
    };
    /// The text of the note as it would be with the change, for a preview: before and after. Nothing if it cannot be made any
    /// more; @p problem says why. Tags and titles are not a part of it.
    [[nodiscard]] std::optional<std::pair<std::string, std::string>> textsOf(const Proposal& proposal, const Ask& ask, std::string& problem);
    /// Makes the change as a whole or not at all. Empty, or why it was not possible. @p ask must be allowed to write.
    [[nodiscard]] std::string apply(Proposal& proposal, const Ask& ask);
    /// Brings back what was there before as a whole or not at all, if nothing of it has been changed since. New notes go into the
    /// trash, unless the user has made something of them: attached files, put notes below, moved them.
    [[nodiscard]] std::string takeBack(Proposal& proposal, const Ask& ask);

    /// Pages of a PDF that the user gives to Claude: only these leave the computer.
    struct Pages
    {
        std::string name;               ///< of the file
        std::vector<std::size_t> pages; ///< which ones, from 1
        std::size_t of = 0;             ///< how many the file has
        std::string data;               ///< a PDF of these pages

        [[nodiscard]] std::string text() const; ///< "book.pdf, pages 5-12 of 312"
        /// The most for a conversation. The API takes no more pages if a model has a window of less than a million tokens, and all that was sent goes with each request.
        static constexpr std::size_t MOST_PAGES = 100, MOST_BYTES = 45 * 1024 * 1024;
        /// Why these cannot go together into a conversation that has @p pages and @p bytes already; empty if they can.
        [[nodiscard]] static std::string problem(std::size_t pages, std::size_t bytes);
    };

    class Talk
    {
    public:
        struct Entry
        {
            bool isQuestion = false;
            std::string text; ///< markdown; links to notes are [[identifier|title]]
        };

        /// @p ask is only used for reading. With @p tree, the identifier of a tree, Claude sees no other one.
        Talk(Ask ask, std::string tree);

        /// Asks something, @p about being the note that the user looks at, if it is to be told.
        /// Throws std::runtime_error, and leaves all as it was, if there are too many @p documents.
        void question(const std::string& text, const std::string& about = {}, const std::vector<Pages>& documents = {});
        /// After an error: tries the last question once more. False if there is nothing to try.
        [[nodiscard]] bool again();
        /// What has to be sent now. The key and the model are to be filled in.
        [[nodiscard]] Request request() const;
        /// The same for Claude Code, which keeps to one question and gets what was said before as text. It uses the tools by use().
        [[nodiscard]] Request agentRequest();
        [[nodiscard]] ToolAnswer use(int turn, const std::string& tool, const std::string& input);
        /// Takes an answer. True if Claude wants to see something, or was given it: then request() has to be sent again.
        [[nodiscard]] bool take(const Result& result);

        /// The user does not want to wait for the answer any more. The next question goes on from here.
        void stop() { error_ = "Stopped."; }

        /// The questions and the answers.
        [[nodiscard]] const std::vector<Entry>& entries() const { return entries_; }
        /// What Claude has looked at for the last question: "Searched for 'soup'", "Read 'Garden'".
        [[nodiscard]] const std::vector<std::string>& steps() const { return steps_; }
        /// Why there is no answer to the last question; empty if there is one or if the work goes on.
        [[nodiscard]] const std::string& error() const { return error_; }
        [[nodiscard]] const Usage& usage() const { return usage_; } ///< of the whole conversation
        [[nodiscard]] std::vector<Proposal>& proposals() { return proposals_; }
        [[nodiscard]] const std::string& tree() const { return tree_; }
        /// How much of PDFs was added until now.
        [[nodiscard]] std::size_t pages() const { return pages_; }
        [[nodiscard]] std::size_t pageBytes() const { return pageBytes_; }

        static constexpr int MOST_STEPS = 40; ///< requests for one question

    private:
        struct Conversation;
        [[nodiscard]] std::string resultOf(const std::string& tool, const std::string& input); ///< throws what Claude has to be told
        [[nodiscard]] std::string readNote(const std::string& id, std::size_t first, std::size_t mostBytes);
        /// What the user has decided about the proposals since Claude was told the last time.
        [[nodiscard]] std::string decisions();
        Ask ask_;
        std::string tree_;
        std::vector<Entry> entries_;
        std::vector<std::string> steps_;
        std::string error_, tools_, system_;
        Usage usage_;
        std::vector<Proposal> proposals_;
        std::vector<Proposal::State> told_; ///< the states of the proposals that Claude knows of
        std::shared_ptr<Conversation> conversation_;
        int requests_ = 0, marks_ = 0;
        std::size_t pages_ = 0, pageBytes_ = 0;
    };

    /// An answer whose pictures on the web are links: a text in a note could have Claude write an address that tells something
    /// to somebody as soon as the picture is loaded.
    [[nodiscard]] std::string withoutWebPictures(const std::string& markdown);
}
