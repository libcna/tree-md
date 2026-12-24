#include <cstdio>

#include <CNAUI/scene/control/ColorPicker.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/PasswordField.hpp>
#include <CNAUI/scene/control/Spinner.hpp>

#include "core/Backup.hpp"
#include "core/Platform.hpp"
#include "ui/Dialogs.hpp"

namespace treemd::ui::dialogs
{
    namespace
    {
        std::string webColor(const Color& color)
        {
            const auto part = [](double value) { return static_cast<int>(std::lround(std::clamp(value, 0.0, 1.0) * 255)); };
            char text[8];
            std::snprintf(text, sizeof text, "#%02x%02x%02x", part(color.getRed()), part(color.getGreen()), part(color.getBlue()));
            return text;
        }

        std::shared_ptr<GridPane> form()
        {
            auto grid = std::make_shared<GridPane>();
            grid->setHgap(12);
            grid->setVgap(8);
            grid->setPadding(Insets(14));
            return grid;
        }

        std::shared_ptr<Spinner<int>> sizeSpinner(int value)
        {
            auto spinner = std::make_shared<Spinner<int>>(8, 40, value);
            spinner->setPrefWidth(px(80));
            return spinner;
        }
    }

    void showSettings(Host& host, const std::string& page)
    {
        const Settings before = host.settings();
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Settings");
        dialog.setHeaderText("Settings of Tree MD, for all vaults");
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{ButtonType::OK, ButtonType::CANCEL});

        // --- how the preview and the editor look
        auto look = form();
        auto dark = std::make_shared<CheckBox>("Dark look (F8)");
        dark->setSelected(before.dark);
        look->add(dark, 0, 0);
        look->add(styledLabel("light", "dim"), 1, 0);
        look->add(styledLabel("dark", "dim"), 2, 0);
        using Pickers = std::array<std::shared_ptr<ColorPicker>, 6>;
        Pickers lightColors, darkColors;
        for (std::size_t i = 0; i < 6; ++i)
        {
            const int row = static_cast<int>(i) + 1;
            look->add(std::make_shared<Label>("Colour of heading " + std::to_string(i + 1)), 0, row);
            lightColors[i] = std::make_shared<ColorPicker>(Color::web(before.headingColors[i]));
            darkColors[i] = std::make_shared<ColorPicker>(Color::web(before.darkHeadingColors[i]));
            look->add(lightColors[i], 1, row);
            look->add(darkColors[i], 2, row);
        }
        auto defaults = std::make_shared<Button>("Default colours");
        defaults->setOnAction([lightColors, darkColors] {
            for (std::size_t i = 0; i < 6; ++i)
            {
                lightColors[i]->setValue(Color::web(Settings::DEFAULT_HEADING_COLORS[i]));
                darkColors[i]->setValue(Color::web(Settings::DEFAULT_DARK_HEADING_COLORS[i]));
            }
        });
        look->add(defaults, 1, 7);
        auto scale = std::make_shared<Spinner<int>>(70, 300, before.scale, 5);
        scale->setPrefWidth(px(80));
        look->add(std::make_shared<Label>("Size of the interface (%)"), 0, 10);
        look->add(scale, 1, 10);
        auto sound = std::make_shared<CheckBox>("A sound when a task is overdue or a reminder comes");
        sound->setSelected(before.sound);
        look->add(sound, 0, 11, 3, 1);
        auto notifications = std::make_shared<CheckBox>("Also a message of the system while the window is not in front");
        notifications->setSelected(before.notifications);
        look->add(notifications, 0, 12, 3, 1);
        const auto editorSize = sizeSpinner(before.editorFontSize), previewSize = sizeSpinner(before.previewFontSize);
        look->add(std::make_shared<Label>("Size of letters in the source"), 0, 8);
        look->add(editorSize, 1, 8);
        look->add(std::make_shared<Label>("Size of letters in the preview"), 0, 9);
        look->add(previewSize, 1, 9);

        // --- the history of notes
        auto history = form();
        auto minutes = std::make_shared<Spinner<int>>(0, 24 * 60, before.historyMinutes), count = std::make_shared<Spinner<int>>(0, 1000, before.historyCount);
        for (const auto& spinner : {minutes, count})
        {
            spinner->setPrefWidth(px(90));
            spinner->setEditable(true);
        }
        history->add(std::make_shared<Label>("Keep an earlier state at most every … minutes"), 0, 0);
        history->add(minutes, 1, 0);
        history->add(std::make_shared<Label>("Earlier states of a note that are kept"), 0, 1);
        history->add(count, 1, 1);

        // --- encrypted notes
        auto encryption = form();
        auto lockMinutes = std::make_shared<Spinner<int>>(0, 1440, before.lockMinutes);
        lockMinutes->setPrefWidth(px(90));
        lockMinutes->setEditable(true);
        encryption->add(std::make_shared<Label>("Lock after … minutes without typing or clicking (0: never)"), 0, 0);
        encryption->add(lockMinutes, 1, 0);
        auto encryptionNote = styledLabel("Note, Encrypted (Ctrl+Shift+X) encrypts the text of a note and its earlier states with the password of the vault. The title, tags, properties, tasks and attached files stay readable. "
                                          "The password is stored nowhere, so nobody can help who has forgotten it.", "dim small");
        encryptionNote->setWrapText(true);
        encryptionNote->setPrefWidth(px(520));
        encryption->add(encryptionNote, 0, 1, 2, 1);

        // --- spelling
        auto languages = std::make_shared<VBox>(6.0);
        languages->setPadding(Insets(14));
        languages->getChildren().add(styledLabel("A word is right if it is in one of these languages:", "dim"));
        std::vector<std::pair<std::string, std::shared_ptr<CheckBox>>> languageBoxes;
        auto languageGrid = std::make_shared<FlowPane>(16.0, 6.0);
        languageGrid->setPrefWrapLength(px(520));
        for (const auto& language : host.spelling().languages())
        {
            auto box = std::make_shared<CheckBox>(language);
            box->setMnemonicParsing(false);
            box->setSelected(std::ranges::find(before.spelling, language) != before.spelling.end());
            languageBoxes.emplace_back(language, box);
            languageGrid->getChildren().add(box);
        }
        languages->getChildren().add(languageGrid);
        auto spellingNote = styledLabel("Wrong words are underlined in the source; the right mouse button or Shift+F7 shows what could be meant. All happens on this computer. Without a language nothing is checked.\n\n"
                                        "Dictionaries of Hunspell for more languages (two files, .aff and .dic, in UTF-8) can be put into\n" + (platform::configDirectory() / "dictionaries").string(), "dim small");
        spellingNote->setWrapText(true);
        spellingNote->setPrefWidth(px(520));
        languages->getChildren().add(spellingNote);

        // --- copies of the database
        auto backups = form();
        auto backupDays = std::make_shared<Spinner<int>>(0, 365, before.backupDays), backupKeep = std::make_shared<Spinner<int>>(1, 1000, before.backupKeep);
        for (const auto& spinner : {backupDays, backupKeep})
        {
            spinner->setPrefWidth(px(90));
            spinner->setEditable(true);
        }
        auto backupFolder = std::make_shared<TextField>(before.backupFolder);
        backupFolder->setPromptText((host.vault().directory() / "backups").string());
        backupFolder->setPrefColumnCount(28);
        auto chooseBackupFolder = std::make_shared<Button>("Choose…");
        chooseBackupFolder->setOnAction([&host, field = backupFolder.get()] {
            if (const auto folder = chooseFolder(host, "Where should the copies go?", field->getText()))
                field->setText(folder->string());
        });
        backups->add(std::make_shared<Label>("Copy the database after … days (0: never)"), 0, 0);
        backups->add(backupDays, 1, 0);
        backups->add(std::make_shared<Label>("Copies that are kept"), 0, 1);
        backups->add(backupKeep, 1, 1);
        backups->add(std::make_shared<Label>("Folder"), 0, 2);
        backups->add(backupFolder, 0, 3);
        backups->add(chooseBackupFolder, 1, 3);
        const auto copies = automaticBackups(host.vault(), {before.backupDays, before.backupKeep, before.backupFolder});
        auto backupNote = styledLabel((copies.empty() ? std::string("There is no copy yet.") : "The last copy: " + copies.front().filename().string()) +
                                          "\n\nThe files of attachments are not copied. A folder on another disk also helps when this one fails.", "dim small");
        backupNote->setWrapText(true);
        backupNote->setPrefWidth(px(520));
        backups->add(backupNote, 0, 4, 2, 1);

        // --- Claude
        auto claude = form();
        auto key = std::make_shared<PasswordField>();
        key->setText(before.aiKey);
        key->setPromptText(before.aiKey.empty() && !before.effectiveAiKey().empty() ? "Taken from ANTHROPIC_API_KEY" : "sk-ant-…");
        key->setPrefColumnCount(34);
        auto model = std::make_shared<ComboBox<std::string>>();
        for (const auto& each : ai::MODELS)
            model->getItems().add(each.id);
        model->setEditable(true); // for models that are newer than this program
        model->setValue(before.aiModel);
        auto effort = std::make_shared<ComboBox<std::string>>();
        for (const char* each : ai::EFFORTS)
            effort->getItems().add(each);
        effort->setValue(before.aiEffort);
        auto prompt = std::make_shared<TextArea>(before.aiCorrectionPrompt.empty() ? std::string(ai::CORRECTION_PROMPT) : before.aiCorrectionPrompt);
        prompt->setWrapText(true);
        prompt->setPrefSize(px(360), px(170));
        auto usual = std::make_shared<Button>("Default instructions");
        usual->setOnAction([prompt = prompt.get()] { prompt->setText(ai::CORRECTION_PROMPT); });
        auto note = styledLabel("The text that you select is sent to Anthropic when you use this. The key is kept in " + AppConfig::defaultFile().string() + ", which only you can read. "
                                "Its use is billed by Anthropic; models and effort differ in price.", "dim small");
        note->setWrapText(true);
        note->setPrefWidth(px(520));
        claude->add(std::make_shared<Label>("API key"), 0, 0);
        claude->add(key, 1, 0);
        claude->add(std::make_shared<Label>("Model"), 0, 1);
        claude->add(model, 1, 1);
        claude->add(std::make_shared<Label>("Effort"), 0, 2);
        claude->add(effort, 1, 2);
        auto promptLabel = std::make_shared<Label>("Instructions\nfor corrections");
        promptLabel->setMinWidth(Region::USE_PREF_SIZE);
        claude->add(promptLabel, 0, 3);
        claude->add(prompt, 1, 3);
        claude->add(usual, 1, 4);
        claude->add(note, 0, 5, 2, 1);

        auto claudeTab = std::make_shared<Tab>("Claude", claude);
        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("Appearance", look), std::make_shared<Tab>("Spelling", languages), std::make_shared<Tab>("History", history), std::make_shared<Tab>("Backups", backups), std::make_shared<Tab>("Encryption", encryption), claudeTab);
        if (page == "Claude")
            pages->getSelectionModel()->select(claudeTab);
        pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        pages->setPrefWidth(px(560));
        dialog.getDialogPane()->setContent(pages);
        if (wait(dialog) != ButtonType::OK)
            return;

        Settings after = before;
        for (std::size_t i = 0; i < 6; ++i)
        {
            after.headingColors[i] = webColor(lightColors[i]->getValue());
            after.darkHeadingColors[i] = webColor(darkColors[i]->getValue());
        }
        after.dark = dark->isSelected();
        after.scale = scale->getValue();
        after.sound = sound->isSelected();
        after.notifications = notifications->isSelected();
        after.editorFontSize = editorSize->getValue();
        after.previewFontSize = previewSize->getValue();
        after.historyMinutes = minutes->getValue();
        after.historyCount = count->getValue();
        after.lockMinutes = lockMinutes->getValue();
        after.spelling.clear();
        for (const auto& [language, box] : languageBoxes)
            if (box->isSelected())
                after.spelling.push_back(language);
        after.backupDays = backupDays->getValue();
        after.backupKeep = backupKeep->getValue();
        after.backupFolder = trim(backupFolder->getText());
        after.aiKey = trim(key->getText());
        if (const std::string chosen = trim(model->getEditor()->getText()); !chosen.empty())
            after.aiModel = chosen;
        after.aiEffort = effort->getValue();
        after.aiCorrectionPrompt = trim(prompt->getText()) == ai::CORRECTION_PROMPT ? std::string() : trim(prompt->getText());
        host.setSettings(after);
    }
}
