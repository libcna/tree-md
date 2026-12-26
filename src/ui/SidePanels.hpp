#pragma once

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// A line of a list of notes: the title, where the note is, and a piece of its text.
    struct NoteRow
    {
        Id id = 0;
        std::string title;
        std::string path;    ///< "Tree / Parent"
        std::string snippet; ///< as SearchHit::snippet; may be empty
    };
    using NoteRowPtr = std::shared_ptr<NoteRow>;
    /// A piece of text as the search gives it, on one line and with what stands between \x01 and \x02 in bold letters.
    [[nodiscard]] std::vector<NodePtr> snippetParts(const std::string& snippet);

    /// A list of notes. A click or Enter opens a note, Ctrl or the middle button in a tab of its own.
    class NoteList : public ListView<NoteRowPtr>
    {
    public:
        explicit NoteList(Host& host);
        void show(const std::vector<NoteInfo>& notes);
        void show(const std::vector<SearchHit>& hits);
        /// Opens the selected note, if there is one.
        bool openSelected(bool newTab);

    private:
        [[nodiscard]] NoteRowPtr row(const NoteInfo& note, const std::string& snippet);
        Host& host_;
    };

    /// Full-text search: the results follow the typing. Without a query it shows the searches that the user has kept.
    class SearchPanel : public VBox
    {
    public:
        explicit SearchPanel(Host& host);
        void setQuery(const std::string& query);
        void focusField();
        /// Lets the user put the search together from conditions; one that is kept already, or the present one.
        void compose(const std::optional<SavedSearch>& kept = std::nullopt);
        /// Searches again, after notes have changed.
        void refresh();

    private:
        void keepSearch();
        void showSaved();
        Host& host_;
        std::shared_ptr<Button> keep_;
        std::shared_ptr<VBox> saved_;
        std::shared_ptr<TextField> field_;
        std::shared_ptr<Label> count_;
        std::shared_ptr<NoteList> results_;
        animation::PauseTransition timer_{util::Duration::millis(140)};
    };

    /// The notes with a star, in the order in which they got it.
    class FavoritesPanel : public VBox
    {
    public:
        explicit FavoritesPanel(Host& host);
        void refresh();

    private:
        Host& host_;
        std::shared_ptr<NoteList> list_;
    };

    /// All tags with the number of their notes; a click shows the notes of a tag below.
    class TagsPanel : public VBox
    {
    public:
        explicit TagsPanel(Host& host);
        void refresh();

    private:
        void showTag(const std::string& name);
        Host& host_;
        std::string shown_;
        std::shared_ptr<FlowPane> tags_;
        std::shared_ptr<Label> heading_;
        std::shared_ptr<NoteList> notes_;
    };
}
