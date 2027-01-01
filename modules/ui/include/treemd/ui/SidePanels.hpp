#pragma once

#include "treemd/core/Store.hpp"
#include "treemd/ui/Widgets.hpp"

class QLineEdit;

namespace treemd::ui
{
    using core::NoteInfo;
    using core::SearchHit;
    using core::SavedSearch;
    
    /// A list of notes. A click or Enter opens a note, Ctrl or the middle button in a tab of its own.
    class NoteList : public RowList
    {
    public:
        NoteList(Host& host, const std::string& placeholder);
        void show(const std::vector<NoteInfo>& notes);
        void show(const std::vector<SearchHit>& hits);
        /// Opens the selected note, if there is one.
        bool openSelected(bool newTab);

    protected:
        void keyPressEvent(QKeyEvent* event) override;
        void mouseReleaseEvent(QMouseEvent* event) override;

    private:
        void addNote(const NoteInfo& note, const std::string& snippet);
        Host& host_;
    };

    /// Full-text search: the results follow the typing. Without a query it shows the searches that the user has kept.
    class SearchPanel : public QFrame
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
        QPushButton* keep_ = nullptr;
        QFrame* saved_ = nullptr;
        QLineEdit* field_ = nullptr;
        QLabel* count_ = nullptr;
        NoteList* results_ = nullptr;
        QTimer timer_;
    };

    /// The notes with a star, in the order in which they got it.
    class FavoritesPanel : public QFrame
    {
    public:
        explicit FavoritesPanel(Host& host);
        void refresh();

    private:
        Host& host_;
        NoteList* list_ = nullptr;
    };

    /// All tags with the number of their notes; a click shows the notes of a tag below.
    class TagsPanel : public QFrame
    {
    public:
        explicit TagsPanel(Host& host);
        void refresh();

    private:
        void showTag(const std::string& name);
        Host& host_;
        std::string shown_;
        FlowLayout* tags_ = nullptr;
        QLabel* heading_ = nullptr;
        NoteList* notes_ = nullptr;
    };
}
