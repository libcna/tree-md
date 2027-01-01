// The text of an editor as the core wants it: the core has UTF-8 and counts bytes, the editor counts units of UTF-16.
// Nobody else takes a text out of an editor or puts one in: QPlainTextEdit::toPlainText() and setPlainText() change some signs.
#pragma once

#include <string>
#include <string_view>

#include <QPlainTextEdit>

namespace treemd::ui
{
    /// What is selected, as bytes; the caret alone if both are the same.
    struct TextRange
    {
        int start = 0, end = 0;
        [[nodiscard]] int length() const { return end - start; }
    };

    /// The text, letter for letter.
    [[nodiscard]] std::string textOf(const QPlainTextEdit& editor);
    [[nodiscard]] std::string selectedTextOf(const QPlainTextEdit& editor);
    /// Gives the editor another text and an empty history. Signs of control are left out.
    void setText(QPlainTextEdit& editor, std::string_view text);
    /// The byte that belongs to a place in the editor.
    [[nodiscard]] int byteAt(const QPlainTextEdit& editor, int place);
    [[nodiscard]] int caretOf(const QPlainTextEdit& editor);
    [[nodiscard]] TextRange selectionOf(const QPlainTextEdit& editor);
    void selectRange(QPlainTextEdit& editor, int anchor, int caret);
    /// Replaces a part of the text as one step that can be undone. The caret stays where it is.
    void replaceRange(QPlainTextEdit& editor, int start, int end, std::string_view text);
    /// What is typed from now on is undone by itself, not together with what was done before.
    void endUndoStep(QPlainTextEdit& editor);

    /// A field of several lines. What is copied and pasted there is the text itself, too, and so is what an input method writes.
    class PlainField : public QPlainTextEdit
    {
    protected:
        void inputMethodEvent(QInputMethodEvent* event) override;
        void insertFromMimeData(const QMimeData* source) override;
        [[nodiscard]] QMimeData* createMimeDataFromSelection() const override;
    };

    /// Finds the places in the editor for bytes of its text. It is quick if they come in ascending order.
    class PlaceFinder
    {
    public:
        explicit PlaceFinder(std::string_view text) : text_(text) {}
        [[nodiscard]] int at(std::size_t byte);

    private:
        std::string_view text_;
        std::size_t byte_ = 0;
        int place_ = 0;
    };
}
