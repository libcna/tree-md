#pragma once

#include "ui/Ui.hpp"

namespace treemd::ui
{
    using WantedPtr = std::shared_ptr<WantedNote>;

    /// The names of notes that are still to be made in the tree that is shown. While the user types a name, it tells which
    /// notes and which wanted ones are called so already.
    class WantedPanel : public VBox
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
        [[nodiscard]] std::shared_ptr<ContextMenu> menu();
        Host& host_;
        std::function<Id()> treeShown_;
        std::shared_ptr<TextField> field_;
        std::shared_ptr<Label> state_, heading_;
        std::shared_ptr<VBox> hints_;
        std::shared_ptr<MenuButton> order_;
        std::shared_ptr<ListView<WantedPtr>> list_;
        std::shared_ptr<Button> create_, remove_;
    };
}
