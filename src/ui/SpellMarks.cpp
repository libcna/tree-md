#include "ui/SpellMarks.hpp"

#include <CNAUI/scene/control/skin/TextAreaSkin.hpp>
#include <CNAUI/scene/shape/LineTo.hpp>
#include <CNAUI/scene/shape/MoveTo.hpp>
#include <CNAUI/scene/shape/Path.hpp>

namespace treemd::ui
{
    using scene::control::skin::TextAreaSkin;

    SpellMarks::SpellMarks(Host& host, TextArea& editor, std::function<void()> paste) : host_(host), editor_(editor), paste_(std::move(paste)), lines_(std::make_shared<scene::shape::Path>()), menu_(std::make_shared<ContextMenu>())
    {
        setMouseTransparent(true);
        lines_->setManaged(false);
        lines_->getStyleClass().add("spell-lines");
        lines_->setStroke(Color::web("#e5484d"));
        lines_->setStrokeWidth(1);
        lines_->setFill(nullptr);
        getChildren().add(lines_);
        const auto changed = [this, alive = lifetime()](const auto&, const auto&, const auto&) {
            if (!alive.expired())
                ask();
        };
        editor.textProperty().addListener(changed);
        editor.caretPositionProperty().addListener(changed);
        editor.focusedProperty().addListener(changed);
        editor.scrollTopProperty().addListener(changed);
        editor.widthProperty().addListener(changed);
        editor.heightProperty().addListener(changed);
        editor.addEventFilter(scene::input::ContextMenuEvent::CONTEXT_MENU_REQUESTED, [this, alive = lifetime()](scene::input::ContextMenuEvent& event) {
            const auto skin = std::dynamic_pointer_cast<TextAreaSkin>(editor_.getSkin());
            if (alive.expired() || !skin)
                return;
            const auto at = editor_.sceneToLocal(event.getSceneX(), event.getSceneY());
            showMenu(mistakeAt(static_cast<std::size_t>(std::max(0, skin->getIndex(at.getX(), at.getY()).getCharIndex()))), event.getScreenX(), event.getScreenY());
            event.consume();
        });
    }

    void SpellMarks::setOn(bool on)
    {
        on_ = on;
        ask();
    }

    void SpellMarks::ask()
    {
        if (std::exchange(asked_, true))
            return;
        later([this] {
            asked_ = false;
            update();
        });
    }

    std::string SpellMarks::wordAt(const WordPlace& place) const { return editor_.getText().substr(place.at, place.length); }

    void SpellMarks::update()
    {
        std::vector<scene::shape::PathElementPtr> elements;
        const auto skin = std::dynamic_pointer_cast<TextAreaSkin>(editor_.getSkin());
        Spelling& spelling = host_.spelling();
        const double width = editor_.getWidth(), height = editor_.getHeight();
        if (on_ && skin && spelling.isActive() && editor_.getScene() != nullptr && width > 0 && height > 0)
        {
            const std::string text = editor_.getText();
            const auto first = static_cast<std::size_t>(std::max(0, skin->getIndex(0, 0).getCharIndex()));
            const auto last = static_cast<std::size_t>(std::max(0, skin->getIndex(width, height).getCharIndex()));
            const auto caret = static_cast<std::size_t>(std::max(0, editor_.getCaretPosition()));
            for (const auto& place : wordsToCheck(text))
            {
                const std::size_t end = place.at + place.length;
                if (end < first)
                    continue;
                if (place.at > last)
                    break;
                // Not while it is being written.
                if ((editor_.isFocused() && caret == end) || spelling.isRight(text.substr(place.at, place.length)))
                    continue;
                std::size_t lastLetter = end - 1;
                while (lastLetter > place.at && (static_cast<unsigned char>(text[lastLetter]) & 0xC0) == 0x80)
                    --lastLetter;
                const auto from = skin->getCharacterBounds(static_cast<int>(place.at)), to = skin->getCharacterBounds(static_cast<int>(lastLetter));
                const double y = from.getMaxY() - 1;
                if (y < 2 || y > height - 2 || to.getMinY() > from.getMinY() + 1 || from.getMinX() < 0 || to.getMaxX() > width)
                    continue; // not in sight, or a word that is longer than the line
                elements.push_back(std::make_shared<scene::shape::MoveTo>(from.getMinX(), y));
                bool up = true;
                for (double x = from.getMinX() + 2; x < to.getMaxX() + 1; x += 2, up = !up)
                    elements.push_back(std::make_shared<scene::shape::LineTo>(x, up ? y - 1.6 : y));
            }
        }
        if (elements.empty() && lines_->getElements().size() == 0)
            return;
        lines_->getElements().setAll(elements);
    }

    std::optional<WordPlace> SpellMarks::mistakeAt(std::size_t place)
    {
        if (!on_ || !host_.spelling().isActive())
            return std::nullopt;
        for (const auto& each : wordsToCheck(editor_.getText()))
            if (each.at <= place && place < each.at + each.length)
                return host_.spelling().isRight(wordAt(each)) ? std::nullopt : std::optional(each);
        return std::nullopt;
    }

    bool SpellMarks::next()
    {
        if (!on_ || !host_.spelling().isActive())
            return false;
        const std::string text = editor_.getText();
        const auto words = wordsToCheck(text);
        const auto from = static_cast<std::size_t>(editor_.getSelection().getEnd());
        const auto begin = std::ranges::partition_point(words, [&](const auto& each) { return each.at < from; }) - words.begin();
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            const auto& each = words[(static_cast<std::size_t>(begin) + i) % words.size()]; // from the beginning again
            if (host_.spelling().isRight(text.substr(each.at, each.length)))
                continue;
            editor_.requestFocus();
            editor_.selectRange(static_cast<int>(each.at), static_cast<int>(each.at + each.length));
            later([this, each] { // when the word is in sight
                const auto skin = std::dynamic_pointer_cast<TextAreaSkin>(editor_.getSkin());
                if (!skin || editor_.getScene() == nullptr || each.at + each.length > editor_.getText().size())
                    return;
                const auto bounds = skin->getCharacterBounds(static_cast<int>(each.at));
                const auto below = editor_.localToScreen(bounds.getMinX(), bounds.getMaxY() + 3);
                showMenu(each, below.getX(), below.getY());
            });
            return true;
        }
        return false;
    }

    void SpellMarks::showMenu(const std::optional<WordPlace>& mistake, double screenX, double screenY)
    {
        menu_->hide();
        std::vector<MenuItemPtr> items;
        const auto item = [&items](const std::string& text, std::function<void()> action, bool enabled = true) {
            auto made = std::make_shared<MenuItem>(text);
            made->setMnemonicParsing(false);
            made->setOnAction(std::move(action));
            made->setDisable(!enabled);
            items.push_back(made);
        };
        if (mistake)
        {
            const std::string word = wordAt(*mistake);
            const auto suggestions = host_.spelling().suggestions(word);
            for (const auto& each : suggestions)
                item(each, [this, place = *mistake, word, each] {
                    if (editor_.isEditable() && editor_.getText().compare(place.at, place.length, word) == 0)
                        editor_.replaceText(static_cast<int>(place.at), static_cast<int>(place.at + place.length), each);
                });
            if (suggestions.empty())
                item("No suggestion", [] {}, false);
            items.push_back(std::make_shared<SeparatorMenuItem>());
            item("Add '" + word + "' to the dictionary", [this, word] {
                try
                {
                    host_.spelling().learn(word);
                }
                catch (const std::exception& error)
                {
                    host_.showStatus(error.what());
                }
                ask();
            });
            items.push_back(std::make_shared<SeparatorMenuItem>());
        }
        const bool selected = editor_.getSelection().getLength() > 0, editable = editor_.isEditable();
        item("Cut", [this] { editor_.cut(); }, selected && editable);
        item("Copy", [this] { editor_.copy(); }, selected);
        item("Paste", [this] { paste_(); }, editable);
        item("Paste as plain text", [this] { editor_.paste(); }, editable);
        item("Select all", [this] { editor_.selectAll(); });
        menu_->getItems().setAll(items);
        menu_->show(editor_, screenX, screenY);
    }
}
