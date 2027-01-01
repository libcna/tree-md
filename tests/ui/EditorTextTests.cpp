// Texts stay what they are, letter for letter, on their way into the fields, through the clipboard and back.
#include <QClipboard>

#include "WindowFixture.hpp"
#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/EditorText.hpp"

using namespace treemd;
using namespace treemd::test;

namespace
{
    /// What Qt would change by itself: the mark at the beginning, separators, a blank that does not break, signs of its own.
    const std::string SPECIAL = "\uFEFFa\u2029b\u2028c\u00A0d\uFDD0e\uFDD1f\uFFFCg\u00ADh\uFFFDi\U0001F345j";
    /// Bytes that are no UTF-8: alone, a letter that ends too early, a longer form, half of a pair, and one that is cut off.
    const std::string BROKEN = "k\xFFl\xE2\x28m\xC0\x80n\xED\xA0\x80o\x80p\xF0\x9F\x8D";

    class TextTest : public WindowTest
    {
    protected:
        /// Another program offers files, and no text, as some file managers do.
        void copyFiles(const std::vector<std::filesystem::path>& files)
        {
            QList<QUrl> addresses;
            for (const auto& file : files)
                addresses.push_back(QUrl::fromLocalFile(qs(file.string())));
            auto* const content = new QMimeData;
            content->setUrls(addresses);
            QApplication::clipboard()->setMimeData(content);
            pasted = readClipboard();
        }
    };
}

TEST(Texts, ComeBackFromQtAsTheyWere)
{
    for (const std::string& text : {std::string(), std::string("plain"), SPECIAL, BROKEN, SPECIAL + BROKEN + SPECIAL, std::string("\uFEFF"), std::string("\uFEFF\uFEFFa"), std::string("\xFF\uFEFF")})
    {
        const QString letters = qs(text);
        EXPECT_EQ(str(letters), text);
        EXPECT_EQ(byteOf(letters, letters.size()), text.size());
        EXPECT_EQ(placeOf(text, text.size()), letters.size());
        for (qsizetype place = 1; place < letters.size(); ++place)
        {
            const bool isInside = letters[place - 1].isHighSurrogate() && letters[place].isLowSurrogate(); // of a letter
            EXPECT_EQ(placeOf(text, byteOf(letters, place)), isInside ? place + 1 : place);
        }
    }
}

TEST_F(TextTest, WhatIsNotEditedStaysByteForByte)
{
    const std::string before = SPECIAL + "\n" + BROKEN + "\n\nend";
    const Id id = add("A", before);
    show(id);
    append("!");
    key(Qt::Key_S, ctrl());
    EXPECT_EQ(store().note(id)->content, before + "!");

    // What the tool bar does counts bytes.
    const std::string now = before + "!";
    const std::size_t at = now.find("end");
    QTextCursor cursor = editor()->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.movePosition(QTextCursor::Left);
    cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, 3);
    editor()->setTextCursor(cursor);
    EXPECT_EQ(selectionOf(*editor()).start, static_cast<int>(at));
    key(Qt::Key_B, ctrl());
    key(Qt::Key_S, ctrl());
    EXPECT_EQ(store().note(id)->content, before.substr(0, at) + "**end**!");
}

TEST_F(TextTest, ACopiedFileIsAttachedAlsoIfThereIsNoTextOfIt)
{
    const auto file = directory / "list.txt";
    std::ofstream(file) << "a list";
    const Id id = add("A", "see ");
    show(id);
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    copyFiles({file});
    EXPECT_EQ(clipboardText(), "") << "Qt would give the address of the file";
    key(Qt::Key_V, ctrl(true));
    EXPECT_EQ(source(), "see ") << "there is no plain text";
    key(Qt::Key_V, ctrl());
    EXPECT_EQ(source(), "see ![[list.txt]]");
    ASSERT_EQ(store().attachments(id).size(), 1u);
    EXPECT_EQ(store().attachments(id)[0].fileName, "list.txt");
}

TEST_F(TextTest, WhatIsPastedHasItsSeparatorsButNoSignsOfControl)
{
    const Id id = add("A");
    show(id);
    editor()->setFocus();
    QApplication::clipboard()->setText(QString::fromUtf8("x\r\ny\x01w\u2029v\uFDD0u\u00A0t"));
    key(Qt::Key_V, ctrl(true));
    EXPECT_EQ(source(), "x\nyw\u2029v\uFDD0u\u00A0t");
    key(Qt::Key_A, ctrl());
    key(Qt::Key_C, ctrl());
    EXPECT_EQ(clipboardText(), "x\nyw\u2029v\uFDD0u\u00A0t");
}

TEST_F(TextTest, WhatAnotherProgramCopiedIsPastedByteForByte)
{
    const Id id = add("A");
    show(id);
    editor()->setFocus();
    // They give bytes, while a copy of our own is a QString.
    for (const char* type : {"text/plain", "text/plain;charset=utf-8"})
        for (const std::string& text : {std::string("\uFEFFx\u2029y"), std::string("\uFEFF\uFEFFx"), SPECIAL + BROKEN})
        {
            auto* const content = new QMimeData;
            content->setData(type, QByteArray::fromStdString(text));
            QApplication::clipboard()->setMimeData(content);
            EXPECT_EQ(clipboardText(), text) << type;
            key(Qt::Key_A, ctrl());
            key(Qt::Key_V, ctrl(true));
            key(Qt::Key_S, ctrl());
            EXPECT_EQ(store().note(id)->content, text) << type;
        }
    copyToClipboard(SPECIAL + BROKEN);
    EXPECT_EQ(clipboardText(), SPECIAL + BROKEN);
}

TEST_F(TextTest, WhatAnInputMethodWritesStaysAsItIs)
{
    const Id id = add("A", "one ");
    show(id);
    editor()->setFocus();
    editor()->moveCursor(QTextCursor::End);
    QInputMethodEvent compose("al", {});
    QApplication::sendEvent(editor(), &compose);
    EXPECT_EQ(source(), "one ") << "it is not written yet";
    QInputMethodEvent commit;
    commit.setCommitString(QString::fromUtf8("alpha\u2029be\u0001ta\uFDD0"));
    QApplication::sendEvent(editor(), &commit);
    key(Qt::Key_S, ctrl());
    EXPECT_EQ(store().note(id)->content, "one alpha\u2029beta\uFDD0");
    // It may also replace what stands before the caret.
    QInputMethodEvent replace;
    replace.setCommitString("!", -1, 1);
    QApplication::sendEvent(editor(), &replace);
    EXPECT_EQ(source(), "one alpha\u2029beta!");
}

TEST_F(TextTest, FieldsOfDialogsKeepTheirTextsToo)
{
    Task task;
    task.treeId = store().trees().front().id;
    task.title = "Water";
    task.description = "10\u00A0l\u2029a day\nand " + SPECIAL;
    answerWith("Create");
    const auto kept = dialogs::editTask(*window, task);
    ASSERT_TRUE(kept);
    EXPECT_EQ(kept->description, task.description);
}
