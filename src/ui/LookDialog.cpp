#include <CNAUI/scene/image/Image.hpp>
#include <CNAUI/scene/image/ImageView.hpp>

#include "ui/Dialogs.hpp"
#include "ui/Emoji.hpp"
#include "ui/NoteLook.hpp"

namespace treemd::ui
{
    const std::vector<std::pair<std::string, std::string>>& noteColors()
    {
        static const std::vector<std::pair<std::string, std::string>> colors{{"red", "#e5484d"},  {"orange", "#f0803c"}, {"yellow", "#e8b90a"}, {"green", "#3fa45b"}, {"teal", "#1fa3a3"},
                                                                             {"blue", "#3b82e6"}, {"purple", "#8e5bd8"}, {"pink", "#e0569b"},   {"brown", "#9a6a43"}, {"grey", "#8a919c"}};
        return colors;
    }

    std::optional<std::string> noteColor(const std::string& text)
    {
        const std::string name = foldCase(trim(text));
        for (const auto& [known, value] : noteColors())
            if (known == name || (known == "grey" && name == "gray"))
                return value;
        if (name.size() != 7 || name[0] != '#' || name.find_first_not_of("0123456789abcdef", 1) != std::string::npos)
            return std::nullopt;
        return name;
    }

    bool isNoteIcon(const std::string& text)
    {
        int letters = 0;
        for (std::size_t at = 0; at < text.size(); at += static_cast<std::size_t>(utf8Length(text, at)))
            ++letters;
        return letters > 0 && letters <= 8 && splitEmoji(text).size() == 1 && (splitEmoji(text).front().emoji || letters <= 2);
    }

    NodePtr noteMark(const std::string& icon, const std::string& color)
    {
        auto mark = std::make_shared<HBox>(4.0);
        mark->setAlignment(Pos::CENTER);
        if (const auto wanted = noteColor(color))
        {
            auto dot = std::make_shared<Region>();
            const double size = px(9);
            dot->setMinSize(size, size);
            dot->setPrefSize(size, size);
            dot->setMaxSize(size, size);
            dot->setStyle("-fx-background-radius: 9; -fx-background-color: " + *wanted + ";");
            mark->getChildren().add(dot);
        }
        if (const std::string shown = trim(icon); isNoteIcon(shown))
        {
            if (const auto picture = emojiPicture(shown))
            {
                auto view = std::make_shared<scene::image::ImageView>(picture);
                view->setPreserveRatio(true);
                view->setFitWidth(px(15));
                mark->getChildren().add(view);
            }
            else
                mark->getChildren().add(std::make_shared<Label>(shown));
        }
        return mark->getChildren().isEmpty() ? nullptr : mark;
    }
}

namespace treemd::ui::dialogs
{
    std::optional<NoteLook> chooseLook(Host& host, const std::string& title, const NoteLook& present)
    {
        Dialog<ButtonType> dialog;
        dialog.initOwner(owner(host));
        dialog.setTitle("Icon and colour");
        dialog.setHeaderText("How shall the tree show '" + title + "'?");
        const ButtonType accept("OK", ButtonBar::ButtonData::OK_DONE);
        dialog.getDialogPane()->getButtonTypes().addAll(std::vector<ButtonType>{accept, ButtonType::CANCEL});

        auto icon = std::make_shared<TextField>(present.icon);
        icon->setPromptText("An emoji, or nothing");
        auto color = std::make_shared<TextField>(present.color);
        color->setPromptText("A name, #rrggbb, or nothing");
        auto sample = std::make_shared<HBox>(6.0);
        sample->setAlignment(Pos::CENTER_LEFT);
        sample->setMinHeight(px(24));
        const auto show = [=, sample = sample.get(), icon = icon.get(), color = color.get()] {
            std::vector<NodePtr> parts;
            if (const auto mark = noteMark(icon->getText(), color->getText()))
                parts.push_back(mark);
            parts.push_back(std::make_shared<Label>(title));
            const bool wrongIcon = !trim(icon->getText()).empty() && !isNoteIcon(trim(icon->getText())), wrongColor = !trim(color->getText()).empty() && !noteColor(color->getText());
            if (wrongIcon || wrongColor)
                parts.push_back(styledLabel(wrongIcon ? "The icon is one emoji, or one or two letters." : "This colour is not known.", "dim"));
            sample->getChildren().setAll(parts);
        };
        icon->textProperty().addListener([show](const auto&, const std::string&, const std::string&) { show(); });
        color->textProperty().addListener([show](const auto&, const std::string&, const std::string&) { show(); });
        show();

        auto icons = std::make_shared<FlowPane>();
        icons->setHgap(2);
        icons->setVgap(2);
        icons->setPrefWrapLength(px(420));
        for (const char* each : {"📁", "📌", "⭐", "❗", "❓", "✅", "🚧", "🔥", "💡", "📅", "📖", "📝", "📚", "🎓", "💼", "🏠", "👪", "👤", "❤️", "🎂", "💰", "🛒", "🧾", "🏦", "🚗", "✈️", "🗺️", "⛰️",
                                 "🍽️", "☕", "🎵", "🎬", "🎮", "⚽", "💊", "🩺", "🐾", "🌱", "💻", "🐛", "🔧", "⚙️", "🔒", "🌍", "✉️", "📞"})
        {
            auto button = std::make_shared<Button>();
            button->getStyleClass().add("tool-button");
            button->setFocusTraversable(false);
            button->setAccessibleText(each);
            if (const auto mark = noteMark(each, {}))
                button->setGraphic(mark);
            button->setOnAction([field = icon.get(), each] { field->setText(each); });
            icons->getChildren().add(button);
        }
        auto colors = std::make_shared<HBox>(2.0);
        for (const auto& [name, value] : noteColors())
        {
            auto button = std::make_shared<Button>();
            button->getStyleClass().add("tool-button");
            button->setFocusTraversable(false);
            button->setAccessibleText(name);
            button->setTooltip(std::make_shared<Tooltip>(name));
            button->setGraphic(noteMark({}, name));
            button->setOnAction([field = color.get(), name] { field->setText(name); });
            colors->getChildren().add(button);
        }
        const auto line = [](const std::string& name, const std::shared_ptr<TextField>& field) {
            auto none = std::make_shared<Button>("None");
            none->setOnAction([field = field.get()] { field->clear(); });
            HBox::setHgrow(field, Priority::ALWAYS);
            auto label = std::make_shared<Label>(name);
            label->setMinWidth(px(56));
            auto row = std::make_shared<HBox>(8.0, label, field, none);
            row->setAlignment(Pos::CENTER_LEFT);
            return row;
        };
        dialog.getDialogPane()->setContent(std::make_shared<VBox>(8.0, sample, line("Icon", icon), icons, line("Colour", color), colors, styledLabel("They are kept as the properties 'icon' and 'color' of the note.", "dim")));
        if (wait(dialog) != accept)
            return std::nullopt;
        return NoteLook{trim(icon->getText()), trim(color->getText())};
    }
}
