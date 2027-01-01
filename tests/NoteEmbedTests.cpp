#include <gtest/gtest.h>

#include <array>

#include "treemd/core/NoteEmbed.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;

namespace
{
    class NoteEmbedTest : public ::testing::Test
    {
    protected:
        Store store{":memory:"};
        Id tree = store.createTree("T").id;

        Id add(const std::string& title, const std::string& text = {}, Id in = 0)
        {
            const Id id = store.createNote(in == 0 ? tree : in, std::nullopt, title).id;
            store.setContent(id, text);
            return id;
        }
        std::string uuid(Id id) { return store.info(id)->uuid; }

        static std::string shown(const std::vector<md::Span>& spans)
        {
            std::string text;
            for (const auto& span : spans)
                switch (span.kind)
                {
                case md::SpanKind::Text: text += span.text; break;
                case md::SpanKind::WikiLink: text += (span.embed ? "!" : "") + ("[[" + span.target) + "|" + shown(span.children) + "]]"; break;
                case md::SpanKind::Image: text += "<" + span.target + ">"; break;
                case md::SpanKind::Link: text += "(" + span.target + ")"; break;
                case md::SpanKind::Emphasis: text += "*" + shown(span.children) + "*"; break;
                default: text += shown(span.children); break;
                }
            return text;
        }
        /// Paragraphs by lines; what is quoted stands between "{" and "}".
        static std::string shown(const md::Block& block)
        {
            std::string text = block.spans.empty() ? block.text : shown(block.spans);
            if (block.kind == md::BlockKind::Heading)
                text = "# " + text;
            if (!text.empty())
                text += "\n";
            for (const auto& child : block.children)
                text += shown(child);
            return block.kind == md::BlockKind::Quote ? "{\n" + text + "}\n" : text;
        }
        /// The text of a note as it is shown.
        std::string page(Id id, const std::function<bool(Id)>& seen = {})
        {
            std::string text;
            for (const auto& block : md::parse(store.note(id)->content).children)
            {
                const auto other = noteembed::expand(store, block, id, seen);
                text += shown(other ? *other : block);
            }
            return text;
        }
        std::string titles(const std::vector<NoteInfo>& notes)
        {
            std::string text;
            for (const auto& note : notes)
                text += note.title + ";";
            return text;
        }
    };
}

TEST_F(NoteEmbedTest, ShowsTheTextOfAnotherNote)
{
    const Id soup = add("Soup", "Boil water.\n\n# Salt\n\nA little."), menu = add("Menu", "Before ![[Soup]] behind");
    EXPECT_EQ(page(menu), "Before\n{\n[[" + uuid(soup) + "|Soup]]\nBoil water.\n# Salt\nA little.\n}\nbehind\n");
    store.setContent(soup, "Cold.");
    EXPECT_NE(page(menu).find("Cold."), std::string::npos) << "there is only one text";
    store.setContent(menu, "![[soup|the first course]]\n![[" + uuid(soup) + "]]");
    EXPECT_EQ(page(menu), "{\n[[" + uuid(soup) + "|the first course]]\nCold.\n}\n{\n[[" + uuid(soup) + "|Soup]]\nCold.\n}\n");
    store.setContent(menu, "no `![[Soup]]`");
    EXPECT_EQ(page(menu).find("Cold"), std::string::npos);
}

TEST_F(NoteEmbedTest, ShowsWhatStandsBelowAHeading)
{
    const Id soup = add("Soup", "first\n\n# One\n\none\n\n## Below\n\nbelow\n\n# Two\n\ntwo\n\n> # Quoted\n>\n> inside\n\nlast"), menu = add("Menu");
    const auto part = [&](const std::string& heading) {
        store.setContent(menu, "![[Soup#" + heading + "]]");
        return page(menu);
    };
    const auto box = [&](const std::string& heading, const std::string& text) { return "{\n[[" + uuid(soup) + "#" + heading + "|Soup › " + heading + "]]\n" + text + "}\n"; };
    EXPECT_EQ(part("One"), box("One", "one\n# Below\nbelow\n"));
    EXPECT_EQ(part("Below"), box("Below", "below\n"));
    EXPECT_EQ(part("Two"), box("Two", "two\n{\n# Quoted\ninside\n}\nlast\n"));
    EXPECT_EQ(part("Quoted"), box("Quoted", "inside\n"));
    EXPECT_EQ(part("None"), box("None", "*The note has no heading of this name.*\n"));
    store.setContent(menu, "# Mine\n\nmine\n\n# Again\n\n![[#Mine]]");
    EXPECT_NE(page(menu).find("|Menu › Mine]]\nmine\n}"), std::string::npos) << page(menu);
}

TEST_F(NoteEmbedTest, WhatIsEmbeddedMeansItsOwnNote)
{
    const Id other = store.createTree("Other").id;
    const Id far = add("Pan", "", other), soup = add("Soup", "[[Pan]] [[#Salt]] [[none]] ![[pan.png]] ![](attachment:pan.png) ![](pan.png) ![](https://a.b/c.png) [x](attachment:a.pdf)\n\n- [ ] stir\n\n# Salt", other);
    const Id menu = add("Menu", "![[Soup]]");
    store.addAttachment(soup, "pan.png", 1);
    const std::string file = uuid(soup) + "/pan.png", text = page(menu);
    EXPECT_NE(text.find("[[" + uuid(far) + "|Pan]] [[" + uuid(soup) + "#Salt|Salt]] [[none|none]] ![[" + file + "|pan.png]] <attachment:" + file + "> <attachment:" + file + "> <https://a.b/c.png> (attachment:" + uuid(soup) + "/a.pdf)"), std::string::npos) << text;
    EXPECT_EQ(store.attachmentMeant(menu, file)->noteId, soup);
    EXPECT_TRUE(store.meansFile(menu, file));
    EXPECT_FALSE(store.attachmentMeant(menu, uuid(soup) + "/none.png"));

    const auto shown = noteembed::expand(store, md::parse("![[Soup]]").children.at(0), menu);
    ASSERT_TRUE(shown);
    const auto& list = shown->children.at(0).children.at(2);
    ASSERT_TRUE(list.children.at(0).task);
    EXPECT_EQ(list.children.at(0).taskOffset, md::SourcePlace::UNKNOWN) << "the box is in no place of this text";
}

TEST_F(NoteEmbedTest, TablesOfNotesAreThoseOfTheirNote)
{
    const Id garden = add("Garden", "```notes\nbelow:this\n```");
    store.createNote(tree, garden, "Apple");
    const Id menu = add("Menu", "![[Garden]]");
    store.createNote(tree, menu, "Bread");
    const std::string text = page(menu);
    EXPECT_NE(text.find("Apple"), std::string::npos) << text;
    EXPECT_EQ(text.find("Bread"), std::string::npos) << text;
}

TEST_F(NoteEmbedTest, NothingIsShownInsideOfItself)
{
    const Id a = add("A", "a ![[B]]"), b = add("B", "b ![[A]]");
    EXPECT_EQ(page(a), "a\n{\n[[" + uuid(b) + "|B]]\nb\n{\n[[" + uuid(a) + "|A]]\n*This is not shown again, as the text would contain itself.*\n}\n}\n");
    store.setContent(a, "# One\n\n![[#One]]");
    EXPECT_NE(page(a).find("not shown again"), std::string::npos);

    // A long chain, and one that doubles with every step.
    for (int i = 0; i < 12; ++i)
        add("N" + std::to_string(i), "n" + std::to_string(i) + "\n\n![[N" + std::to_string(i + 1) + "]] ![[N" + std::to_string(i + 1) + "]] ![[N" + std::to_string(i + 1) + "]] ![[N" + std::to_string(i + 1) + "]]");
    const std::string text = page(add("Chain", "![[N0]]"));
    EXPECT_NE(text.find("n4\n"), std::string::npos);
    EXPECT_EQ(text.find("n5\n"), std::string::npos);
    EXPECT_NE(text.find("Notes are not shown deeper in each other."), std::string::npos);
    EXPECT_NE(text.find("No more notes are shown here."), std::string::npos);
}

TEST_F(NoteEmbedTest, WhatIsNotToBeSeenIsNotShown)
{
    const Id secret = add("Secret", "the treasure"), empty = add("Empty"), page1 = add("Page", "![[Secret]]\n\n![[Empty]]\n\n![[Nowhere]]");
    store.choosePassword("password");
    store.encrypt({secret});
    std::string text = page(page1);
    EXPECT_EQ(text.find("treasure"), std::string::npos) << "also while the notes are unlocked";
    EXPECT_NE(text.find("The text of this note is encrypted."), std::string::npos);
    EXPECT_NE(text.find("There is no text yet."), std::string::npos);
    EXPECT_NE(text.find("[[Nowhere|Nowhere]]"), std::string::npos);
    store.decrypt({secret});
    EXPECT_NE(page(page1).find("treasure"), std::string::npos);
    text = page(page1, [&](Id id) { return id != secret && id != empty; });
    EXPECT_EQ(text, "[[Secret|Secret]]\n[[Empty|Empty]]\n[[Nowhere|Nowhere]]\n");
}

TEST_F(NoteEmbedTest, CountsAsALink)
{
    const Id soup = add("Soup"), menu = add("Menu", "![[Soup]] ![[Bread]] ![[picture.png]] ![[gone.pdf|300]] `![[code]]`");
    EXPECT_EQ(titles(store.backlinks(soup)), "Menu;");
    ASSERT_EQ(store.wantedNotes(tree).size(), 1u) << "what looks like a file is not wanted as a note";
    EXPECT_EQ(store.wantedNotes(tree).front().title, "Bread");

    // The links follow a new title, also one that no such link can have.
    store.setTitle(soup, "Cold soup", true);
    EXPECT_NE(store.note(menu)->content.find("![[Cold soup]]"), std::string::npos) << store.note(menu)->content;
    store.setTitle(soup, "[]", true);
    EXPECT_NE(store.note(menu)->content.find("![[" + uuid(soup) + "]]"), std::string::npos) << store.note(menu)->content;
    EXPECT_EQ(titles(store.backlinks(soup)), "Menu;");
}

TEST_F(NoteEmbedTest, AnAttachmentComesBeforeANote)
{
    const Id menu = add("Menu", "![[Plan]] ![[node.js]]"), plan = add("Plan", "of the note");
    EXPECT_EQ(titles(store.backlinks(plan)), "Menu;");
    const auto file = store.addAttachment(menu, "Plan", 1);
    EXPECT_TRUE(store.backlinks(plan).empty());
    EXPECT_EQ(page(menu), "![[Plan|Plan]] ![[node.js|node.js]]\n");
    store.setTitle(plan, "Plans", true);
    EXPECT_EQ(store.note(menu)->content, "![[Plan]] ![[node.js]]") << "the attachment has kept its name";
    store.setTitle(plan, "Plan", true);
    store.removeAttachment(file.id);
    EXPECT_EQ(titles(store.backlinks(plan)), "Menu;");

    // What looks like a file is a note as soon as there is one.
    EXPECT_TRUE(store.wantedNotes(tree).empty());
    const Id node = add("Node.js", "a runtime");
    EXPECT_EQ(titles(store.backlinks(node)), "Menu;");
    EXPECT_NE(page(menu).find("a runtime"), std::string::npos);
}

TEST_F(NoteEmbedTest, ANewTitleDoesNotMeanAnAttachment)
{
    const Id plan = add("Plan", "of the note\n\n# Part\n\npart"), menu = add("Menu", "![[Plan]] ![[Plan#Part]] ![[Plan|big]] [[Plan]]"), other = add("Other", "![[Plan]]");
    store.addAttachment(menu, "photo.png", 1);
    store.addAttachment(menu, "a b.png#Part", 1);
    store.setTitle(plan, "photo.png", true);
    EXPECT_EQ(store.note(menu)->content, "![[" + uuid(plan) + "]] ![[photo.png#Part]] ![[" + uuid(plan) + "|big]] [[photo.png]]");
    EXPECT_EQ(store.note(other)->content, "![[photo.png]]") << "it has no such file";
    EXPECT_EQ(titles(store.backlinks(plan)), "Menu;Other;");
    EXPECT_NE(page(menu).find("of the note"), std::string::npos);
    store.setTitle(plan, "a b.png", true);
    EXPECT_EQ(store.note(menu)->content, "![[" + uuid(plan) + "]] ![[" + uuid(plan) + "#Part]] ![[" + uuid(plan) + "|big]] [[a b.png]]");
}

TEST_F(NoteEmbedTest, WhatIsShownIsAlsoALink)
{
    // Each of them looks like a file, or like a heading that does, until there is such a note.
    const std::vector<std::array<std::string, 3>> all{{"![[Žluťoučký.txt]]", "Žluťoučký.txt", "![[Kůň 1]]"}, {"![[ŘEKA.txt]]", "řeka.TXT", "![[Kůň 2]]"}, {"![[  file.txt | x]]", "File.txt", "![[Kůň 3|x]]"}, {"![[Yard#main.cpp]]", "Yard", "![[Kůň 4#main.cpp]]"}};
    int number = 0;
    for (const auto& [text, title, renamed] : all)
    {
        SCOPED_TRACE(text);
        const Id menu = add("Menu", text), there = add(title, "# main.cpp\n\nwhat is there");
        EXPECT_NE(page(menu).find("what is there"), std::string::npos) << page(menu);
        EXPECT_EQ(titles(store.backlinks(there)), "Menu;");
        store.setTitle(there, "Kůň " + std::to_string(++number), true);
        EXPECT_EQ(store.note(menu)->content, renamed);
    }
}

TEST_F(NoteEmbedTest, IsALinkToWhatTheParserReads)
{
    // The text of a link may be written with entities and backslashes. Both kinds of links are kept as they are shown.
    const std::vector<std::array<std::string, 3>> all{{"![[A&amp;B.txt]]", "A&B.txt", "![[Soup]]"}, {"![[A&amp;B|x &amp; y]]", "A&B", "![[Soup|x &amp; y]]"}, {"![[&#381;ito]]", "Žito", "![[Soup]]"},
                                                      {"![[a\\_b.txt#c]]", "a_b.txt", "![[Soup#c]]"}, {"![[a\\_b.txt]]", "a_b.txt", "![[Soup]]"}, {"[[a\\_b\\*]]", "a_b*", "[[Soup]]"}, {"[[a\\_b|c\\_d]]", "a_b", "[[Soup|c\\_d]]"}, {"x [[a[1]]] y", "a[1]", "x [[Soup]] y"},
                                                      {"| x |\n|---|\n| ![[A&amp;B\\|y]] |", "A&B", "| x |\n|---|\n| ![[Soup\\|y]] |"}};
    for (const bool isLater : {true, false})
        for (const auto& [text, title, renamed] : all)
        {
            SCOPED_TRACE(text + (isLater ? " before" : " after"));
            Id menu = isLater ? add("Menu", text) : 0;
            const Id there = add(title, "what is there");
            if (!isLater)
                menu = add("Menu", text);
            EXPECT_EQ(titles(store.backlinks(there)), "Menu;");
            EXPECT_TRUE(isLater || store.wantedNotes(tree).empty());
            store.setTitle(there, "Soup", true);
            EXPECT_EQ(store.note(menu)->content, renamed);
            for (const Id id : {menu, there})
            {
                store.trashNote(id);
                store.purgeNote(id);
            }
        }
}

TEST_F(NoteEmbedTest, ANewTitleIsReadAsItIsWritten)
{
    // Between "![[" and "]]" signs of markdown keep their meaning, also together with others in the text.
    for (const std::string title : {"A&amp;B", "*x*", "_x_", "a<b>c</b>", "std::vector<int>", "a`b", "a*b", "a_b", "~x~", "https://a.org", "www.a.org", "x\\_y", "R&D"})
    {
        SCOPED_TRACE(title);
        const Id soup = add("Soup", "hot"), menu = add("Menu", "*one* ![[Soup]] two* ~ ` ![[Soup]]\n\n![[Soup|first course]]\n\n[[Soup]]");
        store.setTitle(soup, title, true);
        const auto links = store.linksIn(menu, store.note(menu)->content);
        EXPECT_EQ(links.size(), 4u) << store.note(menu)->content;
        for (const auto& link : links)
            EXPECT_EQ(titles(store.resolveLink(link.target, menu)), title + ";") << store.note(menu)->content;
        const std::string text = page(menu);
        std::size_t shown = 0;
        for (auto at = text.find("hot"); at != std::string::npos; at = text.find("hot", at + 1))
            ++shown;
        EXPECT_EQ(shown, 3u) << text;
        for (const Id id : {menu, soup})
        {
            store.trashNote(id);
            store.purgeNote(id);
        }
    }
}
