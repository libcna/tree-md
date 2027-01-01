#include "treemd/ui/EditorText.hpp"

#include <algorithm>
#include <utility>

#include <QInputMethodEvent>
#include <QMimeData>
#include <QTextBlock>
#include <QTextDocument>

#include "treemd/ui/Clipboard.hpp"

namespace treemd::ui
{
    namespace
    {
        /// Signs that begin a new paragraph in a document of Qt but none in a note, and what stands for them there: halves of
        /// pairs, which no text has by itself, see qs().
        constexpr std::pair<char16_t, char16_t> STAND_INS[] = {{0x2029, 0xDD29}, {0xFDD0, 0xDDD0}, {0xFDD1, 0xDDD1}};

        QString fromDocument(QString text)
        {
            text.replace(QChar::ParagraphSeparator, u'\n');
            if (!text.isValidUtf16())
                for (qsizetype at = 0; at < text.size(); ++at)
                    for (const auto& [sign, standIn] : STAND_INS)
                        if (text[at] == standIn && (at == 0 || !text[at - 1].isHighSurrogate()))
                            text[at] = sign;
            return text;
        }

        /// The text with the places of its document. QTextDocument::toPlainText() would make ordinary blanks of those that
        /// do not break a line.
        QString lettersOf(const QPlainTextEdit& editor) { return fromDocument(editor.document()->toRawText()); }

        /// @p text for the document of an editor, without signs of control.
        QString forDocument(std::string_view text)
        {
            std::string clean;
            clean.reserve(text.size());
            for (const char c : text)
                if (static_cast<unsigned char>(c) >= 0x20 ? c != 0x7F : c == '\n' || c == '\t')
                    clean += c;
            QString result = qs(clean);
            for (const auto& [sign, standIn] : STAND_INS)
                result.replace(QChar(sign), QChar(standIn));
            return result;
        }
    }

    std::string textOf(const QPlainTextEdit& editor) { return str(lettersOf(editor)); }
    std::string selectedTextOf(const QPlainTextEdit& editor) { return str(fromDocument(editor.textCursor().selectedText())); }
    void setText(QPlainTextEdit& editor, std::string_view text) { editor.setPlainText(forDocument(text)); }

    void PlainField::insertFromMimeData(const QMimeData* source)
    {
        const std::string text = textOf(*source);
        if (isReadOnly() || text.empty())
            return;
        endUndoStep(*this);
        textCursor().insertText(forDocument(text)); // takes away what is selected
        ensureCursorVisible();
        endUndoStep(*this);
    }

    void PlainField::inputMethodEvent(QInputMethodEvent* event)
    {
        QInputMethodEvent fitting(event->preeditString(), event->attributes());
        fitting.setCommitString(forDocument(str(event->commitString())), event->replacementStart(), event->replacementLength());
        QPlainTextEdit::inputMethodEvent(&fitting);
        event->setAccepted(fitting.isAccepted());
    }

    QMimeData* PlainField::createMimeDataFromSelection() const
    {
        auto* const copied = new QMimeData;
        copied->setText(qs(selectedTextOf(*this)));
        return copied;
    }

    int byteAt(const QPlainTextEdit& editor, int place) { return static_cast<int>(byteOf(lettersOf(editor), place)); }
    int caretOf(const QPlainTextEdit& editor) { return byteAt(editor, editor.textCursor().position()); }

    TextRange selectionOf(const QPlainTextEdit& editor)
    {
        const QTextCursor cursor = editor.textCursor();
        const QString text = lettersOf(editor);
        const int start = static_cast<int>(byteOf(text, cursor.selectionStart()));
        return {start, start + static_cast<int>(byteOf(QStringView(text).mid(cursor.selectionStart()), cursor.selectionEnd() - cursor.selectionStart()))};
    }

    void selectRange(QPlainTextEdit& editor, int anchor, int caret)
    {
        const std::string text = textOf(editor);
        const auto placeAt = [&text](int byte) { return static_cast<int>(placeOf(text, static_cast<std::size_t>(std::max(0, byte)))); };
        QTextCursor cursor = editor.textCursor();
        cursor.setPosition(placeAt(anchor));
        cursor.setPosition(placeAt(caret), QTextCursor::KeepAnchor);
        editor.setTextCursor(cursor);
    }

    void replaceRange(QPlainTextEdit& editor, int start, int end, std::string_view text)
    {
        const std::string whole = textOf(editor);
        PlaceFinder places(whole);
        QTextCursor cursor(editor.document());
        cursor.setPosition(places.at(static_cast<std::size_t>(start)));
        cursor.setPosition(places.at(static_cast<std::size_t>(end)), QTextCursor::KeepAnchor);
        endUndoStep(editor);
        cursor.beginEditBlock();
        cursor.insertText(forDocument(text)); // takes away what is selected
        cursor.endEditBlock();
        endUndoStep(editor);
    }

    void endUndoStep(QPlainTextEdit& editor)
    {
        // QTextDocument joins what is typed to the step before it, but not beyond the point where the text was saved.
        editor.document()->setModified(false);
    }

    int PlaceFinder::at(std::size_t byte)
    {
        if (byte < byte_)
            byte_ = 0, place_ = 0;
        while (byte_ < std::min(byte, text_.size()))
        {
            const Letter letter = letterAt(text_, byte_);
            byte_ += static_cast<std::size_t>(letter.bytes);
            place_ += letter.units;
        }
        return place_;
    }
}
