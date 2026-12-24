#include "ui/CaptureApp.hpp"

#include "core/Inbox.hpp"
#include "ui/Dialogs.hpp"
#include "ui/Emoji.hpp"

namespace treemd::ui
{
    std::filesystem::path CaptureApp::vaultDirectory()
    {
        const AppConfig config;
        return config.get("vault", AppConfig::defaultVaultDirectory().string());
    }

    void CaptureApp::start(stage::Stage& stage)
    {
        const Settings settings = Settings::read(AppConfig());
        loadEmojiFont();
        applyScale(settings);
        const auto directory = vaultDirectory();
        auto text = dialogs::captureField();
        VBox::setVgrow(text, Priority::ALWAYS);
        auto message = styledLabel("For the Inbox of " + directory.string(), "dim");
        message->setMinWidth(0);
        const auto keep = [text, message, &stage, directory] {
            try
            {
                leaveForInbox(directory, text->getText());
                stage.close();
            }
            catch (const std::exception& error)
            {
                message->setText(error.what()); // the text stays in the window
            }
        };
        auto button = std::make_shared<Button>("Keep");
        button->setDefaultButton(true);
        button->setMinWidth(Region::USE_PREF_SIZE);
        button->setOnAction(keep);
        auto line = std::make_shared<HBox>(8.0, message, spring(), button);
        line->setAlignment(Pos::CENTER_LEFT);
        auto root = std::make_shared<VBox>(8.0, text, line);
        root->setPadding(Insets(10));
        root->addEventFilter(KeyEvent::KEY_PRESSED, [&stage, keep](KeyEvent& event) {
            if (event.getCode() == KeyCode::ESCAPE)
                stage.close();
            else if (event.getCode() == KeyCode::ENTER && event.isShortcutDown())
                keep();
            else
                return;
            event.consume();
        });
        auto scene = std::make_shared<scene::Scene>(root, px(480), px(210));
        scene->getStylesheets().add(stylesheet(settings));
        stage.setScene(scene);
        stage.setTitle(std::string(APP_NAME) + ": quick note");
        stage.show();
        text->requestFocus();
    }
}
