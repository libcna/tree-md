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

    private:
        void openVault(const std::filesystem::path& directory);
        stage::Stage* stage_ = nullptr;
        AppConfig config_;
        std::unique_ptr<MainWindow> window_;
    };
}
