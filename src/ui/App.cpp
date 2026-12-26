#include "core/Platform.hpp"
#include "ui/App.hpp"

#include <cmath>
#include <numbers>
#include <algorithm>
#include <cstdio>

#include <CNAUI/stage/Screen.hpp>
#if defined(TREEMD_HAS_SDL3)
#include <SDL3/SDL_audio.h>
#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_stdinc.h>
#endif

#include "core/HtmlToMarkdown.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Emoji.hpp"
#if defined(__EMSCRIPTEN__)
#include "browser/Browser.hpp"
#include "browser/Clipboard.hpp"
#endif

namespace treemd::ui
{
    namespace
    {
#if defined(TREEMD_HAS_SDL3)
        std::string clipboardData(const char* type)
        {
#if defined(_WIN32)
            // SDL gives the plain text there for every type that begins so; platform::clipboardPage() has the page.
            if (startsWith(type, "text/"))
                return {};
#endif
            if (!SDL_HasClipboardData(type))
                return {};
            std::size_t size = 0;
            void* data = SDL_GetClipboardData(type, &size);
            std::string result = data != nullptr && size <= 64 * 1024 * 1024 ? std::string(static_cast<const char*>(data), size) : std::string();
            SDL_free(data);
            return result;
        }

        /// Two soft notes. They are made here, so that there is no file that could be missing.
        void playChime()
        {
            static SDL_AudioStream* stream = nullptr;
            if (!SDL_InitSubSystem(SDL_INIT_AUDIO))
                return; // a computer without sound
            if (stream == nullptr)
            {
                const SDL_AudioSpec spec{SDL_AUDIO_F32, 1, 44100};
                stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
            }
            if (stream == nullptr)
                return;
            std::vector<float> samples(44100 * 9 / 10);
            for (std::size_t i = 0; i < samples.size(); ++i)
            {
                const double time = static_cast<double>(i) / 44100;
                const auto note = [time](double start, double pitch) {
                    const double t = time - start;
                    return t < 0 ? 0.0 : std::min(1.0, t * 200) * std::exp(-t * 6) * std::sin(2 * std::numbers::pi * pitch * t);
                };
                samples[i] = static_cast<float>(0.22 * (note(0, 659.26) + note(0.18, 880)));
            }
            SDL_ClearAudioStream(stream);
            SDL_PutAudioStreamData(stream, samples.data(), static_cast<int>(samples.size() * sizeof(float)));
            SDL_ResumeAudioStreamDevice(stream);
        }

        Host::Pasted readClipboard()
        {
            Host::Pasted pasted;
            for (const auto& line : split(clipboardData("text/uri-list"), '\n'))
                if (const std::string address = trim(line); startsWith(address, "file://"))
                    pasted.files.push_back(platform::pathOfFileAddress(percentDecoded(address)));
            static constexpr std::pair<const char*, const char*> types[] = {{"image/png", ".png"}, {"image/jpeg", ".jpg"}, {"image/webp", ".webp"}, {"image/svg+xml", ".svg"}, {"image/gif", ".gif"}, {"image/bmp", ".bmp"}};
            for (const auto& [type, extension] : types)
                if (pasted.picture = clipboardData(type); !pasted.picture.empty())
                {
                    pasted.pictureExtension = extension;
                    break;
                }
            pasted.html = clipboardData("text/html");
            if (pasted.html.empty())
                pasted.html = html::pageOfWindows(platform::clipboardPage());
            return pasted;
        }
#else
        Host::Pasted readClipboard() { return {}; }
        void playChime() {}
#endif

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
        // Also what is not in the file yet: another Tree MD may set it before this one writes.
        Settings::read(config_).write(config_);
        config_.takeAsKnown();
        Settings::forgetServer(config_);
        const auto& arguments = getParameters().getUnnamed();
        [[maybe_unused]] const auto screen = stage::Screen::getPrimary().getVisualBounds();
#if defined(__EMSCRIPTEN__)
        const auto [width, height] = browser::pageSize();
#else
        const double width = std::clamp(number(config_.get("window.width"), 1240), 480.0, std::max(480.0, screen.getWidth()));
        const double height = std::clamp(number(config_.get("window.height"), 780), 320.0, std::max(320.0, screen.getHeight()));
#endif
        auto scene = std::make_shared<scene::Scene>(std::make_shared<BorderPane>(), width, height);
        scene->getStylesheets().add(stylesheet(Settings::read(config_)));
        stage.setScene(scene);
        stage.setMinWidth(480);
        stage.setMinHeight(320);
        stage.setTitle(APP_NAME);
        // Without a directory the user says which vault it shall be. The last one is not opened by itself: this may be another
        // version of the program, which would upgrade it.
        // In a browser there is but one vault, as long as the user does not make another.
        if (arguments.empty() && platform::IN_BROWSER && config_.vaults().size() < 2)
            openVault(AppConfig::defaultVaultDirectory());
        else if (arguments.empty())
            showChooser();
        else
            openVault(std::filesystem::path(arguments.front()));
        if (!platform::IN_BROWSER && config_.get("window.maximized") == "1")
            stage.setMaximized(true);
        stage.setOnCloseRequest([this](stage::WindowEvent& event) {
            if (window_ && !window_->mayClose())
                event.consume();
        });
        stage.show();
#if defined(__EMSCRIPTEN__)
        browser::shareClipboard();
#endif
        if (chooser_)
            chooser_->focus();
    }

    void App::showChooser()
    {
        const Settings settings = Settings::read(config_);
        loadEmojiFont();
        applyScale(settings);
        chooser_ = std::make_shared<VaultChooser>(*stage_, config_.vaults(), VaultChooser::Actions{[this](const std::filesystem::path& directory) { openVaultLater(directory); }, [this](const std::filesystem::path& directory) { forgetVault(directory); }});
        chooser_->setMaxWidth(px(760));
        VBox::setVgrow(chooser_, Priority::ALWAYS);
        auto title = std::make_shared<Label>(APP_NAME);
        title->setStyle("-fx-font-size: 26px; -fx-font-weight: bold;");
        auto question = std::make_shared<Label>("Which vault do you want to open?");
        auto page = std::make_shared<VBox>(px(10), title, styledLabel(std::string("Version ") + appVersion(), "dim"), question, chooser_);
        page->setAlignment(Pos::TOP_CENTER);
        page->setPadding(Insets(px(36), px(24), px(24), px(24)));
        stage_->getScene()->setRoot(page);
    }

    bool App::saveConfig()
    {
        // It is tried again with the next change, at the latest when the program ends.
        const bool done = config_.save();
        if (!done)
            std::fprintf(stderr, "tree-md: the settings cannot be written to '%s'.\n", AppConfig::defaultFile().string().c_str());
        return done;
    }

    void App::forgetVault(const std::filesystem::path& directory)
    {
        config_.forgetVault(directory);
        saveConfig();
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
#if defined(__EMSCRIPTEN__)
            environment.openDocument = [](const std::string& address) { startsWith(address, "/") ? browser::download(address) : browser::open(address); };
#else
            environment.openDocument = [this](const std::string& address) { getHostServices().showDocument(address); };
#endif
            environment.switchVault = [this](const std::filesystem::path& other) { openVaultLater(other); };
            environment.knownVaults = [this] {
                config_.refreshVaults();
                return config_.vaults();
            };
            environment.forgetVault = [this](const std::filesystem::path& other) { forgetVault(other); };
            environment.saveSettings = [this](const Settings& settings) {
                settings.write(config_);
                return saveConfig();
            };
            environment.clipboard = readClipboard;
            environment.playSound = playChime;
            environment.notify = platform::notify;
            environment.settings = Settings::read(config_);
            environment.aiChoice = aiChoice_;
            environment.spelling = std::make_shared<Spelling>(Spelling::defaultFolders(), platform::configDirectory() / "words.txt");
            auto next = std::make_unique<MainWindow>(*stage_, std::move(vault), std::move(environment));
            stage_->getScene()->setRoot(next->root());
            next->installKeys(*stage_->getScene());
            next->restoreSession();
            std::swap(window_, next);
            next.reset();
            config_.rememberVault(opened);
            chooser_.reset();
            saveConfig();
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
                if (!window_ && !chooser_)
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
        saveConfig();
    }
}
