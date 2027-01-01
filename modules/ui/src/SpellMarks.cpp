#include "treemd/ui/SpellMarks.hpp"

#include <algorithm>
#include <utility>

#include <QMenu>
#include <QPlainTextEdit>
#include <QScrollBar>
#include <QTextBlock>

#include "treemd/ui/EditorText.hpp"

namespace treemd::ui
{
    SpellMarks::SpellMarks(Host& host, QPlainTextEdit& editor, std::function<void()> paste) : QObject(&editor), host_(host), editor_(editor), paste_(std::move(paste)), menu_(new QMenu(&editor))
    {
        connect(&editor, &QPlainTextEdit::textChanged, this, &SpellMarks::ask);
        connect(&editor, &QPlainTextEdit::cursorPositionChanged, this, &SpellMarks::ask);
        connect(editor.verticalScrollBar(), &QScrollBar::valueChanged, this, &SpellMarks::ask);
        editor.installEventFilter(this);
        editor.setContextMenuPolicy(Qt::CustomContextMenu);
        connect(&editor, &QWidget::customContextMenuRequested, this, [this](QPoint at) {
            QTextCursor place = editor_.cursorForPosition(at);
            if (!place.atBlockStart() && editor_.cursorRect(place).left() > at.x())
                place.movePosition(QTextCursor::PreviousCharacter); // the letter below the pointer, not the gap next to it
            showMenu(mistakeAt(static_cast<std::size_t>(byteAt(editor_, place.position()))), editor_.viewport()->mapToGlobal(at));
        });
    }

    bool SpellMarks::eventFilter(QObject*, QEvent* event)
    {
        if (event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut || event->type() == QEvent::Resize || event->type() == QEvent::Show)
            ask();
        return false;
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
        later(this, [this] {
            asked_ = false;
            update();
        });
    }

    std::string SpellMarks::wordAt(const WordPlace& place) const { return textOf(editor_).substr(place.at, place.length); }

    void SpellMarks::update()
    {
        using treemd::core::Spelling;
        
        QList<QTextEdit::ExtraSelection> marks;
        Spelling& spelling = host_.spelling();
        if (on_ && spelling.isActive() && editor_.isVisible())
        {
            const QRect shown = editor_.viewport()->rect();
            const int first = editor_.cursorForPosition(shown.topLeft()).position(), last = editor_.cursorForPosition(shown.bottomRight()).position();
            const int caret = editor_.hasFocus() ? editor_.textCursor().position() : -1;
            const std::string text = textOf(editor_);
            PlaceFinder places(text);
            for (const auto& place : core::wordsToCheck(text))
            {
                const int from = places.at(place.at), to = places.at(place.at + place.length);
                if (to < first)
                    continue;
                if (from > last)
                    break;
                // Not while it is being written.
                if (caret == to || spelling.isRight(text.substr(place.at, place.length)))
                    continue;
                QTextEdit::ExtraSelection mark;
                mark.cursor = QTextCursor(editor_.document());
                mark.cursor.setPosition(from);
                mark.cursor.setPosition(to, QTextCursor::KeepAnchor);
                mark.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
                mark.format.setUnderlineColor(QColor("#e5484d"));
                marks.push_back(mark);
            }
        }
        if (!marks.empty() || !editor_.extraSelections().empty())
            editor_.setExtraSelections(marks);
    }

    std::optional<WordPlace> SpellMarks::mistakeAt(std::size_t place)
    {
        if (!on_ || !host_.spelling().isActive())
            return std::nullopt;
        for (const auto& each : core::wordsToCheck(textOf(editor_)))
            if (each.at <= place && place < each.at + each.length)
                return host_.spelling().isRight(wordAt(each)) ? std::nullopt : std::optional(each);
        return std::nullopt;
    }

    bool SpellMarks::next()
    {
        if (!on_ || !host_.spelling().isActive())
            return false;
        const std::string text = textOf(editor_);
        const auto words = core::wordsToCheck(text);
        const auto from = static_cast<std::size_t>(selectionOf(editor_).end);
        const auto begin = std::ranges::partition_point(words, [&](const auto& each) { return each.at < from; }) - words.begin();
        for (std::size_t i = 0; i < words.size(); ++i)
        {
            const auto& each = words[(static_cast<std::size_t>(begin) + i) % words.size()]; // from the beginning again
            if (host_.spelling().isRight(text.substr(each.at, each.length)))
                continue;
            editor_.setFocus();
            selectRange(editor_, static_cast<int>(each.at), static_cast<int>(each.at + each.length));
            later(this, [this, each] { // when the word is in sight
                const std::string now = textOf(editor_);
                if (!editor_.isVisible() || each.at + each.length > now.size())
                    return;
                QTextCursor word(editor_.document());
                word.setPosition(PlaceFinder(now).at(each.at));
                showMenu(each, editor_.viewport()->mapToGlobal(editor_.cursorRect(word).bottomLeft() + QPoint(0, 4)));
            });
            return true;
        }
        return false;
    }

    void SpellMarks::showMenu(const std::optional<WordPlace>& mistake, QPoint screen)
    {
        menu_->hide();
        menu_->clear();
        const auto item = [this](const std::string& text, std::function<void()> action, bool isEnabled = true) { menu_->addAction(plain(text), this, std::move(action))->setEnabled(isEnabled); };
        if (mistake)
        {
            const std::string word = wordAt(*mistake);
            const auto suggestions = host_.spelling().suggestions(word);
            for (const auto& each : suggestions)
                item(each, [this, place = *mistake, word, each] {
                    if (editor_.isReadOnly() || wordAt(place) != word)
                        return;
                    replaceRange(editor_, static_cast<int>(place.at), static_cast<int>(place.at + place.length), each);
                    const int end = static_cast<int>(place.at + each.size());
                    selectRange(editor_, end, end);
                });
            if (suggestions.empty())
                item("No suggestion", [] {}, false);
            menu_->addSeparator();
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
            menu_->addSeparator();
        }
        const bool isSelected = editor_.textCursor().hasSelection(), isEditable = !editor_.isReadOnly();
        item("Cut", [this] { editor_.cut(); }, isSelected && isEditable);
        item("Copy", [this] { editor_.copy(); }, isSelected);
        item("Paste", [this] { paste_(); }, isEditable);
        item("Paste as plain text", [this] { editor_.paste(); }, isEditable);
        item("Select all", [this] { editor_.selectAll(); });
        menu_->popup(screen);
    }
}
