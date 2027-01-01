#pragma once

#include "treemd/ui/MainWindow.hpp"
#include "treemd/ui/VaultChooser.hpp"

namespace treemd::ui
{
    /// tree-md [directory of a vault]: the window of the program. Without a directory it asks for the vault first.
    class App : public QWidget
    {
    public:
        App();
        ~App() override;
        /// Shows the window, with the vault in @p directory or with the question for one.
        void start(const std::optional<std::filesystem::path>& directory);

        /// Shows another vault, or says why that is not possible and stays with the one before.
        void openVault(const std::filesystem::path& directory);
        [[nodiscard]] MainWindow* content() const { return content_; }
        /// What asks for the vault; nothing once one is open.
        [[nodiscard]] VaultChooser* chooser() const { return chooser_; }
        /// Stores all texts and the settings: the program ends.
        void stop();

    protected:
        void closeEvent(QCloseEvent* event) override;

    private:
        void showChooser();
        void show(QWidget* page);
        bool saveConfig();
        void forgetVault(const std::filesystem::path& directory);
        void openVaultLater(const std::filesystem::path& directory);
        bool connectVault(const std::filesystem::path& directory, const sync::Account& account);
        /// See MainWindow::Environment::replaceVault.
        void replaceVaultLater(const std::shared_ptr<sync::Fetching>& fetching, bool isKept);
        void replaceVault(std::shared_ptr<sync::Fetching> fetching, bool isKept);

        AppConfig config_;
        std::shared_ptr<std::optional<ai::Choice>> aiChoice_ = std::make_shared<std::optional<ai::Choice>>(); ///< see MainWindow::Environment
        QPointer<MainWindow> content_;
        QPointer<VaultChooser> chooser_;
        QPointer<QWidget> page_; ///< what fills the window
        bool stopped_ = false;
    };
}
