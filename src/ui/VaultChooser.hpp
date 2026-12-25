#pragma once

#include "ui/Ui.hpp"

namespace treemd::ui
{
    /// The list of the vaults that were open before, with ways to another one and to a new one. It is what the program shows
    /// first, so that no vault is opened, or even upgraded, before the user has said which.
    class VaultChooser : public VBox
    {
    public:
        struct Actions
        {
            /// The vault that was chosen. A new one is not made yet: its directory does not exist, or is empty.
            std::function<void(const std::filesystem::path&)> open;
            /// Takes a vault from the list; nothing happens to the vault.
            std::function<void(const std::filesystem::path&)> forget;
        };
        /// @p known has the one that was open last in front.
        VaultChooser(stage::Window& window, const std::vector<std::filesystem::path>& known, Actions actions);
        /// Puts the keys into the list.
        void focus();

    private:
        struct Entry
        {
            std::filesystem::path directory;
            VaultState state;
        };
        using EntryPtr = std::shared_ptr<Entry>;
        class Cell;

        [[nodiscard]] EntryPtr selected() const;
        void showSelected();
        void say(const std::string& text);
        /// @p upgrade: also if that upgrades the vault.
        void openSelected(bool upgrade);
        void openOther();
        void makeNew();
        void restore();

        stage::Window& window_;
        Actions actions_;
        std::shared_ptr<ListView<EntryPtr>> list_ = std::make_shared<ListView<EntryPtr>>();
        std::shared_ptr<Button> open_ = std::make_shared<Button>("Open"), forget_ = std::make_shared<Button>("Remove from the list"), new_ = std::make_shared<Button>("New vault…");
        std::shared_ptr<Label> message_;
    };
}
