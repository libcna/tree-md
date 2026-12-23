#include <cstdio>

#include <CNAUI/scene/control/ColorPicker.hpp>
#include <CNAUI/scene/control/ComboBox.hpp>
#include <CNAUI/scene/control/PasswordField.hpp>
#include <CNAUI/scene/control/Spinner.hpp>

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
            spinner->setPrefWidth(80);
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
        std::array<std::shared_ptr<ColorPicker>, 6> colors;
        for (std::size_t i = 0; i < 6; ++i)
        {
            colors[i] = std::make_shared<ColorPicker>(Color::web(before.headingColors[i]));
            auto sample = std::make_shared<Label>("Heading " + std::to_string(i + 1));
            sample->setStyle("-fx-font-weight: bold;");
            sample->setTextFill(colors[i]->getValue());
            colors[i]->valueProperty().addListener([sample = sample.get()](const auto&, const Color&, const Color& color) { sample->setTextFill(color); });
            look->add(sample, 0, static_cast<int>(i));
            look->add(colors[i], 1, static_cast<int>(i));
        }
        auto defaults = std::make_shared<Button>("Default colours");
        defaults->setOnAction([colors] {
            for (std::size_t i = 0; i < 6; ++i)
                colors[i]->setValue(Color::web(Settings::DEFAULT_HEADING_COLORS[i]));
        });
        look->add(defaults, 1, 6);
        const auto editorSize = sizeSpinner(before.editorFontSize), previewSize = sizeSpinner(before.previewFontSize);
        look->add(std::make_shared<Label>("Size of letters in the source"), 0, 7);
        look->add(editorSize, 1, 7);
        look->add(std::make_shared<Label>("Size of letters in the preview"), 0, 8);
        look->add(previewSize, 1, 8);

        // --- the history of notes
        auto history = form();
        auto minutes = std::make_shared<Spinner<int>>(0, 24 * 60, before.historyMinutes), count = std::make_shared<Spinner<int>>(0, 1000, before.historyCount);
        for (const auto& spinner : {minutes, count})
        {
            spinner->setPrefWidth(90);
            spinner->setEditable(true);
        }
        history->add(std::make_shared<Label>("Keep an earlier state at most every … minutes"), 0, 0);
        history->add(minutes, 1, 0);
        history->add(std::make_shared<Label>("Earlier states of a note that are kept"), 0, 1);
        history->add(count, 1, 1);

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
        prompt->setPrefSize(360, 170);
        auto usual = std::make_shared<Button>("Default instructions");
        usual->setOnAction([prompt = prompt.get()] { prompt->setText(ai::CORRECTION_PROMPT); });
        auto note = styledLabel("The text that you select is sent to Anthropic when you use this. The key is kept in " + AppConfig::defaultFile().string() + ", which only you can read. "
                                "Its use is billed by Anthropic; models and effort differ in price.", "dim small");
        note->setWrapText(true);
        note->setPrefWidth(520);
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
        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("Appearance", look), std::make_shared<Tab>("History", history), claudeTab);
        if (page == "Claude")
            pages->getSelectionModel()->select(claudeTab);
        pages->setTabClosingPolicy(TabPane::TabClosingPolicy::UNAVAILABLE);
        pages->setPrefWidth(560);
        dialog.getDialogPane()->setContent(pages);
        if (wait(dialog) != ButtonType::OK)
            return;

        Settings after = before;
        for (std::size_t i = 0; i < 6; ++i)
            after.headingColors[i] = webColor(colors[i]->getValue());
        after.editorFontSize = editorSize->getValue();
        after.previewFontSize = previewSize->getValue();
        after.historyMinutes = minutes->getValue();
        after.historyCount = count->getValue();
        after.aiKey = trim(key->getText());
        if (const std::string chosen = trim(model->getEditor()->getText()); !chosen.empty())
            after.aiModel = chosen;
        after.aiEffort = effort->getValue();
        after.aiCorrectionPrompt = trim(prompt->getText()) == ai::CORRECTION_PROMPT ? std::string() : trim(prompt->getText());
        host.setSettings(after);
    }
}
