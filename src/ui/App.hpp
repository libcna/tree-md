#pragma once

#include "ui/MainWindow.hpp"
#include "ui/VaultChooser.hpp"

namespace treemd::ui
{
    /// tree-md [directory of a vault]. Without a directory it asks for the vault first.
    class App : public application::Application
    {
    public:
        void start(stage::Stage& stage) override;
        void stop() override;

        /// Shows another vault, or says why that is not possible and stays with the one before.
        void openVault(const std::filesystem::path& directory);
        [[nodiscard]] MainWindow* window() const { return window_.get(); }
        /// What asks for the vault; nothing once one is open.
        [[nodiscard]] const std::shared_ptr<VaultChooser>& chooser() const { return chooser_; }

    private:
        void showChooser();
        bool saveConfig();
        void forgetVault(const std::filesystem::path& directory);
        void openVaultLater(const std::filesystem::path& directory);
        stage::Stage* stage_ = nullptr;
        AppConfig config_;
        std::shared_ptr<std::optional<ai::Choice>> aiChoice_ = std::make_shared<std::optional<ai::Choice>>(); ///< see MainWindow::Environment
        std::unique_ptr<MainWindow> window_;
        std::shared_ptr<VaultChooser> chooser_;
    };
}
