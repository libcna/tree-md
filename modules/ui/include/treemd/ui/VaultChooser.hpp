#pragma once

#include "treemd/core/Sync.hpp"
#include "treemd/ui/Widgets.hpp"

namespace treemd::ui
{
    /// The list of the vaults that were open before, with ways to another one and to a new one. It is what the program shows
    /// first, so that no vault is opened, or even upgraded, before the user has said which.
    class VaultChooser : public QWidget
    {
    public:
        struct Actions
        {
            /// The vault that was chosen. A new one is not made yet: its directory does not exist, or is empty.
            std::function<void(const std::filesystem::path&)> open;
            /// Takes a vault from the list; nothing happens to the vault.
            std::function<void(const std::filesystem::path&)> forget;
            /// Keeps how a vault that was just fetched is connected with GitHub. Without it that is not offered.
            std::function<void(const std::filesystem::path&, const core::sync::Account&)> connect = {};
        };
        /// @p known has the one that was open last in front.
        VaultChooser(const std::vector<std::filesystem::path>& known, Actions actions);
        /// Puts the keys into the list.
        void focus();
        [[nodiscard]] QSize sizeHint() const override;

    private:
        struct Entry
        {
            std::filesystem::path directory;
            core::VaultState state;
        };

        [[nodiscard]] Entry* selected();
        void showSelected();
        void say(const std::string& text);
        /// @p upgrade: also if that upgrades the vault.
        void openSelected(bool upgrade);
        void openOther();
        void makeNew();
        void restore();
        void fetch();

        Actions actions_;
        std::vector<Entry> entries_;
        RowList* list_ = nullptr;
        QPushButton *open_ = nullptr, *forget_ = nullptr, *new_ = nullptr;
        QLabel* message_ = nullptr;
    };
}
