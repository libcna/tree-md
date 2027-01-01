#pragma once

#include "treemd/ui/Widgets.hpp"

class QLineEdit;

namespace treemd::ui
{
    /// The names of notes that are still to be made in the tree that is shown. While the user types a name, it tells which
    /// notes and which wanted ones are called so already.
    class WantedPanel : public QFrame
    {
    public:
        /// @p treeShown tells which tree the user looks at.
        WantedPanel(Host& host, std::function<Id()> treeShown);
        void refresh();
        void focusField();

    private:
        void add();
        void showHints(const std::string& typed);
        enum class Order
        {
            ByName,
            NewestFirst,
            OldestFirst
        };
        /// The order is kept in the vault.
        [[nodiscard]] Order order() const;
        [[nodiscard]] std::optional<Id> selected() const;
        void showMenu(QPoint screen);
        void mark();
        Host& host_;
        std::function<Id()> treeShown_;
        QLineEdit* field_ = nullptr;
        QLabel* heading_ = nullptr;
        QFrame* hints_ = nullptr;
        MenuButton* order_ = nullptr;
        RowList* list_ = nullptr;
        QPushButton *create_ = nullptr, *remove_ = nullptr;
    };
}
