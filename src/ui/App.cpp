#include "ui/App.hpp"

#include <algorithm>
#include <cstdio>

#include <CNAUI/stage/Screen.hpp>

#include "ui/Dialogs.hpp"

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
        std::filesystem::path directory = !arguments.empty() ? std::filesystem::path(arguments.front()) : std::filesystem::path(config_.get("vault", AppConfig::defaultVaultDirectory().string()));
        // The vault of the last time may be on a disk that is not there now. A new empty one in its place would look as
        // if all notes were lost.
        std::string missing;
        if (arguments.empty() && !Vault::exists(directory) && directory != AppConfig::defaultVaultDirectory())
        {
            missing = directory.string();
            directory = AppConfig::defaultVaultDirectory();
        }

        const auto screen = stage::Screen::getPrimary().getVisualBounds();
        const double width = std::clamp(number(config_.get("window.width"), 1240), 480.0, std::max(480.0, screen.getWidth()));
        const double height = std::clamp(number(config_.get("window.height"), 780), 320.0, std::max(320.0, screen.getHeight()));
        auto scene = std::make_shared<scene::Scene>(std::make_shared<BorderPane>(), width, height);
        scene->getStylesheets().add(stylesheet());
        stage.setScene(scene);
        stage.setMinWidth(480);
        stage.setMinHeight(320);
        stage.setTitle(APP_NAME);
        openVault(directory);
        if (!window_ && arguments.empty() && directory != AppConfig::defaultVaultDirectory())
            openVault(AppConfig::defaultVaultDirectory()); // or nobody could ever start the program again
        if (config_.get("window.maximized") == "1")
            stage.setMaximized(true);
        stage.setOnCloseRequest([this](stage::WindowEvent& event) {
            if (window_ && !window_->mayClose())
                event.consume();
        });
        stage.show();
        if (!missing.empty() && window_)
            application::Platform::runLater([this, missing] { dialogs::showError(*window_, "The vault of the last time is not there.", missing + "\nThe default vault was opened instead."); });
    }

    void App::openVault(const std::filesystem::path& directory)
    {
        std::error_code error;
        if (window_ && std::filesystem::equivalent(directory, window_->vault().directory(), error))
            return; // it is open already
        // The old window goes only when the new one stands.
        const auto before = stage_->getScene()->getRoot();
        try
        {
            auto vault = std::make_unique<Vault>(directory);
            vault->createFirstContent();
            const std::string opened = vault->directory().string();
            MainWindow::Environment environment;
            environment.openDocument = [this](const std::string& address) { getHostServices().showDocument(address); };
            environment.switchVault = [this](const std::filesystem::path& other) { openVaultLater(other); };
            environment.saveSettings = [this](const Settings& settings) {
                settings.write(config_);
                config_.save();
            };
            environment.settings = Settings::read(config_);
            auto next = std::make_unique<MainWindow>(*stage_, std::move(vault), std::move(environment));
            stage_->getScene()->setRoot(next->root());
            next->installKeys(*stage_->getScene());
            next->restoreSession();
            std::swap(window_, next);
            next.reset();
            config_.set("vault", opened);
            config_.save();
        }
        catch (const std::exception& failure)
        {
            if (stage_->getScene()->getRoot() != before)
                stage_->getScene()->setRoot(before);
            std::fprintf(stderr, "tree-md: the vault '%s' cannot be opened: %s\n", directory.string().c_str(), failure.what());
            const std::string text = directory.string() + "\n" + failure.what();
            application::Platform::runLater([this, text] {
                Alert alert(Alert::AlertType::ERROR, text);
                alert.initOwner(stage_);
                alert.setTitle(APP_NAME);
                alert.setHeaderText("The vault cannot be opened.");
                {
                    const dialogs::Scope scope(alert.getDialogPane().get());
                    (void)alert.showAndWait();
                }
                if (!window_)
                    application::Platform::exit();
            });
        }
    }

    void App::openVaultLater(const std::filesystem::path& directory)
    {
        // Not while a dialog waits for its answer: it belongs to the window that would go.
        application::Platform::runLater([this, directory] {
            if (dialogs::isOpen())
                openVaultLater(directory);
            else
                openVault(directory);
        });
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
