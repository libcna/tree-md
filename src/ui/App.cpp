#include "ui/App.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QScreen>
#include <QStackedLayout>
#include <QUrl>

#include "core/Platform.hpp"
#include "ui/Clipboard.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Notify.hpp"
#if defined(__EMSCRIPTEN__)
#include "browser/Browser.hpp"
#endif

namespace treemd::ui
{
    namespace
    {
        int number(const std::string& text, int fallback)
        {
            bool isNumber = false;
            const double value = qs(text).toDouble(&isNumber);
            return isNumber ? static_cast<int>(std::lround(value)) : fallback;
        }

#if !defined(__EMSCRIPTEN__)
        /// An address of the web or the path of a file, for the program of the system.
        void openDocument(const std::string& address)
        {
            const bool isFile = std::filesystem::path(address).is_absolute();
            QDesktopServices::openUrl(isFile ? QUrl::fromLocalFile(qs(address)) : QUrl(qs(address)));
        }
#endif
    }

    App::App()
    {
        auto* layout = new QStackedLayout(this);
        layout->setContentsMargins(0, 0, 0, 0);
        setMinimumSize(480, 320);
        setWindowTitle(APP_NAME);
    }
    App::~App() = default;

    void App::start(const std::optional<std::filesystem::path>& directory)
    {
        // Also what is not in the file yet: another Tree MD may set it before this one writes.
        Settings::read(config_).write(config_);
        config_.takeAsKnown();
        Settings::forgetServer(config_);
        applyTheme(Settings::read(config_));
#if !defined(__EMSCRIPTEN__)
        const QSize room = screen()->availableSize();
        resize(std::clamp(number(config_.get("window.width"), 1240), 480, std::max(480, room.width())), std::clamp(number(config_.get("window.height"), 780), 320, std::max(320, room.height())));
#endif
        // Without a directory the user says which vault it shall be. The last one is not opened by itself: this may be another
        // version of the program, which would upgrade it.
        // In a browser there is but one vault, as long as the user does not make another.
        if (!directory && platform::IN_BROWSER && config_.vaults().size() < 2)
            openVault(AppConfig::defaultVaultDirectory());
        else if (!directory)
            showChooser();
        else
            openVault(*directory);
#if defined(__EMSCRIPTEN__)
        showFullScreen(); // the whole page
#else
        if (config_.get("window.maximized") == "1")
            showMaximized();
        else
            QWidget::show();
#endif
        if (chooser_)
            chooser_->focus();
    }

    void App::show(QWidget* page)
    {
        const QPointer<QWidget> before = std::exchange(page_, page);
        layout()->addWidget(page);
        static_cast<QStackedLayout*>(layout())->setCurrentWidget(page);
        if (before)
        {
            before->hide();
            layout()->removeWidget(before);
        }
        delete before;
    }

    void App::showChooser()
    {
        chooser_ = new VaultChooser(config_.vaults(), {[this](const std::filesystem::path& directory) { openVaultLater(directory); }, [this](const std::filesystem::path& directory) { forgetVault(directory); }});
        chooser_->setMaximumWidth(px(760));
        auto* title = label(APP_NAME);
        QFont letters = title->font();
        letters.setPixelSize(px(26));
        letters.setBold(true);
        title->setFont(letters);
        auto* page = new QWidget;
        auto* all = new QVBoxLayout(page);
        all->setContentsMargins(px(24), px(36), px(24), px(24));
        all->setSpacing(px(10));
        for (QWidget* line : {title, styledLabel(std::string("Version ") + appVersion(), "dim"), label("Which vault do you want to open?")})
            all->addWidget(line, 0, Qt::AlignHCenter);
        // In the middle, as wide as it may be.
        auto* middle = new QHBoxLayout;
        middle->addStretch(1);
        middle->addWidget(chooser_, 1000);
        middle->addStretch(1);
        all->addLayout(middle, 1);
        show(page);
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
        if (content_ && std::filesystem::equivalent(directory, content_->vault().directory(), error))
            return; // it is open already
        // The old window goes only when the new one stands.
        try
        {
            auto vault = std::make_unique<Vault>(directory);
            vault->createFirstContent();
            const std::string opened = vault->directory().string();
            MainWindow::Environment environment;
#if defined(__EMSCRIPTEN__)
            environment.openDocument = [](const std::string& address) { startsWith(address, "/") ? browser::download(address) : browser::open(address); };
#else
            environment.openDocument = openDocument;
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
            environment.notify = notifySystem;
            environment.settings = Settings::read(config_);
            environment.aiChoice = aiChoice_;
            environment.spelling = std::make_shared<Spelling>(Spelling::defaultFolders(), platform::configDirectory() / "words.txt");
            auto next = std::make_unique<MainWindow>(std::move(vault), std::move(environment));
            next->restoreSession();
            content_ = next.get();
            show(next.release());
            setWindowTitle(content_->title());
            config_.rememberVault(opened);
            saveConfig();
        }
        catch (const std::exception& failure)
        {
            std::fprintf(stderr, "tree-md: the vault '%s' cannot be opened: %s\n", directory.string().c_str(), failure.what());
            later(this, [this, text = directory.string() + "\n" + failure.what()] {
                dialogs::showError(this, "The vault cannot be opened.", text);
                if (page_ == nullptr)
                    QCoreApplication::exit();
            });
        }
    }

    void App::openVaultLater(const std::filesystem::path& directory)
    {
        // Not while a dialog waits for its answer: it belongs to the window that would go.
        later(this, [this, directory] {
            if (dialogs::isOpen())
                openVaultLater(directory);
            else
                openVault(directory);
        });
    }

    void App::closeEvent(QCloseEvent* event)
    {
        if (content_ && !content_->mayClose())
            event->ignore();
        else
            QCoreApplication::exit(); // also when a window without a frame is still there
    }

    void App::stop()
    {
        if (stopped_)
            return;
        stopped_ = true;
        if (content_)
            content_->saveAll();
        config_.set("window.maximized", isMaximized() ? "1" : "0");
        if (!isMaximized() && !isFullScreen())
        {
            config_.set("window.width", std::to_string(width()));
            config_.set("window.height", std::to_string(height()));
        }
        saveConfig();
        delete content_; // the vault is closed before the program ends
    }
}
