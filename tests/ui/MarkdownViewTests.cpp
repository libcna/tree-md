#include <CNAUI/scene/image/ImageView.hpp>

#include "WindowFixture.hpp"

#include <CNAUI/scene/control/ColorPicker.hpp>

using namespace treemd;
using namespace treemd::test;

namespace
{
    class ViewTest : public WindowTest
    {
    protected:
        std::shared_ptr<MarkdownView> view() { return lookup<MarkdownView>(page(), ".md-view"); }

        /// The left or the right end of what shows this text.
        geometry::Point2D beginOf(const std::string& text) { return endOf(text, false); }
        geometry::Point2D endOf(const std::string& text, bool right = true)
        {
            const auto node = find(view(), text);
            if (!node)
            {
                ADD_FAILURE() << "nothing shows '" << text << "'";
                return {};
            }
            const auto box = node->localToScreen(node->getLayoutBounds());
            return {right ? box.getMaxX() - 0.5 : box.getMinX() + 0.5, box.getCenterY()};
        }
        void dragMouse(geometry::Point2D from, geometry::Point2D to)
        {
            host.mouseMoved(from);
            host.mousePressed(from);
            frame();
            for (int step = 1; step <= 4; ++step)
            {
                host.mouseMoved({from.getX() + (to.getX() - from.getX()) * step / 4, from.getY() + (to.getY() - from.getY()) * step / 4});
                frame();
            }
            host.mouseReleased(to);
            frames(2);
        }
        std::string copied()
        {
            auto& clipboard = scene::input::Clipboard::getSystemClipboard();
            clipboard.clear();
            key(KeyCode::C, ctrl());
            return clipboard.getString();
        }
    };
}

TEST_F(ViewTest, ShowsHtmlTables)
{
    show(add("A", "<table><tr><th>Color</th></tr><tr><td>~700</td></tr></table>"));
    EXPECT_NE(find(view(), "Color"), nullptr);
    EXPECT_NE(find(view(), "~700"), nullptr);
}

TEST_F(ViewTest, LongTextsAreShownQuickly)
{
    std::string text;
    for (int i = 0; i < 1500; ++i)
        text += "Paragraph " + std::to_string(i) + " with **bold** and *italic* words and a [[link " + std::to_string(i % 50) + "]].\n\n";
    show(add("Long", text));
    const auto start = std::chrono::steady_clock::now();
    editor()->insertText(0, "x");
    wait(300);
    const auto took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    RecordProperty("milliseconds", static_cast<int>(took));
    std::printf("typing a letter into a text of %zu kB took %.0f ms\n", text.size() / 1024, took);
    EXPECT_NE(find(view(), "xParagraph 0 with "), nullptr);
}

TEST_F(ViewTest, AChangedTextLooksLikeOneThatIsNew)
{
    show(add("A", "start"));
    const std::vector<std::string> texts{"# A\n\none\n\ntwo\n\nthree", "# A\n\none\n\nTWO\n\nthree", "one\n\nTWO\n\nthree", "", "- [ ] x\n\none\n\none\n\none", "one\n\none",
                                         "one\n\none\n\n| a |\n| - |\n| b |", "zero\n\none\n\none\n\n| a |\n| - |\n| b |", "z\n\n- [x] t\n\nend", "zz\n\n- [x] t\n\nend"};
    const std::function<std::string(const NodePtr&)> letters = [&](const NodePtr& node) {
        std::string text;
        if (const auto piece = std::dynamic_pointer_cast<Text>(node))
            text = "<" + piece->getText() + ">";
        if (const auto label = std::dynamic_pointer_cast<Label>(node))
            text = "(" + label->getText() + ")";
        for (const auto& child : node->childNodes())
            text += letters(child);
        return text;
    };
    MarkdownView changed;
    for (const auto& text : texts)
    {
        changed.setMarkdown(text);
        MarkdownView fresh;
        fresh.setMarkdown(text);
        std::string a, b;
        for (const auto& child : changed.getChildren())
            a += letters(child) + "\n";
        for (const auto& child : fresh.getChildren())
            b += letters(child) + "\n";
        EXPECT_EQ(a, b) << text;
    }
}

TEST_F(ViewTest, ACheckBoxBehindChangedTextStillMeansItsTask)
{
    show(add("A", "intro\n\n- [ ] task"));
    editor()->insertText(0, "A longer ");
    wait(300);
    click(*lookup<CheckBox>(page(), ".check-box"));
    EXPECT_EQ(editor()->getText(), "A longer intro\n\n- [x] task");
}

TEST_F(ViewTest, HeadingsHaveTheColoursOfTheSettings)
{
    show(add("A", "# one\n\n## two\n\n### three\n\n#### four\n\n##### five\n\n###### six"));
    const auto colorOf = [this](const std::string& text) { return std::dynamic_pointer_cast<Text>(find(view(), text))->getFill(); };
    const char* const names[] = {"one", "two", "three", "four", "five", "six"};
    for (int i = 0; i < 6; ++i)
        EXPECT_EQ(colorOf(names[i]), scene::paint::Paint(Color::web(Settings::DEFAULT_HEADING_COLORS[static_cast<std::size_t>(i)]))) << names[i];

    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        const auto second = lookup<ColorPicker>(pane, ".color-picker");
        second->setValue(Color::web("#123456")); // the first one, of heading 1
        clickText(pane, "OK");
    });
    key(KeyCode::COMMA, ctrl());
    EXPECT_EQ(settings.headingColors[0], "#123456") << "it was given to the application to be kept";
    EXPECT_EQ(colorOf("one"), scene::paint::Paint(Color::web("#123456"))) << "without opening the note again";
    restart();
    EXPECT_EQ(colorOf("one"), scene::paint::Paint(Color::web("#123456")));
}

TEST_F(ViewTest, EmojiDoNotDisturbTheText)
{
    show(add("A", "before 😀 after [link 🚀 x](https://example.org)"));
    EXPECT_NE(find(view(), "before "), nullptr);
    EXPECT_NE(find(view(), " after "), nullptr);
    clickText(view(), " x");
    EXPECT_EQ(opened.size(), 1u);
    if (emojiPicture("😀"))
    {
        EXPECT_EQ(find(view(), "😀"), nullptr) << "a picture is in its place";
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
    EXPECT_EQ(editor()->getText().substr(0, 7), "# Title") << "nothing has been changed";

    click(endOf("last"));
    EXPECT_EQ(copied(), "") << "a click ends the selection";
    key(KeyCode::A, ctrl());
    EXPECT_EQ(copied().substr(0, 7), "Title\n\n");
    editor()->insertText(0, "x");
    wait(300);
    EXPECT_EQ(view()->selection().text(), "") << "the text is another one now";
}

TEST_F(ViewTest, MoreClicksSelectAWordAndAParagraph)
{
    show(add("A", "one příliš-dlouhé two\n\nother"));
    const auto text = find(view(), "one příliš-dlouhé two");
    ASSERT_NE(text, nullptr);
    const auto box = text->localToScreen(text->getLayoutBounds());
    const geometry::Point2D place{box.getMinX() + box.getWidth() * 0.3, box.getCenterY()};
    click(place);
    click(place);
    EXPECT_EQ(copied(), "příliš");
    click(place);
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
    click(endOf(" good"));
    key(KeyCode::A, ctrl());
    EXPECT_EQ(copied(), "fast 🚀 and 👩‍💻 good");
}

TEST_F(ViewTest, CodeHasAButtonThatCopiesIt)
{
    show(add("A", "```cpp\nint a;\n\n  int b;\n```"));
    EXPECT_EQ(find(page(), "Copy"), nullptr) << "it would hide the code";
    host.mouseMoved(center(*lookup<scene::Parent>(page(), ".md-code-block")));
    frames(2);
    const auto button = find(page(), "Copy");
    ASSERT_NE(button, nullptr);
    EXPECT_NE(find(page(), "Run"), nullptr);
    scene::input::Clipboard::getSystemClipboard().clear();
    click(*button);
    const std::string code = scene::input::Clipboard::getSystemClipboard().getString();
    EXPECT_EQ(code.substr(0, 16), "int a;\n\n  int b;");
}

TEST_F(ViewTest, TheTextScrollsWhileTheMouseIsHeldBelowIt)
{
    std::string text = "first\n\n";
    for (int i = 0; i < 80; ++i)
        text += "paragraph " + std::to_string(i) + "\n\n";
    show(add("A", text));
    const auto pane = lookup<ScrollPane>(page(), ".preview-scroll");
    const auto from = beginOf("first");
    const auto seen = pane->localToScreen(pane->getLayoutBounds());
    host.mouseMoved(from);
    host.mousePressed(from);
    frame();
    host.mouseMoved({from.getX() + 60, seen.getMaxY() + 15});
    wait(1000);
    const double there = pane->getVvalue();
    EXPECT_GT(there, 0.05);
    host.mouseReleased({from.getX() + 60, seen.getMaxY() + 15});
    wait(500);
    EXPECT_EQ(pane->getVvalue(), there) << "it stops with the button";
    // It reaches as far down as the user sees.
    int lowest = 0;
    for (int i = 0; i < 80; ++i)
        if (endOf("paragraph " + std::to_string(i)).getY() < seen.getMaxY())
            lowest = i;
    EXPECT_GT(lowest, 5);
    EXPECT_LT(lowest, 79);
    EXPECT_NE(view()->selection().text().find("paragraph " + std::to_string(lowest - 1) + "\n\n"), std::string::npos);
    EXPECT_EQ(view()->selection().text().find("paragraph " + std::to_string(lowest + 2)), std::string::npos);
}

TEST_F(ViewTest, CellsAreAligned)
{
    show(add("A", "| a long head | another head |\n| :-- | --: |\n| x | y |"));
    const auto offset = [this](const std::string& letter) {
        const auto text = find(lookup<GridPane>(page(), ".md-table"), letter);
        const auto cell = text->getParent()->getParent();
        const auto inner = text->localToScene(text->getLayoutBounds()), outer = cell->localToScene(cell->getLayoutBounds());
        return std::pair(inner.getMinX() - outer.getMinX(), outer.getMaxX() - inner.getMaxX());
    };
    EXPECT_LT(offset("x").first, offset("x").second);
    EXPECT_GT(offset("y").first, offset("y").second + 20);
}

TEST_F(ViewTest, PicturesFromTheWebComeLater)
{
    // Two by one pixels, red and blue.
    const std::string file = std::string("BM\x3E\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x02\0\0\0\x01\0\0\0\x01\0\x18\0\0\0\0\0\x08\0\0\0", 38) + std::string(16, '\0') + std::string("\0\0\xFF\xFF\0\0\0\0", 8);
    const std::string address = "https://example.org/a.jpg?itok=6FU";
    const auto pictures = [this] {
        int count = 0;
        const std::function<void(const NodePtr&)> walk = [&](const NodePtr& node) {
            count += std::dynamic_pointer_cast<scene::image::ImageView>(node) != nullptr;
            for (const auto& child : node->childNodes())
                walk(child);
        };
        walk(view());
        return count;
    };
    const Id id = add("A", "before ![Image](" + address + ") after"), other = add("B", "nothing");
    show(id);
    EXPECT_TRUE(shows("The picture is loading…"));
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 1u);
    EXPECT_EQ(pictureQuestions[0].first, address);
    pictureQuestions[0].second({file, {}, ""});
    frames(3);
    EXPECT_EQ(pictures(), 1);
    EXPECT_FALSE(shows("The picture is loading…"));

    // It is kept, also for another place.
    show(other);
    EXPECT_EQ(pictures(), 0);
    show(id);
    wait(600);
    EXPECT_EQ(pictures(), 1);
    EXPECT_EQ(pictureQuestions.size(), 1u);

    // While an address is typed, its beginnings are not asked for.
    for (const char* text : {"![x](https://example.org/b)", "![x](https://example.org/b.p)", "![x](https://example.org/b.png)"})
    {
        editor()->setText(text);
        wait(300);
    }
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 2u);
    EXPECT_EQ(pictureQuestions[1].first, "https://example.org/b.png");
    pictureQuestions[1].second({"", {}, "The server has answered with the error 404."});
    frames(3);
    EXPECT_EQ(pictures(), 0);
    EXPECT_TRUE(shows("The picture cannot be shown. The server has answered with the error 404."));
    EXPECT_TRUE(shows("x")) << "the link to it is there";
    ASSERT_TRUE(window->saveAll());
    show(other);
    show(id);
    wait(600);
    EXPECT_EQ(pictureQuestions.size(), 3u) << "tried again when the note is opened again";

    // A note that is closed meanwhile: the answer changes nothing.
    show(other);
    pictureQuestions[2].second({file, {}, ""});
    frames(3);

    // Four at once, the others when one of them is there.
    std::string many;
    for (int i = 0; i < 6; ++i)
        many += "![p](https://example.org/many/" + std::to_string(i) + ")\n\n";
    show(add("Many", many));
    wait(600);
    ASSERT_EQ(pictureQuestions.size(), 7u);
    pictureQuestions[3].second({file, {}, ""});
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

namespace
{
    /// Two by one pixels, red and blue.
    const std::string BITMAP = std::string("BM\x3E\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\x02\0\0\0\x01\0\0\0\x01\0\x18\0\0\0\0\0\x08\0\0\0", 38) + std::string(16, '\0') + std::string("\0\0\xFF\xFF\0\0\0\0", 8);
    const std::string DRAWING = "<svg xmlns='http://www.w3.org/2000/svg' width='120' height='60'><rect width='120' height='60' fill='red'/></svg>";

    std::vector<std::shared_ptr<scene::image::ImageView>> picturesIn(const NodePtr& node)
    {
        std::vector<std::shared_ptr<scene::image::ImageView>> found;
        if (const auto view = std::dynamic_pointer_cast<scene::image::ImageView>(node))
            found.push_back(view);
        for (const auto& child : node->childNodes())
            for (const auto& each : picturesIn(child))
                found.push_back(each);
        return found;
    }
}

TEST_F(ViewTest, AnSvgIsDrawnAndGetsAWidth)
{
    const Id id = add("A");
    (void)window->vault().attachData(id, "d.svg", DRAWING);
    (void)window->vault().attachData(id, "broken.svg", "<svg");
    store().setContent(id, "![[d.svg]]\n\n![[d.svg|x|60]]\n\n![[broken.svg]]");
    show(id);
    auto shown = picturesIn(view());
    ASSERT_EQ(shown.size(), 2u);
    EXPECT_DOUBLE_EQ(shown[0]->getLayoutBounds().getWidth(), 120) << "though it has twice as many pixels";
    EXPECT_DOUBLE_EQ(shown[0]->getImage()->getWidth(), 240);
    EXPECT_DOUBLE_EQ(shown[1]->getLayoutBounds().getWidth(), 60);
    EXPECT_DOUBLE_EQ(shown[1]->getLayoutBounds().getHeight(), 30);
    EXPECT_EQ(shown[0]->getImage(), shown[1]->getImage()) << "drawn once";

    // The menu of the second one writes into its own link.
    click(*shown[1], MouseButton::SECONDARY);
    chooseFromMenu("Show large");
    frames(3);
    const auto viewer = window->root()->lookup(".picture-viewer");
    ASSERT_NE(viewer, nullptr);
    EXPECT_DOUBLE_EQ(viewer->getLayoutBounds().getWidth(), window->root()->getWidth());
    EXPECT_GT(picturesIn(viewer->shared_from_this()).at(0)->getLayoutBounds().getWidth(), 400) << "enlarged";
    key(KeyCode::ESCAPE);
    EXPECT_EQ(window->root()->lookup(".picture-viewer"), nullptr);

    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        fieldWith(pane, "60")->setText("90");
        clickText(pane, "OK");
    });
    click(*shown[1], MouseButton::SECONDARY);
    for (stage::Window* each : std::vector<stage::Window*>(stage::Window::getWindows().asVector()))
        if (auto* open = dynamic_cast<ContextMenu*>(each); open != nullptr && open->isShowing())
        {
            const auto widths = std::dynamic_pointer_cast<Menu>(open->getItems().get(1));
            open->hide();
            for (const auto& item : widths->getItems())
                if (item->getText() == "Other width…")
                    item->fire();
            break;
        }
    frames(5);
    EXPECT_TRUE(editor()->getText().starts_with("![[d.svg]]\n\n![[d.svg|x|90]]\n"));
    shown = picturesIn(view());
    ASSERT_EQ(shown.size(), 2u);
    EXPECT_DOUBLE_EQ(shown[1]->getLayoutBounds().getWidth(), 90);
    editor()->undo();
    EXPECT_TRUE(editor()->getText().starts_with("![[d.svg]]\n\n![[d.svg|x|60]]\n")) << "in one step";
}

TEST_F(ViewTest, AClickShowsAPictureLargeAndAnotherClosesIt)
{
    const Id id = add("A");
    (void)window->vault().attachData(id, "d.svg", DRAWING);
    store().setContent(id, "![[d.svg]] and [![x](attachment:d.svg)](https://a.org)");
    show(id);
    const auto shown = picturesIn(view());
    ASSERT_EQ(shown.size(), 2u);
    click(*shown[0]);
    ASSERT_NE(window->root()->lookup(".picture-viewer"), nullptr);
    click({40, 300});
    EXPECT_EQ(window->root()->lookup(".picture-viewer"), nullptr);
    EXPECT_EQ(page()->noteId(), id) << "the click went no further";
    click(*shown[1]);
    EXPECT_EQ(window->root()->lookup(".picture-viewer"), nullptr);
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
    frames(3);
    click(*picturesIn(view()).at(0), MouseButton::SECONDARY);
    chooseFromMenu("Keep it as an attachment");
    frames(3);
    ASSERT_EQ(store().attachments(id).size(), 1u);
    EXPECT_EQ(store().attachments(id)[0].fileName, "Photo 1.bmp") << "what it is, not what the address says";
    EXPECT_EQ(editor()->getText(), "![one](attachment:Photo%201.bmp) `" + address + "` ![two|40](attachment:Photo%201.bmp)");
    EXPECT_EQ(picturesIn(view()).size(), 2u);
    editor()->undo();
    EXPECT_EQ(editor()->getText(), "![one](" + address + ") `" + address + "` ![two|40](" + address + ")");

    // A protected note stays as it is.
    page()->save();
    store().setProtected(id, true, false);
    window->notesChanged();
    frames(5);
    click(*picturesIn(view()).at(0), MouseButton::SECONDARY);
    chooseFromMenu("Keep it as an attachment");
    frames(3);
    EXPECT_EQ(store().attachments(id).size(), 1u);
}

TEST_F(ViewTest, LinksAreClickedWhereTheLinesAreBroken)
{
    std::string words;
    for (int i = 0; i < 40; ++i)
        words += " word" + std::to_string(i);
    show(add("A", "[first](https://example.org/1) and" + words + " [" + words.substr(1) + "](https://example.org/2) the end"));
    const auto text = [this](const std::string& what) { return std::dynamic_pointer_cast<Text>(find(view(), what)); };
    const auto first = text("first"), behind = text(" and" + words + " "), last = text(" the end");
    ASSERT_TRUE(first && behind && last);
    ASSERT_GT(behind->getLayoutBounds().getHeight(), 3 * first->getLayoutBounds().getHeight()) << "it takes several lines, the first one beside the link";
    click(*first);
    EXPECT_EQ(opened, std::vector<std::string>{"https://example.org/1"});
    opened.clear();
    const auto lines = behind->localToScreen(behind->getLayoutBounds());
    click(geometry::Point2D(lines.getMinX() + 5, lines.getMaxY() - 5));
    click(*last);
    EXPECT_TRUE(opened.empty()) << "the long link is on the same lines, but not there";
    const auto link = text(words.substr(1));
    ASSERT_NE(link, nullptr);
    click(*link);
    EXPECT_EQ(opened, std::vector<std::string>{"https://example.org/2"});
}

TEST_F(ViewTest, ATableOfNotesIsAlwaysUpToDate)
{
    const Id garden = add("Garden", "Before\n\n```notes\nbelow:this\ncolumns: title, status\n```\n\nafter"), apple = store().createNote(treeId(), garden, "Apple").id;
    show(garden);
    EXPECT_NE(find(view(), "status"), nullptr);
    EXPECT_EQ(find(view(), "below:this"), nullptr) << "not as code";
    const auto before = find(view(), "Before");
    ASSERT_NE(find(view(), "Apple"), nullptr);
    store().setProperty(apple, "status", "ripe");
    store().createNote(treeId(), garden, "Pear");
    window->notesChanged();
    frames(3);
    EXPECT_NE(find(view(), "ripe"), nullptr);
    EXPECT_NE(find(view(), "Pear"), nullptr);
    EXPECT_EQ(find(view(), "Before"), before) << "what is around it stays as it is";
    clickText(view(), "Apple");
    EXPECT_EQ(title()->getText(), "Apple");
}

TEST_F(ViewTest, ATableOfNotesFollowsWhatIsWritten)
{
    const Id list = add("List", "```notes\nhas:links\n```\n"), other = add("Other", "no link");
    show(list);
    ASSERT_NE(find(view(), "No note fits."), nullptr);
    show(other, true);
    page()->setMode(NotePage::Mode::Edit);
    frame();
    lookup<TextArea>(page(), ".editor")->appendText(" [[List]]");
    wait(1200); // it is stored by itself
    ASSERT_EQ(store().search("has:links").size(), 1u);
    show(list);
    EXPECT_NE(find(view(), "Other"), nullptr);

    // In the note itself, while it is seen.
    lookup<TextArea>(page(), ".editor")->appendText("\n[[Other|me]]\n");
    wait(1200);
    EXPECT_NE(find(view(), "List"), nullptr);
    // And when the preview comes back.
    page()->setMode(NotePage::Mode::Edit);
    store().setContent(other, "no link");
    page()->setMode(NotePage::Mode::Split);
    frames(3);
    EXPECT_EQ(find(view(), "Other"), nullptr);
}
