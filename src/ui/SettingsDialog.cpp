#include <cstdio>

#include <CNAUI/scene/control/ColorPicker.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/PasswordField.hpp>
#include <CNAUI/scene/control/Spinner.hpp>

#include "core/Backup.hpp"
#include "core/CodeColors.hpp"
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

        /// The page for the commands that run code. What is typed goes into @p runners at once.
        NodePtr runnersPart(std::vector<code::Runner>& runners)
        {
            auto list = std::make_shared<ListView<std::string>>();
            list->setPrefSize(px(130), px(230));
            const auto chosen = [&runners, list = list.get()]() -> code::Runner* {
                const int index = list->getSelectionModel()->getSelectedIndex();
                return index >= 0 && index < static_cast<int>(runners.size()) ? &runners[static_cast<std::size_t>(index)] : nullptr;
            };

            auto grid = form();
            struct Field
            {
                const char* label;
                std::string code::Runner::* part;
                std::shared_ptr<TextField> field = std::make_shared<TextField>();
            };
            const std::vector<Field> fields{{"File", &code::Runner::file}, {"Compile", &code::Runner::compile}, {"Run", &code::Runner::run}};
            for (int i = 0; i < 3; ++i)
            {
                const auto& [label, part, field] = fields[static_cast<std::size_t>(i)];
                field->setPrefWidth(px(310));
                auto name = std::make_shared<Label>(label);
                name->setMinWidth(Region::USE_PREF_SIZE);
                grid->add(name, 0, i);
                grid->add(field, 1, i);
                field->textProperty().addListener([chosen, part = part](const auto&, const std::string&, const std::string& text) {
                    if (auto* const runner = chosen())
                        runner->*part = text;
                });
            }
            fields[1].field->setPromptText("empty for a language without a compiler");
            const auto showChosen = [chosen, fields] {
                const auto* const runner = chosen();
                const code::Runner shown = runner != nullptr ? *runner : code::Runner{}; // a copy: the fields write into it
                for (const auto& [label, part, field] : fields)
                {
                    field->setText(shown.*part);
                    field->setDisable(runner == nullptr);
                }
            };
            list->getSelectionModel()->selectedIndexProperty().addListener([showChosen](const auto&, const int&, const int&) { showChosen(); });
            const auto fill = [&runners, showChosen, list = list.get()](int index) {
                std::vector<std::string> names;
                for (const auto& each : runners)
                    names.push_back(each.language);
                list->getSelectionModel()->clearSelection(); // or the fields would be written into another language
                list->getItems().setAll(names);
                list->getSelectionModel()->select(std::min(index, static_cast<int>(names.size()) - 1));
                showChosen();
            };

            auto name = std::make_shared<TextField>();
            name->setPromptText("another language");
            name->setPrefWidth(px(130));
            const auto add = [&runners, fill, name = name.get()] {
                const std::string language = code::languageOf(name->getText());
                if (language.empty())
                    return;
                auto found = std::ranges::find(runners, language, &code::Runner::language);
                if (found == runners.end())
                    found = runners.insert(found, code::Runner{language, "main.txt", "", ""});
                name->clear();
                fill(static_cast<int>(found - runners.begin()));
            };
            auto addButton = std::make_shared<Button>("Add"), remove = std::make_shared<Button>("Remove"), usual = std::make_shared<Button>("Default commands");
            addButton->setOnAction(add);
            remove->setOnAction([&runners, chosen, fill] {
                if (const auto* const runner = chosen())
                {
                    const auto index = runner - runners.data();
                    runners.erase(runners.begin() + index);
                    fill(static_cast<int>(index));
                }
            });
            usual->setOnAction([&runners, fill] {
                runners = code::defaultRunners();
                fill(0);
            });

            auto note = styledLabel("The button Run of a code block in the preview, or F5 in the source, runs the code with these commands. {source} is the file with the code, {program} what the compiler makes, "
                                    "{directory} the directory of both, which is deleted afterwards. A word with spaces stands in quotes.\n\n"
                                    "The code runs with all your rights: run only what you have read. The compilers and interpreters have to be installed.",
                                    "dim small");
            note->setWrapText(true);
            note->setPrefWidth(px(385));
            auto page = std::make_shared<VBox>(8.0, std::make_shared<HBox>(10.0, list, std::make_shared<VBox>(10.0, grid, note)), std::make_shared<HBox>(6.0, name, addButton, remove, spring(), usual));
            page->setPadding(Insets(10));
            const auto cpp = std::ranges::find(runners, "cpp", &code::Runner::language);
            fill(cpp == runners.end() ? 0 : static_cast<int>(cpp - runners.begin()));
            return page;
        }

        /// The tokens of other programs. What is made or removed goes into @p tokens at once.
        NodePtr tokensPart(std::vector<api::Token>& tokens)
        {
            auto list = std::make_shared<ListView<std::string>>();
            list->setPrefSize(px(520), px(105));
            const auto fill = [&tokens, list = list.get()](int index) {
                std::vector<std::string> lines;
                for (const auto& each : tokens)
                    lines.push_back(each.name + (each.access == api::Access::Write ? "  (reads and changes, " : "  (reads only, ") + formatTime(each.createdAt) + ")");
                list->getItems().setAll(lines);
                if (!lines.empty())
                    list->getSelectionModel()->select(std::clamp(index, 0, static_cast<int>(lines.size()) - 1));
            };
            auto name = std::make_shared<TextField>();
            name->setPromptText("What is the token for?");
            name->setPrefWidth(px(190));
            auto access = std::make_shared<ComboBox<std::string>>();
            access->getItems().addAll(std::vector<std::string>{"Reads only", "Reads and changes"});
            access->getSelectionModel()->select(0);
            auto make = std::make_shared<Button>("New token"), remove = std::make_shared<Button>("Remove");

            auto secret = std::make_shared<TextField>();
            secret->setEditable(false);
            HBox::setHgrow(secret, Priority::ALWAYS);
            auto copy = std::make_shared<Button>("Copy");
            copy->setOnAction([secret = secret.get()] {
                scene::input::ClipboardContent content;
                content.putString(secret->getText());
                scene::input::Clipboard::getSystemClipboard().setContent(content);
            });
            auto shown = std::make_shared<VBox>(4.0, std::make_shared<Label>("Copy the new token now. It is shown only this once, and it works after OK."), std::make_shared<HBox>(6.0, secret, copy));
            shown->setVisible(false);
            shown->setManaged(false);

            make->setOnAction([&tokens, fill, name = name.get(), access = access.get(), secret = secret.get(), shown = shown.get(), make = make.get()] {
                if (tokens.size() >= static_cast<std::size_t>(Settings::MOST_TOKENS))
                    return;
                auto [token, text] = api::newToken(name->getText(), access->getSelectionModel()->getSelectedIndex() == 1 ? api::Access::Write : api::Access::Read);
                tokens.push_back(std::move(token));
                name->clear();
                secret->setText(text);
                shown->setVisible(true);
                shown->setManaged(true);
                fill(static_cast<int>(tokens.size()) - 1);
                make->setDisable(tokens.size() >= static_cast<std::size_t>(Settings::MOST_TOKENS));
            });
            remove->setOnAction([&tokens, fill, list = list.get(), shown = shown.get(), make = make.get()] {
                const int index = list->getSelectionModel()->getSelectedIndex();
                if (index < 0 || index >= static_cast<int>(tokens.size()))
                    return;
                if (index == static_cast<int>(tokens.size()) - 1) // the one that is shown, if any
                {
                    shown->setVisible(false);
                    shown->setManaged(false);
                }
                tokens.erase(tokens.begin() + index);
                fill(index);
                make->setDisable(false);
            });
            fill(0);
            return std::make_shared<VBox>(8.0, list, std::make_shared<HBox>(6.0, name, access, make, spring(), remove), shown);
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
        auto updates = std::make_shared<CheckBox>("Look for a new version on GitHub once a day");
        updates->setSelected(before.updates);
        look->add(updates, 0, 13, 3, 1);
        auto webPictures = std::make_shared<CheckBox>("Load pictures from the web in the preview; their servers see your address then");
        webPictures->setSelected(before.webPictures);
        look->add(webPictures, 0, 14, 3, 1);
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

        // --- running code
        std::vector<code::Runner> runners = before.runners;
        const auto running = runnersPart(runners);

        // --- encrypted notes
        auto encryption = form();
        auto lockMinutes = std::make_shared<Spinner<int>>(0, 1440, before.lockMinutes);
        lockMinutes->setPrefWidth(px(90));
        lockMinutes->setEditable(true);
        encryption->add(std::make_shared<Label>("Lock after so many idle minutes (0: never)"), 0, 0);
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

        // --- the notes for other programs
        auto rest = std::make_shared<VBox>(10.0);
        rest->setPadding(Insets(14));
        auto apiOn = std::make_shared<CheckBox>("Let other programs on this computer use the notes (REST)");
        apiOn->setSelected(before.apiOn);
        auto apiPort = std::make_shared<Spinner<int>>(1024, 65535, before.apiPort);
        apiPort->setEditable(true);
        apiPort->setPrefWidth(px(100));
        auto portLine = std::make_shared<HBox>(8.0, std::make_shared<Label>("Port"), apiPort, styledLabel(host.apiState(), "dim small"));
        portLine->setAlignment(Pos::CENTER_LEFT);
        std::vector<api::Token> apiTokens = before.apiTokens;
        auto restNote = styledLabel("A program needs one of these tokens and gets the notes of the vault that is open, while Tree MD runs. Protected notes cannot be changed, and the texts of encrypted ones are not "
                                    "given away. Nothing is removed for good. Other computers cannot connect. docs/rest-api.md tells how to use it.", "dim small");
        restNote->setWrapText(true);
        restNote->setPrefWidth(px(520));
        rest->getChildren().addAll(apiOn, portLine, tokensPart(apiTokens), restNote);

        // --- Claude
        auto claude = form();
        auto key = std::make_shared<PasswordField>();
        key->setText(before.aiKey);
        key->setPromptText(before.aiKey.empty() && !before.effectiveAiKey().empty() ? "Taken from ANTHROPIC_API_KEY" : "sk-ant-…");
        key->setPrefColumnCount(34);
        auto model = aiModelBox(before.aiModel), effort = aiEffortBox(before.aiEffort);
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
        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("Appearance", look), std::make_shared<Tab>("Spelling", languages), std::make_shared<Tab>("History", history), std::make_shared<Tab>("Backups", backups), std::make_shared<Tab>("Encryption", encryption), std::make_shared<Tab>("Code", running), std::make_shared<Tab>("REST", rest), claudeTab);
        if (page == "Claude")
            pages->getSelectionModel()->select(claudeTab);
        pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        pages->setPrefWidth(px(610)); // all tabs beside each other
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
        after.updatesChecked = host.settings().updatesChecked; // it may have changed meanwhile
        after.sound = sound->isSelected();
        after.updates = updates->isSelected();
        after.webPictures = webPictures->isSelected();
        after.notifications = notifications->isSelected();
        after.editorFontSize = editorSize->getValue();
        after.previewFontSize = previewSize->getValue();
        after.historyMinutes = minutes->getValue();
        after.historyCount = count->getValue();
        after.lockMinutes = lockMinutes->getValue();
        after.runners = runners;
        after.apiOn = apiOn->isSelected();
        after.apiPort = apiPort->getValue();
        after.apiTokens = apiTokens;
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
