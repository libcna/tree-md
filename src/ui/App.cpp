#include "ui/App.hpp"

#include <algorithm>
#include <cstdio>

#include <CNAUI/stage/Screen.hpp>

namespace treemd::ui
{
    namespace
    {
        double number(const std::string& text, double fallback)
        {
            try
            {
                return std::stod(text);
            }
            catch (const std::exception&)
            {
                return fallback;
            }
        }
    }

    void App::start(stage::Stage& stage)
    {
        stage_ = &stage;
        const auto& arguments = getParameters().getUnnamed();
        const std::filesystem::path directory = !arguments.empty() ? std::filesystem::path(arguments.front()) : std::filesystem::path(config_.get("vault", AppConfig::defaultVaultDirectory().string()));

        const auto screen = stage::Screen::getPrimary().getVisualBounds();
        const double width = std::clamp(number(config_.get("window.width"), 1240), 480.0, std::max(480.0, screen.getWidth()));
        const double height = std::clamp(number(config_.get("window.height"), 780), 320.0, std::max(320.0, screen.getHeight()));
        auto scene = std::make_shared<scene::Scene>(std::make_shared<BorderPane>(), width, height);
        scene->getStylesheets().add(stylesheet());
        stage.setScene(scene);
        stage.setMinWidth(480);
        stage.setMinHeight(320);
        stage.setTitle("tree-md");
        openVault(directory);
        if (config_.get("window.maximized") == "1")
            stage.setMaximized(true);
        stage.show();
    }

    void App::openVault(const std::filesystem::path& directory)
    {
        std::unique_ptr<Vault> vault;
        try
        {
            vault = std::make_unique<Vault>(directory);
            vault->createFirstContent();
        }
        catch (const std::exception& error)
        {
            std::fprintf(stderr, "tree-md: the vault '%s' cannot be opened: %s\n", directory.string().c_str(), error.what());
            const std::string text = directory.string() + "\n" + error.what();
            application::Platform::runLater([this, text, first = window_ == nullptr] {
                Alert alert(Alert::AlertType::ERROR, text);
                alert.initOwner(stage_);
                alert.setHeaderText("The vault cannot be opened.");
                (void)alert.showAndWait();
                if (first)
                    application::Platform::exit();
            });
            return;
        }
        config_.set("vault", vault->directory().string());
        config_.save();
        // The old window goes only after its root has left the scene.
        auto next = std::make_unique<MainWindow>(*stage_, getHostServices(), std::move(vault), [this](std::filesystem::path other) {
            application::Platform::runLater([this, other = std::move(other)] { openVault(other); });
        });
        stage_->getScene()->setRoot(next->root());
        next->installKeys(*stage_->getScene());
        std::swap(window_, next);
        next.reset();
        window_->restoreSession();
    }

    void App::stop()
    {
        if (window_)
            window_->saveAll();
        config_.set("window.maximized", stage_->isMaximized() ? "1" : "0");
        if (const auto& scene = stage_->getScene(); scene && !stage_->isMaximized() && !stage_->isFullScreen())
        {
            config_.set("window.width", std::to_string(static_cast<int>(scene->getWidth())));
            config_.set("window.height", std::to_string(static_cast<int>(scene->getHeight())));
        }
        config_.save();
    }
}
