#include "WindowFixture.hpp"

#include <QClipboard>
#include <QTextTable>

#include "treemd/ui/Clipboard.hpp"
#include "treemd/ui/Pickers.hpp"
#include "treemd/ui/PictureViewer.hpp"

using namespace treemd;
using namespace treemd::test;

namespace
{
    /// Two by one pixels, red and blue.
    const std::string BITMAP = std::string("BM\x3E\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x02\0\0\0\x01\0\0\0\x01\0\x18\0\0\0\0\0\x08\0\0\0", 38) + std::string(16, '\0') + std::string("\0\0\xFF\xFF\0\0\0\0", 8);
    const std::string DRAWING = "<svg xmlns='http://www.w3.org/2000/svg' width='120' height='60'><rect width='120' height='60' fill='red'/></svg>";

    class ViewTest : public WindowTest
    {
    protected:
        [[nodiscard]] MarkdownView* view() const { return preview(); }

        /// The left or the right end of what shows this text, in the page.
        [[nodiscard]] QPoint beginOf(const std::string& text) const { return endOf(text, false); }
        [[nodiscard]] QPoint endOf(const std::string& text, bool right = true) const
        {
            const Shown shown = find(view(), text);
            if (!shown)
            {
                ADD_FAILURE() << "nothing shows '" << text << "'";
                return {};
            }
            return {right ? shown.box.right() - 1 : shown.box.left() + 1, shown.center().y()};
        }
        /// The place of a letter in a piece of text that may take several lines; the last one is -1.
        [[nodiscard]] QRect letterOf(const std::string& text, int letter) const
        {
            for (QTextBlock block = view()->document()->begin(); block.isValid(); block = block.next())
                for (auto piece = block.begin(); !piece.atEnd(); ++piece)
                    if (piece.fragment().text() == qs(text))
                    {
                        QTextCursor cursor(view()->document());
                        cursor.setPosition(piece.fragment().position() + (letter < 0 ? piece.fragment().length() + letter : letter));
                        const QRect left = view()->cursorRect(cursor);
                        cursor.movePosition(QTextCursor::NextCharacter);
                        const QRect right = view()->cursorRect(cursor);
                        return left.top() == right.top() ? left.united(right) : left;
                    }
            ADD_FAILURE() << "nothing shows '" << text << "'";
            return {};
        }
        void clickAt(QPoint place, Qt::MouseButton button = Qt::LeftButton) const { click(Shown{view()->viewport(), QRect(place, QSize(1, 1))}, button); }
        void moveMouse(QPoint to, Qt::MouseButtons held) const
        {
            QWidget* const page = view()->viewport();
            QMouseEvent move(QEvent::MouseMove, to, page->mapToGlobal(to), Qt::NoButton, held, {});
            QApplication::sendEvent(page, &move);
        }
        void dragMouse(QPoint from, QPoint to) const
        {
            QWidget* const page = view()->viewport();
            moveMouse(from, Qt::NoButton);
            QTest::mousePress(page, Qt::LeftButton, {}, from);
            for (int step = 1; step <= 4; ++step)
                moveMouse(from + (to - from) * step / 4, Qt::LeftButton);
            QTest::mouseRelease(page, Qt::LeftButton, {}, to);
            settle();
        }
        static std::string copied()
        {
            QApplication::clipboard()->clear();
            key(Qt::Key_C, ctrl());
            return str(QApplication::clipboard()->text());
        }
        [[nodiscard]] Shown picture(std::size_t number) const
        {
            const auto shown = view()->pictures();
            return number < shown.size() ? Shown{view()->viewport(), shown[number].box} : Shown{};
        }
        [[nodiscard]] PictureViewer* viewer() const { return styled<PictureViewer>(window, "picture-viewer"); }
    };
}

TEST_F(ViewTest, ShowsHtmlTables)
{
    show(add("A", "<table><tr><th>Color</th></tr><tr><td>~700</td></tr></table>"));
    EXPECT_TRUE(find(view(), "Color"));
    EXPECT_TRUE(find(view(), "~700"));
}

TEST_F(ViewTest, LongTextsAreShownQuickly)
{
    std::string text;
    for (int i = 0; i < 1500; ++i)
        text += "Paragraph " + std::to_string(i) + " with **bold** and *italic* words and a [[link " + std::to_string(i % 50) + "]].\n\n";
    show(add("Long", text));
    const auto start = std::chrono::steady_clock::now();
    replaceSource(0, 0, "x");
    wait(300);
    const auto took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    RecordProperty("milliseconds", static_cast<int>(took));
    std::printf("typing a letter into a text of %zu kB took %.0f ms\n", text.size() / 1024, took);
    EXPECT_TRUE(find(view(), "xParagraph 0 with "));
}

TEST_F(ViewTest, ATextIsShownFromItsBeginning)
{
    std::string text;
    for (int i = 0; i < 200; ++i)
        text += "paragraph " + std::to_string(i) + "\n\n";
    MarkdownView shown;
    shown.setLook(MarkdownView::lookOf(Settings()));
    shown.resize(400, 300);
    shown.setMarkdown(text);
    shown.show(); // only now, as when a window opens with its notes
    settle();
    EXPECT_GT(shown.verticalScrollBar()->maximum(), 1000);
    EXPECT_EQ(shown.verticalScrollBar()->value(), 0);

    // What is in sight stays where it is when something above it changes.
    shown.verticalScrollBar()->setValue(2000);
    const QRect before = find(&shown, "paragraph 80").box;
    ASSERT_TRUE(shown.viewport()->rect().contains(before));
    shown.setMarkdown("one more\n\n" + text);
    settle();
    EXPECT_EQ(find(&shown, "paragraph 80").box, before);
}

TEST_F(ViewTest, AChangedTextLooksLikeOneThatIsNew)
{
    const std::string table = "| a |\n| - |\n| b |", code = "```cpp\nint a;\nint b;\n```";
    const std::vector<std::string> texts{"# A\n\none\n\ntwo\n\nthree", "# A\n\none\n\nTWO\n\nthree", "one\n\nTWO\n\nthree", "", "- [ ] x\n\none\n\none\n\none", "one\n\none",
                                         "one\n\none\n\n" + table, "zero\n\none\n\none\n\n" + table, "z\n\n- [x] t\n\nend", "zz\n\n- [x] t\n\nend",
                                         table + "\n\n" + code, code + "\n\n" + table, "x\n\n" + code + "\n\n" + table + "\n\n> q\n\n---", "> q\n\n---\n\n## h", "- a\n  - b\n\n1. c", "## h\n\n- a\n  - b\n\n1. c", ""};
    const auto letters = [](const MarkdownView& shown) {
        std::string text;
        for (QTextBlock block = shown.document()->begin(); block.isValid(); block = block.next())
        {
            text += std::to_string(shown.document()->documentLayout()->blockBoundingRect(block).top()) + " ";
            for (auto piece = block.begin(); !piece.atEnd(); ++piece)
                text += "<" + str(piece.fragment().text()) + ">";
            text += "\n";
        }
        return text + std::to_string(shown.contentHeight());
    };
    const auto make = [](MarkdownView& shown) {
        shown.setLook(MarkdownView::lookOf(Settings()));
        shown.resize(600, 600);
        (void)shown.grab(); // gives it its size
    };
    MarkdownView changed;
    make(changed);
    for (const auto& text : texts)
    {
        changed.setMarkdown(text);
        MarkdownView fresh;
        make(fresh);
        fresh.setMarkdown(text);
        EXPECT_EQ(letters(changed), letters(fresh)) << text;
        EXPECT_EQ(changed.grab().toImage(), fresh.grab().toImage()) << text;
        changed.selectAll();
        fresh.selectAll();
        EXPECT_EQ(changed.selectedText(), fresh.selectedText()) << text;
    }
}

TEST_F(ViewTest, ACheckBoxBehindChangedTextStillMeansItsTask)
{
    show(add("A", "intro\n\n- [ ] task"));
    replaceSource(0, 0, "A longer ");
    wait(300);
    clickCheckBox();
    EXPECT_EQ(source(), "A longer intro\n\n- [x] task");
}

TEST_F(ViewTest, HeadingsHaveTheColoursOfTheSettings)
{
    show(add("A", "# one\n\n## two\n\n### three\n\n#### four\n\n##### five\n\n###### six"));
    const auto colorOf = [this](const std::string& text) { return formatInPreview(text).foreground().color(); };
    const char* const names[] = {"one", "two", "three", "four", "five", "six"};
    for (int i = 0; i < 6; ++i)
        EXPECT_EQ(colorOf(names[i]), QColor(Settings::DEFAULT_HEADING_COLORS[static_cast<std::size_t>(i)])) << names[i];

    answer([](QWidget* dialog) {
        auto* const first_ = first<ColorButton>(dialog);
        ASSERT_NE(first_, nullptr);
        first_->setColor("#123456"); // the first one, of heading 1
        press(dialog, "OK");
    });
    key(Qt::Key_Comma, ctrl());
    EXPECT_EQ(settings.headingColors[0], "#123456") << "it was given to the application to be kept";
    EXPECT_EQ(colorOf("one"), QColor("#123456")) << "without opening the note again";
    restart();
    EXPECT_EQ(colorOf("one"), QColor("#123456"));
}

TEST_F(ViewTest, EmojiDoNotDisturbTheText)
{
    show(add("A", "before 😀 after [link 🚀 x](https://example.org)"));
    const bool isApart = !colorEmojiFamily().isEmpty(); // else they are letters among others
    EXPECT_TRUE(find(view(), isApart ? "before " : "before 😀 after "));
    EXPECT_TRUE(find(view(), isApart ? " after " : "before 😀 after "));
    clickText(view(), isApart ? " x" : "link 🚀 x");
    EXPECT_EQ(opened.size(), 1u);
    if (isApart)
    {
        EXPECT_TRUE(formatInPreview("😀").fontFamilies().toStringList().contains(colorEmojiFamily())) << "it has a font of its own";
    }
}

TEST_F(ViewTest, TextIsSelectedWithTheMouseAndCopied)
{
    show(add("A", "# Title\n\nSome **bold** words.\n\n- one\n- two\n\n| a | b | c |\n| - | - | - |\n| d |  | f |\n\nlast"));
    dragMouse(beginOf("Title"), endOf("last"));
    EXPECT_EQ(copied(), "Title\n\nSome bold words.\n\none\ntwo\n\na\tb\tc\nd\t\tf\n\nlast");
    dragMouse(endOf("last"), beginOf("bold")); // upwards
    EXPECT_EQ(copied(), "bold words.\n\none\ntwo\n\na\tb\tc\nd\t\tf\n\nlast");
    dragMouse(beginOf("bold"), endOf("bold"));
    EXPECT_EQ(copied(), "bold");
    EXPECT_EQ(source().substr(0, 7), "# Title") << "nothing has been changed";

    clickAt(endOf("last"));
    EXPECT_EQ(copied(), "") << "a click ends the selection";
    key(Qt::Key_A, ctrl());
    EXPECT_EQ(copied().substr(0, 7), "Title\n\n");
    replaceSource(0, 0, "x");
    wait(300);
    EXPECT_EQ(view()->selectedText(), "") << "the text is another one now";
}

TEST_F(ViewTest, MoreClicksSelectAWordAndAParagraph)
{
    show(add("A", "one příliš-dlouhé two\n\nother"));
    const Shown text = find(view(), "one příliš-dlouhé two");
    ASSERT_TRUE(text);
    const QPoint place(text.box.left() + text.box.width() * 3 / 10, text.center().y());
    clickAt(place);
    clickAt(place);
    EXPECT_EQ(copied(), "příliš");
    clickAt(place);
    EXPECT_EQ(copied(), "one příliš-dlouhé two");
}

TEST_F(ViewTest, SelectingInALinkDoesNotFollowIt)
{
    show(add("A", "see [the long text of a link](https://example.org/x) there"));
    dragMouse(beginOf("the long text of a link"), endOf("the long text of a link"));
    EXPECT_EQ(copied(), "the long text of a link");
    EXPECT_TRUE(opened.empty());
    wait(1000);
    clickText(view(), "the long text of a link");
    EXPECT_EQ(opened, std::vector<std::string>{"https://example.org/x"}) << "a click still does";
}

TEST_F(ViewTest, EmojiAreCopiedAsTheyAre)
{
    show(add("A", "fast 🚀 and 👩‍💻 good"));
    clickAt(endOf(colorEmojiFamily().isEmpty() ? "fast 🚀 and 👩‍💻 good" : " good"));
    key(Qt::Key_A, ctrl());
    EXPECT_EQ(copied(), "fast 🚀 and 👩‍💻 good");
}

TEST_F(ViewTest, SignsThatQtUsesItselfAreCopiedAndFound)
{
    // Separators of lines and paragraphs, and the signs for tables and pictures in a document of Qt.
    const std::string odd = "a\u2028b\u2029c\uFDD0d\uFDD1e\uFFFCf\uFFFDg\u200Bh";
    show(add("A", "one " + odd + " two  \nthree\n\n`" + odd + "`\n\n```\n" + odd + "\nend\n```\n\n| " + odd + " |\n| - |\n| x |"));
    page()->setMode(NotePage::Mode::Preview);
    settle();
    view()->selectAll();
    EXPECT_EQ(view()->selectedText(), "one " + odd + " two\nthree\n\n" + odd + "\n\n" + odd + "\nend\n\n" + odd + "\nx");
    EXPECT_TRUE(view()->copySelected());
    EXPECT_EQ(clipboardText(), view()->selectedText());

    view()->forgetSelection();
    for (int i = 1; i <= 4; ++i)
    {
        const auto found = view()->findText(odd, true);
        ASSERT_TRUE(found);
        EXPECT_EQ(found->index, i);
        EXPECT_EQ(found->count, 4);
        EXPECT_EQ(view()->selectedText(), odd);
    }
    for (const char* sign : {"\u2028", "\u2029", "\uFDD0", "\uFFFC", "\uFFFD", "\u200B"})
    {
        const auto found = view()->findText(sign, true);
        ASSERT_TRUE(found);
        EXPECT_EQ(found->count, 4) << "neither the end of a line nor what is shown in place of another sign";
    }

    // What was copied is pasted into the field, which finds it.
    view()->findText(odd, true);
    ASSERT_TRUE(view()->copySelected());
    view()->forgetSelection();
    key(Qt::Key_F, ctrl());
    key(Qt::Key_V, ctrl());
    key(Qt::Key_Return);
    EXPECT_TRUE(find(page(), "1 of 4"));
    EXPECT_EQ(view()->selectedText(), odd);
}

TEST_F(ViewTest, CodeHasAButtonThatCopiesIt)
{
    QTest::mouseMove(window, {5, 5}); // away from where another test has left it
    show(add("A", "```cpp\nint a;\n\n  int b;\n```"));
    EXPECT_FALSE(find(page(), "Copy")) << "it would hide the code";
    ASSERT_EQ(view()->codeBlocks().size(), 1u);
    pointAt(view()->viewport(), view()->codeBlocks()[0].center());
    const Shown button = find(page(), "Copy");
    ASSERT_TRUE(button);
    EXPECT_TRUE(find(page(), "Run"));
    QApplication::clipboard()->clear();
    click(button);
    EXPECT_EQ(str(QApplication::clipboard()->text()).substr(0, 16), "int a;\n\n  int b;");
}

TEST_F(ViewTest, TheTextScrollsWhileTheMouseIsHeldBelowIt)
{
    std::string text = "first\n\n";
    for (int i = 0; i < 80; ++i)
        text += "paragraph " + std::to_string(i) + "\n\n";
    show(add("A", text));
    QWidget* const seen = view()->viewport();
    const QPoint from = beginOf("first"), below(from.x() + 60, seen->height() + 15);
    moveMouse(from, Qt::NoButton);
    QTest::mousePress(seen, Qt::LeftButton, {}, from);
    moveMouse(below, Qt::LeftButton);
    wait(1000);
    const double there = scrolled(view());
    EXPECT_GT(there, 0.05);
    QTest::mouseRelease(seen, Qt::LeftButton, {}, below);
    wait(500);
    EXPECT_EQ(scrolled(view()), there) << "it stops with the button";
    // It reaches as far down as the user sees.
    int lowest = 0;
    for (int i = 0; i < 80; ++i)
        if (endOf("paragraph " + std::to_string(i)).y() < seen->height())
            lowest = i;
    EXPECT_GT(lowest, 5);
    EXPECT_LT(lowest, 79);
    EXPECT_NE(view()->selectedText().find("paragraph " + std::to_string(lowest - 1) + "\n\n"), std::string::npos);
    EXPECT_EQ(view()->selectedText().find("paragraph " + std::to_string(lowest + 2)), std::string::npos);
}

TEST_F(ViewTest, CellsAreAligned)
{
    show(add("A", "| a long head | another head |\n| :-- | --: |\n| x | y |"));
    const Shown left = find(view(), "a long head"), right = find(view(), "another head"), x = find(view(), "x"), y = find(view(), "y");
    ASSERT_TRUE(left && right && x && y);
    EXPECT_NEAR(x.box.left(), left.box.left(), 1);
    EXPECT_NEAR(y.box.right(), right.box.right(), 1);
    EXPECT_GT(y.box.left(), right.box.left() + 20);
}

TEST_F(ViewTest, PicturesFromTheWebComeLater)
{
    const std::string address = "https://example.org/a.jpg?itok=6FU";
    const auto pictures = [this] { return view()->pictures().size(); };
    const Id id = add("A", "before ![Image](" + address + ") after"), other = add("B", "nothing");
    show(id);
    EXPECT_TRUE(shows("The picture is loading…"));
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 1u);
    EXPECT_EQ(pictureQuestions[0].first, address);
    pictureQuestions[0].second({BITMAP, {}, ""});
    settle();
    EXPECT_EQ(pictures(), 1u);
    EXPECT_FALSE(shows("The picture is loading…"));

    // It is kept, also for another place.
    show(other);
    EXPECT_EQ(pictures(), 0u);
    show(id);
    wait(600);
    EXPECT_EQ(pictures(), 1u);
    EXPECT_EQ(pictureQuestions.size(), 1u);

    // While an address is typed, its beginnings are not asked for.
    for (const char* text : {"![x](https://example.org/b)", "![x](https://example.org/b.p)", "![x](https://example.org/b.png)"})
    {
        write(text);
        wait(300);
    }
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 2u);
    EXPECT_EQ(pictureQuestions[1].first, "https://example.org/b.png");
    pictureQuestions[1].second({"", {}, "The server has answered with the error 404."});
    settle();
    EXPECT_EQ(pictures(), 0u);
    EXPECT_TRUE(shows("The picture cannot be shown. The server has answered with the error 404."));
    EXPECT_TRUE(shows("x")) << "the link to it is there";
    ASSERT_TRUE(window->saveAll());
    show(other);
    show(id);
    wait(600);
    EXPECT_EQ(pictureQuestions.size(), 3u) << "tried again when the note is opened again";

    // A note that is closed meanwhile: the answer changes nothing.
    show(other);
    pictureQuestions[2].second({BITMAP, {}, ""});
    settle();

    // Four at once, the others when one of them is there.
    std::string many;
    for (int i = 0; i < 6; ++i)
        many += "![p](https://example.org/many/" + std::to_string(i) + ")\n\n";
    show(add("Many", many));
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 7u);
    pictureQuestions[3].second({BITMAP, {}, ""});
    ASSERT_EQ(pictureQuestions.size(), 8u);

    // Switched off: a link, and nobody is asked.
    Settings changed = window->settings();
    changed.webPictures = false;
    window->setSettings(changed);
    show(add("Off", "![off](https://example.org/off.png)"));
    wait(600);
    EXPECT_EQ(pictureQuestions.size(), 8u);
    EXPECT_TRUE(shows("off"));
    EXPECT_FALSE(shows("The picture is loading…"));
}

TEST_F(ViewTest, AnSvgIsDrawnAndGetsAWidth)
{
    const Id id = add("A");
    (void)window->vault().attachData(id, "d.svg", DRAWING);
    (void)window->vault().attachData(id, "broken.svg", "<svg");
    store().setContent(id, "![[d.svg]]\n\n![[d.svg|x|60]]\n\n![[broken.svg]]");
    show(id);
    auto shown = view()->pictures();
    ASSERT_EQ(shown.size(), 2u);
    EXPECT_EQ(shown[0].box.width(), 120) << "though it has twice as many pixels";
    EXPECT_EQ(shown[0].picture.image.width(), 240);
    EXPECT_EQ(shown[1].box.size(), QSize(60, 30));
    EXPECT_EQ(shown[0].picture.image.cacheKey(), shown[1].picture.image.cacheKey()) << "drawn once";

    // The menu of the second one writes into its own link.
    askForMenu(picture(1));
    chooseFromMenu("Show large");
    ASSERT_NE(viewer(), nullptr);
    EXPECT_EQ(viewer()->size(), window->size());
    EXPECT_GT(viewer()->place().width(), 400) << "enlarged";
    key(Qt::Key_Escape);
    EXPECT_EQ(viewer(), nullptr);

    answer([](QWidget* dialog) {
        fieldWith(dialog, "60")->setText("90");
        press(dialog, "OK");
    });
    askForMenu(picture(1));
    chooseFromMenu("Other width…");
    EXPECT_TRUE(source().starts_with("![[d.svg]]\n\n![[d.svg|x|90]]\n"));
    shown = view()->pictures();
    ASSERT_EQ(shown.size(), 2u);
    EXPECT_EQ(shown[1].box.width(), 90);
    editor()->undo();
    EXPECT_TRUE(source().starts_with("![[d.svg]]\n\n![[d.svg|x|60]]\n")) << "in one step";
}

TEST_F(ViewTest, AClickShowsAPictureLargeAndAnotherClosesIt)
{
    const Id id = add("A");
    (void)window->vault().attachData(id, "d.svg", DRAWING);
    store().setContent(id, "![[d.svg]] and [![x](attachment:d.svg)](https://a.org)");
    show(id);
    ASSERT_EQ(view()->pictures().size(), 2u);
    click(picture(0));
    ASSERT_NE(viewer(), nullptr);
    click(Shown{viewer(), QRect(40, 300, 1, 1)});
    EXPECT_EQ(viewer(), nullptr);
    EXPECT_EQ(page()->noteId(), id) << "the click went no further";
    click(picture(1));
    EXPECT_EQ(viewer(), nullptr);
    ASSERT_EQ(opened.size(), 1u) << "this picture is a link";
    EXPECT_EQ(opened[0], "https://a.org");
}

TEST_F(ViewTest, APictureOfTheWebIsKeptAsAnAttachment)
{
    const std::string address = "https://example.org/x/Photo%201.jpg?a=1";
    const Id id = add("A", "![one](" + address + ") `" + address + "` ![two|40](" + address + ")");
    show(id);
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 1u);
    pictureQuestions[0].second({BITMAP, {}, ""});
    settle();
    askForMenu(picture(0));
    chooseFromMenu("Keep it as an attachment");
    ASSERT_EQ(store().attachments(id).size(), 1u);
    EXPECT_EQ(store().attachments(id)[0].fileName, "Photo 1.bmp") << "what it is, not what the address says";
    EXPECT_EQ(source(), "![one](attachment:Photo%201.bmp) `" + address + "` ![two|40](attachment:Photo%201.bmp)");
    EXPECT_EQ(view()->pictures().size(), 2u);
    editor()->undo();
    EXPECT_EQ(source(), "![one](" + address + ") `" + address + "` ![two|40](" + address + ")");

    // A protected note stays as it is.
    page()->save();
    store().setProtected(id, true, false);
    window->notesChanged();
    settle();
    askForMenu(picture(0));
    chooseFromMenu("Keep it as an attachment");
    EXPECT_EQ(store().attachments(id).size(), 1u);
}

TEST_F(ViewTest, LinksAreClickedWhereTheLinesAreBroken)
{
    std::string words;
    for (int i = 0; i < 40; ++i)
        words += " word" + std::to_string(i);
    show(add("A", "[first](https://example.org/1) and" + words + " [" + words.substr(1) + "](https://example.org/2) the end"));
    const QRect begin = letterOf(" and" + words + " ", 1), end = letterOf(" and" + words + " ", -2), first = letterOf("first", 0);
    ASSERT_GT(end.bottom() - begin.top(), 3 * first.height()) << "it takes several lines";
    EXPECT_EQ(begin.top(), first.top()) << "the first one beside the link";
    clickAt(first.center());
    EXPECT_EQ(opened, std::vector<std::string>{"https://example.org/1"});
    opened.clear();
    clickAt({first.left() + 5, end.center().y()});
    clickAt(letterOf(" the end", 2).center());
    EXPECT_TRUE(opened.empty()) << "the long link is on the same lines, but not there";
    const std::string link = words.substr(1);
    clickAt(letterOf(link, 0).center());
    clickAt(letterOf(link, static_cast<int>(link.size()) / 2).center());
    clickAt(letterOf(link, -1).center());
    EXPECT_EQ(opened, std::vector<std::string>(3, "https://example.org/2"));
}

TEST_F(ViewTest, ATableOfNotesIsAlwaysUpToDate)
{
    const Id garden = add("Garden", "Before\n\n```notes\nbelow:this\ncolumns: title, status\n```\n\nafter"), apple = store().createNote(treeId(), garden, "Apple").id;
    show(garden);
    EXPECT_TRUE(find(view(), "status"));
    EXPECT_FALSE(find(view(), "below:this")) << "not as code";
    const auto before = [this] { return view()->document()->find("Before").block(); };
    before().setUserData(new QTextBlockUserData);
    ASSERT_TRUE(find(view(), "Apple"));
    store().setProperty(apple, "status", "ripe");
    store().createNote(treeId(), garden, "Pear");
    window->notesChanged();
    settle();
    EXPECT_TRUE(find(view(), "ripe"));
    EXPECT_TRUE(find(view(), "Pear"));
    EXPECT_NE(before().userData(), nullptr) << "what is around it stays as it is";
    clickText(view(), "Apple");
    EXPECT_EQ(titleText(), "Apple");
}

TEST_F(ViewTest, ATableOfNotesFollowsWhatIsWritten)
{
    const Id list = add("List", "```notes\nhas:links\n```\n"), other = add("Other", "no link");
    show(list);
    ASSERT_TRUE(find(view(), "No note fits."));
    show(other, true);
    page()->setMode(NotePage::Mode::Edit);
    settle();
    append(" [[List]]");
    wait(1200); // it is stored by itself
    ASSERT_EQ(store().search("has:links").size(), 1u);
    show(list);
    EXPECT_TRUE(find(view(), "Other"));

    // In the note itself, while it is seen.
    append("\n[[Other|me]]\n");
    wait(1200);
    EXPECT_TRUE(find(view(), "List"));
    // And when the preview comes back.
    page()->setMode(NotePage::Mode::Edit);
    store().setContent(other, "no link");
    page()->setMode(NotePage::Mode::Split);
    settle();
    EXPECT_FALSE(find(view(), "Other"));
}

TEST_F(ViewTest, ANoteIsShownInsideOfAnother)
{
    const Id soup = add("Soup", "Boil water.\n\n- [ ] stir\n\n![[pot.bmp]]\n\n# Salt\n\nA little."), menu = add("Menu", "Before\n\n![[Soup]]\n\n![[Soup#Salt]]\n\n| x |\n|---|\n| ![[Soup]] |\n\nafter ![[Bread]]");
    window->vault().attachData(soup, "pot.bmp", BITMAP);
    show(menu);
    EXPECT_TRUE(find(view(), "Boil water."));
    EXPECT_TRUE(find(view(), "Soup › Salt"));
    EXPECT_EQ(view()->pictures().size(), 1u) << "the attachment of the other note";
    const auto before = [this] { return view()->document()->find("Before").block(); };
    before().setUserData(new QTextBlockUserData);

    // A box belongs to the other text.
    ASSERT_EQ(view()->checkBoxes().size(), 1u);
    click(Shown{view()->viewport(), view()->checkBoxes().front()});
    EXPECT_TRUE(shows("This box belongs to the note that is shown here. Open that note to tick it."));
    EXPECT_EQ(source().find("[x]"), std::string::npos);
    EXPECT_EQ(store().note(soup)->content.find("[x]"), std::string::npos);

    // There is only one text.
    store().setContent(soup, "Cold today.\n\n# Salt\n\nMuch.");
    window->notesChanged();
    settle();
    EXPECT_TRUE(find(view(), "Cold today."));
    EXPECT_TRUE(find(view(), "Much."));
    EXPECT_FALSE(find(view(), "Boil water."));
    EXPECT_NE(before().userData(), nullptr) << "what is around it stays as it is";

    // A note that is made later comes into its place.
    add("Bread", "Knead it.");
    window->notesChanged();
    settle();
    EXPECT_TRUE(find(view(), "Knead it."));
    clickText(view(), "Soup");
    EXPECT_EQ(titleText(), "Soup");
}

TEST_F(ViewTest, TheMenuOfALinkOpensItInANewTab)
{
    const Id a = add("A", "[[B]] and [[Nowhere]] and [web](https://example.org) and words");
    add("B", "the other one");
    show(a);
    askForMenu(find(view(), "B"));
    ASSERT_NE(openMenu(), nullptr);
    EXPECT_NE(actionOf(openMenu()->actions(), "Copy"), nullptr) << "what was there is there still";
    chooseFromMenu("Open in a new tab");
    settle();
    EXPECT_EQ(titleText(), "B");
    EXPECT_EQ(tabs(), (std::vector<std::string>{"A", "B"}));

    show(a);
    askForMenu(find(view(), "B"));
    chooseFromMenu("Open");
    settle();
    EXPECT_EQ(titleText(), "B");
    EXPECT_EQ(tabs(), (std::vector<std::string>{"A", "B"})) << "it is open already, so its tab is shown";

    show(a);
    for (const char* text : {"Nowhere", "web", " and words"})
    {
        askForMenu(find(view(), text));
        ASSERT_NE(openMenu(), nullptr) << text;
        EXPECT_EQ(actionOf(openMenu()->actions(), "Open in a new tab"), nullptr) << text;
        openMenu()->close();
        settle();
    }
}

TEST_F(ViewTest, ALinkInANoteThatIsShownMeansWhatItMeansThere)
{
    // Two notes are called so. The text of one of them would mean the other one, but the overview that it shows can mean both.
    const Id shelf = add("Shelf"), first = add("Project", "![[Overview]]\n\nmine: [[Project|other]]"), second = add("Project", "the second", shelf);
    const Id overview = add("Overview", "see [[Project|both]] and [[Nowhere]]\n\n| x |\n|---|\n| ![[Plan]] |", shelf);
    window->vault().attachData(first, "Plan", "text");
    show(first);
    answer([this](QWidget* pane) {
        EXPECT_TRUE(find(pane, "2 notes are called 'Project'. Which one do you mean?"));
        clickText(pane, "Notes / Shelf / Project");
        clickText(pane, "Open");
    });
    clickText(view(), "both");
    EXPECT_EQ(page()->noteId(), second);
    show(first);
    answer([this](QWidget* pane) {
        clickText(pane, "Notes / Project");
        clickText(pane, "Open");
    });
    clickText(view(), "both");
    EXPECT_EQ(page()->noteId(), first);
    // A note that is not there yet is put where the link stands, and what that text shows is not a file of this one.
    for (const char* name : {"Nowhere", "Plan"})
    {
        show(first);
        answerWith("Create and remove from the list");
        clickText(view(), name);
        EXPECT_EQ(titleText(), name);
        EXPECT_EQ(store().info(page()->noteId())->parentId, store().info(overview)->parentId) << name;
    }
    show(first);
    clickText(view(), "other");
    EXPECT_EQ(page()->noteId(), second) << "nobody links to the same note";
}
