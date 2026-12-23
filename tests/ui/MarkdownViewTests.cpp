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
