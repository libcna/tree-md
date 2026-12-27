#include "ui/EditorText.hpp"

#include <algorithm>

#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextDocument>

#include "ui/Ui.hpp"

namespace treemd::ui
{
    namespace
    {
        /// The text with the places of its document. QTextDocument::toPlainText() would make ordinary blanks of those that
        /// do not break a line.
        QString lettersOf(const QPlainTextEdit& editor) { return editor.document()->toRawText().replace(QChar::ParagraphSeparator, u'\n'); }
    }

    std::string textOf(const QPlainTextEdit& editor) { return str(lettersOf(editor)); }

    void setText(QPlainTextEdit& editor, std::string_view text)
    {
        std::string clean;
        clean.reserve(text.size());
        for (const char c : text)
            if (static_cast<unsigned char>(c) >= 0x20 ? c != 0x7F : c == '\n' || c == '\t')
                clean += c;
        editor.setPlainText(qs(clean));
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
        cursor.insertText(qs(text)); // takes away what is selected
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
        byte = std::min(byte, text_.size());
        place_ += static_cast<int>(placeOf(text_.substr(byte_), byte - byte_));
        byte_ = byte;
        return place_;
    }
}
