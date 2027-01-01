#include <gtest/gtest.h>

#include <fstream>

#include "RemovedDirectory.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WebExport.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;
namespace fs = std::filesystem;

namespace
{
    class WebExportTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{fs::temp_directory_path() / ("treemd-web-" + newUuid())};
        Vault vault{root / "vault"};
        Store& store = vault.store();
        Tree tree = store.createTree("T");

        void SetUp() override { fs::create_directories(root / "out"); }
        Id add(const std::string& title, const std::string& content = {}, std::optional<Id> parent = std::nullopt)
        {
            const Id id = store.createNote(tree.id, parent, title).id;
            store.setContent(id, content);
            return id;
        }
        WebExport run(Id id) { return exportWeb(vault, {id}, root / "out", Settings().headingColors); }
        static std::string read(const fs::path& path)
        {
            std::ifstream in(path, std::ios::binary);
            EXPECT_TRUE(in) << path;
            return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }
        static bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
    };
}

TEST_F(WebExportTest, SeveralNotesGoTogether)
{
    const Id a = add("A", "See [[C]] and [[Other]]."), b = add("B"), c = add("C", "back to [[A]]", b);
    add("Other", "secret");
    store.addTag(a, "t");
    const auto result = exportWeb(vault, {a, b}, root / "out", Settings().headingColors);
    EXPECT_EQ(result.notes, 3);
    EXPECT_EQ(result.directory.filename(), "t") << "as the tree is called";
    const std::string index = read(result.index), first = read(result.directory / "pages/a.html"), last = read(result.directory / "pages/c.html");
    for (const char* page : {"a", "b", "c"})
        EXPECT_TRUE(has(index, std::string("href=\"pages/") + page + ".html\"")) << page;
    EXPECT_FALSE(has(index, "Other"));
    EXPECT_TRUE(has(first, "href=\"../pages/c.html\""));
    EXPECT_TRUE(has(first, "href=\"../style.css\""));
    EXPECT_TRUE(has(first, "href=\"../tags.html#tag-1\""));
    EXPECT_TRUE(has(first, "<span class=\"outside\">Other</span>"));
    EXPECT_TRUE(has(last, "href=\"../pages/a.html\""));
    store.trashNote(c);
    EXPECT_THROW((void)exportWeb(vault, {a, c}, root / "out", Settings().headingColors), ModelError);
}

TEST_F(WebExportTest, EveryNoteHasAPageInTheTree)
{
    const Id a = add("Kniha <o> C++", "Viz [[Vektor]] a [[Tajné]].\n\n## Část");
    const Id b = add("Vektor", "- [x] done\n\nback to [[Kniha <o> C++|the book]]", a);
    const Id c = add("Detail", "deep", b);
    add("Vektor", "", c);
    add("Tajné", "secret text");
    store.addTag(b, "stl & co");
    store.setProperty(b, "stav", "<hotovo>");

    const auto result = run(a);
    EXPECT_EQ(result.notes, 4);
    EXPECT_EQ(result.directory.filename(), "kniha-o-c");
    const std::string index = read(result.index), vector = read(result.directory / "pages/vektor.html"), detail = read(result.directory / "pages/detail.html");
    EXPECT_TRUE(fs::exists(result.directory / "pages/vektor-2.html")) << "the same title twice";

    EXPECT_TRUE(has(index, "<h1 class=\"title\">Kniha &lt;o&gt; C++</h1>"));
    EXPECT_TRUE(has(index, "<h2 id=\"část\">Část</h2>"));
    EXPECT_TRUE(has(index, "<span class=\"outside\">Tajné</span>")) << "a note that is not exported has no link";
    EXPECT_TRUE(has(vector, "<a href=\"../index.html\">the book</a>"));
    EXPECT_TRUE(has(vector, "<input type=\"checkbox\" disabled checked>"));
    EXPECT_TRUE(has(vector, "<tr><th>stav</th><td>&lt;hotovo&gt;</td></tr>"));
    EXPECT_TRUE(has(vector, "stl &amp; co</a>"));
    EXPECT_TRUE(has(vector, "<h2>Linked from</h2>"));
    EXPECT_TRUE(has(detail, "<p class=\"path\"><a href=\"../index.html\">Kniha &lt;o&gt; C++</a> › <a href=\"../pages/vektor.html\">Vektor</a> › Detail</p>"));
    EXPECT_TRUE(has(read(result.directory / "contents.html"), "pages/detail.html"));
    EXPECT_TRUE(has(read(result.directory / "tags.html"), "pages/vektor.html"));
    EXPECT_TRUE(has(read(result.directory / "style.css"), ".text h2 { color: #1c5fb0; }"));
    for (const auto& file : fs::recursive_directory_iterator(result.directory))
    {
        if (file.is_regular_file())
        {
            EXPECT_FALSE(has(read(file.path()), "secret text")) << file.path();
        }
    }
}

TEST_F(WebExportTest, AttachmentsGoWithTheirNotes)
{
    const Id a = add("A", "![[my picture.png]] ![[plan #1.pdf]] [as link](attachment:plan%20%231.pdf) ![[gone.png]]");
    vault.attachData(a, "my picture.png", "PNG");
    vault.attachData(a, "plan #1.pdf", "PDF");
    fs::remove(vault.attachmentFile(vault.attachData(a, "lost.txt", "x")));
    const auto result = run(a);
    EXPECT_EQ(result.files, 2);
    EXPECT_EQ(result.missing, 1);
    const std::string uuid = store.info(a)->uuid, page = read(result.index);
    EXPECT_TRUE(has(page, "<img src=\"files/" + uuid + "/my%20picture.png\" alt=\"my picture.png\">")) << page;
    EXPECT_TRUE(has(page, "<a href=\"files/" + uuid + "/plan%20%231.pdf\">as link</a>"));
    EXPECT_TRUE(has(page, "<span class=\"outside\">gone.png</span>"));
    EXPECT_EQ(read(result.directory / "files" / uuid / "plan #1.pdf"), "PDF");
}

TEST_F(WebExportTest, ALinkLeadsToTheOtherNoteOfTheSameName)
{
    const Id top = add("Top", "[[Same]]");
    add("Same", "[[Same|here]]", top);
    add("Same", "", top);
    const auto result = run(top);
    EXPECT_TRUE(has(read(result.index), "<span class=\"outside\">Same</span>")) << "one of two";
    EXPECT_TRUE(has(read(result.directory / "pages/same.html"), "same-2.html\">here</a>"));
}

TEST_F(WebExportTest, AddressesStayAsTheyAreWritten)
{
    const auto result = run(add("Top", "[a](https://example.org/[[[[value]]]]/b)"));
    const std::string page = read(result.index);
    EXPECT_TRUE(has(page, "https://example.org/") && has(page, "value") && !has(page, "xxxx")) << page;
}

TEST_F(WebExportTest, NothingDangerousGetsIntoThePages)
{
    const Id a = add("<script>alert(1)</script>", "[x](javascript:alert(1)) [y](file:///etc/passwd) ![z](/etc/passwd)\n\n<script>alert(2)</script>\n\n<img src=x onerror=alert(3)>\n\n```\"><b\n<i>\n```\n\n"
                                                  "[q](https://e.org/\"onmouseover=\"x)");
    store.setProperty(a, "\"><script>", "v");
    const std::string page = read(run(a).index);
    EXPECT_FALSE(has(page, "<script")) << page;
    EXPECT_FALSE(has(page, "javascript:"));
    EXPECT_FALSE(has(page, "/etc/passwd\""));
    EXPECT_FALSE(has(page, "onerror=alert(3)>"));
    EXPECT_FALSE(has(page, "\"onmouseover"));
}

TEST_F(WebExportTest, NothingIsOverwrittenOrLeftHalfDone)
{
    const Id a = add("A", "one");
    EXPECT_EQ(run(a).directory.filename(), "a");
    EXPECT_EQ(run(a).directory.filename(), "a-2");
    store.trashNote(a);
    EXPECT_THROW((void)run(a), ModelError);
    EXPECT_THROW((void)exportWeb(vault, {add("B")}, root / "missing", Settings().headingColors), ModelError);
    EXPECT_EQ(std::distance(fs::directory_iterator(root / "out"), fs::directory_iterator()), 2);
}

TEST_F(WebExportTest, LinksToHeadingsLeadThere)
{
    const Id book = add("Book", "# Start\n\n[[Chapter#two]] [[#start|up]] [[Chapter#none]]");
    const Id chapter = add("Chapter", "# One\n\n> ## Two\n\n## Two\n\n[[Book#Start]]", book);
    const auto result = run(book);
    const std::string index = read(result.index), page = read(result.directory / "pages/chapter.html");
    EXPECT_TRUE(has(index, "<h1 id=\"start\">Start</h1>"));
    EXPECT_TRUE(has(index, "<a href=\"pages/chapter.html#two\">Chapter › two</a> <a href=\"#start\">up</a> <a href=\"pages/chapter.html\">Chapter › none</a>")) << index;
    EXPECT_TRUE(has(page, "<h2 id=\"two\">Two</h2>"));
    EXPECT_TRUE(has(page, "<h2 id=\"two-1\">Two</h2>"));
    EXPECT_TRUE(has(page, "<a href=\"../index.html#start\">Book › Start</a>"));
    (void)chapter;
}

TEST_F(WebExportTest, ATableOfNotesHasOnlyThoseThatAreExported)
{
    const Id a = add("Garden", "```notes\ntree:this\ncolumns: title, linked-from, tree, status\n```\n");
    const Id apple = add("Apple", "See [[Garden]].", a);
    add("Diary <secret>", "[[Apple]]");
    store.setProperty(apple, "status", "<ripe>");
    const std::string index = read(run(a).index);
    EXPECT_TRUE(has(index, "<th>Linked from</th>"));
    EXPECT_TRUE(has(index, "<td><a href=\"pages/apple.html\">Apple</a></td><td></td><td></td><td>&lt;ripe&gt;</td>"));
    EXPECT_TRUE(has(index, ">Garden</a></td><td><a href=\"pages/apple.html\">Apple</a></td>"));
    EXPECT_FALSE(has(index, "Diary"));
    EXPECT_FALSE(has(index, "tree:this"));
}

TEST_F(WebExportTest, NotesInsideOfOthersAreShownInPlace)
{
    const Id top = add("Top", "# Mine\n\n![[Soup]]\n\n![[Hidden]]\n\n# Mine\n\n| a |\n|---|\n| ![[Soup]] |\n"), soup = add("Soup", "# Boil\n\n![[pot.png]] and [[#Boil]] ![[Hidden]]", top);
    add("Hidden", "the treasure");
    vault.attachData(soup, "pot.png", "PNG");
    const auto result = run(top);
    const std::string page = read(result.index), uuid = store.info(soup)->uuid;
    EXPECT_TRUE(has(page, "<blockquote>\n<p><strong><a href=\"pages/soup.html\">Soup</a></strong></p>\n<h1>Boil</h1>\n<p><img src=\"files/" + uuid + "/pot.png\" alt=\"pot.png\"> and <a href=\"pages/soup.html#boil\">Boil</a></p>")) << page;
    EXPECT_FALSE(has(page, "treasure")) << "a note that is not exported is not given away";
    EXPECT_TRUE(has(page, "<span class=\"outside\">Hidden</span>"));
    EXPECT_TRUE(has(page, "<h1 id=\"mine\">Mine</h1>") && has(page, "<h1 id=\"mine-1\">Mine</h1>")) << "the headings of the text itself are counted without those";
    EXPECT_TRUE(has(page, "<td><a href=\"pages/soup.html\">Soup</a></td>")) << "a cell has no room for a note";
    EXPECT_TRUE(has(read(result.directory / "pages/soup.html"), "<h2>Linked from</h2>"));
}

TEST_F(WebExportTest, ALinkInANoteThatIsShownMeansWhatItMeansThere)
{
    // The overview may mean both, and so it does where it is shown in one of them.
    const Id first = add("Project", "![[Overview]]\n\nmine: [[Project]]"), overview = add("Overview", "see [[Project]]\n\n# About [[Project]]", first), second = add("Project", "the second", first);
    (void)overview;
    (void)second;
    const std::string page = read(run(first).index);
    EXPECT_TRUE(has(page, "<p>see <span class=\"outside\">Project</span></p>")) << page;
    EXPECT_TRUE(has(page, "About <span class=\"outside\">Project</span>")) << page;
    EXPECT_TRUE(has(page, "mine: <a href=")) << "nobody links to the same note";
}
