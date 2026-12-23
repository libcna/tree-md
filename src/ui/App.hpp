#pragma once

#include "ui/MainWindow.hpp"

namespace treemd::ui
{
    /// tree-md [directory of a vault]
    class App : public application::Application
    {
    public:
        void start(stage::Stage& stage) override;
        void stop() override;

        /// Shows another vault, or says why that is not possible and stays with the one before.
        void openVault(const std::filesystem::path& directory);
        [[nodiscard]] MainWindow* window() const { return window_.get(); }

    private:
        void openVaultLater(const std::filesystem::path& directory);
        stage::Stage* stage_ = nullptr;
        AppConfig config_;
        std::unique_ptr<MainWindow> window_;
    };
}
