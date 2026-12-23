#include <cstdio>

#include <CNAUI/scene/control/ColorPicker.hpp>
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

    void showSettings(Host& host)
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

        auto pages = std::make_shared<TabPane>(std::make_shared<Tab>("Appearance", look));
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
        host.setSettings(after);
    }
}
