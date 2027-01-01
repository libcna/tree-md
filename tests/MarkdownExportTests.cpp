#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>

#include "RemovedDirectory.hpp"
#include "treemd/core/MarkdownExport.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace fs = std::filesystem;

namespace
{
    class MarkdownExportTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{fs::temp_directory_path() / ("treemd-export-" + newUuid())};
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
        MarkdownExport run(Id id) { return exportMarkdown(vault, {id}, root / "out"); }
        std::string read(const fs::path& path) const
        {
            std::ifstream in(root / "out" / path, std::ios::binary);
            EXPECT_TRUE(in) << path;
            return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        }
        std::string body(const fs::path& path) const
        {
            const std::string text = read(path);
            return text.substr(text.find("\n---\n\n") + 6);
        }
        std::vector<std::string> made() const
        {
            std::vector<std::string> files;
            for (const auto& entry : fs::recursive_directory_iterator(root / "out"))
                if (entry.is_regular_file())
                    files.push_back(entry.path().lexically_relative(root / "out").generic_string());
            std::ranges::sort(files);
            return files;
        }
        using Files = std::vector<std::string>;
    };
}

TEST_F(MarkdownExportTest, TheDirectoriesAreTheTree)
{
    const Id book = add("Book", "See [[Chapter 1]], [[std::vector|the vector]] and [[Elsewhere]].");
    add("Chapter 1", "Back to [[Book]], on to [[std::vector]].", book);
    const Id second = add("Chapter 2", "", book);
    add("std::vector", "Up: [[Chapter 1]], [[Book|top_level]]", second);
    add("Elsewhere", "secret");
    const auto result = run(book);
    EXPECT_EQ(result.notes, 4);
    EXPECT_EQ(result.outside, 1);
    EXPECT_EQ(result.note, root / "out/Book/Book.md");
    EXPECT_EQ(made(), (Files{"Book/Book.md", "Book/Chapter 1.md", "Book/Chapter 2/Chapter 2.md", "Book/Chapter 2/std-vector.md"}));
    EXPECT_EQ(body("Book/Book.md"), "See [Chapter 1](Chapter%201.md), [the vector](Chapter%202/std-vector.md) and [[Elsewhere]].\n");
    EXPECT_EQ(body("Book/Chapter 1.md"), "Back to [Book](Book.md), on to [std::vector](Chapter%202/std-vector.md).\n");
    EXPECT_EQ(body("Book/Chapter 2/std-vector.md"), "Up: [Chapter 1](../Chapter%201.md), [top\\_level](../Book.md)\n");
    EXPECT_EQ(run(book).path.filename(), "Book (2)") << "nothing is overwritten";
}

TEST_F(MarkdownExportTest, AttachmentsLieBesideTheNote)
{
    const Id note = add("Trip");
    vault.attachData(note, "my map.png", "PNG");
    vault.attachData(note, "plan.pdf", "PDF");
    vault.attachData(note, "Day.md", "a file, not a note");
    store.setContent(note, "![[my map.png]] ![[plan.pdf]] [the plan](attachment:plan.pdf) ![x](plan.pdf) ![[gone.png]]\n\n`![[my map.png]]` and `(attachment:plan.pdf)`");
    add("Day", "text", note);
    const auto result = run(note);
    EXPECT_EQ(result.files, 3);
    EXPECT_EQ(made(), (Files{"Trip/Day (2).md", "Trip/Day.md", "Trip/Trip.md", "Trip/my map.png", "Trip/plan.pdf"}));
    EXPECT_EQ(read("Trip/my map.png"), "PNG");
    EXPECT_EQ(body("Trip/Trip.md"), "![my map.png](my%20map.png) [plan.pdf](plan.pdf) [the plan](./plan.pdf) ![x](plan.pdf) ![[gone.png]]\n\n`![[my map.png]]` and `(attachment:plan.pdf)`\n") << "code stays";
}

TEST_F(MarkdownExportTest, TagsAndPropertiesStandAtTheBeginning)
{
    const Id note = add("The \"one\"", "text");
    store.addTag(note, "stl & co");
    store.addTag(note, "work");
    store.setProperty(note, "status", "to: do #1");
    store.setProperty(note, "due", "2026-12-24");
    store.setProperty(note, "never", "2026-02-31");
    store.setProperty(note, "odd", "a\u2028b\u0085c\uFEFF");
    store.setProperty(note, "pages", "12");
    store.setProperty(note, "version", "1.10");
    store.setProperty(note, "Title", "other");
    store.setProperty(note, "my key", "x");
    store.setProperty(note, "no", "x");
    const auto result = run(note);
    EXPECT_EQ(made(), (Files{"The -one-.md"})) << "one file is enough";
    const std::string text = read("The -one-.md");
    EXPECT_TRUE(startsWith(text, "---\ntitle: \"The \\\"one\\\"\"\ntags:\n")) << text;
    for (const char* line : {"  - \"stl & co\"\n", "  - \"work\"\n", "\nstatus: \"to: do #1\"\n", "\ndue: \"2026-12-24\"\n", "\nnever: \"2026-02-31\"\n", "\nodd: \"a\\u2028b\\x85c\\uFEFF\"\n", "\npages: 12\n", "\nversion: \"1.10\"\n", "\nproperty-Title: \"other\"\n", "\n\"my key\": \"x\"\n", "\n\"no\": \"x\"\n"})
        EXPECT_NE(text.find(line), std::string::npos) << line << text;
    EXPECT_TRUE(text.ends_with("\n---\n\ntext\n"));
    EXPECT_EQ(result.path, result.note);
}

TEST_F(MarkdownExportTest, AliasesStandAtTheBeginningAndLinksByThemWork)
{
    const Id top = add("Top"), note = add("std::vector", "text", top);
    store.setProperty(top, "aliases", "a property");
    store.addAlias(note, "vec; [dynamic]");
    store.addAlias(note, "vec");
    store.setProperty(note, "Aliases", "other");
    store.setContent(top, "[[vec]]");
    (void)run(top);
    const auto files = made();
    const auto file = std::ranges::find_if(files, [](const std::string& each) { return each.find("vector") != std::string::npos; });
    ASSERT_NE(file, files.end());
    const std::string text = read(*file);
    EXPECT_NE(text.find("\naliases:\n  - \"vec; [dynamic]\"\n  - \"vec\"\n"), std::string::npos) << text;
    EXPECT_NE(text.find("\nproperty-Aliases: \"other\"\n"), std::string::npos) << text;
    EXPECT_NE(read("Top/Top.md").find("\naliases: \"a property\"\n"), std::string::npos);
    EXPECT_NE(read("Top/Top.md").find("[vec]("), std::string::npos) << read("Top/Top.md");
}

TEST_F(MarkdownExportTest, ALinkLeadsToTheOtherNoteOfTheSameName)
{
    const Id top = add("Top");
    add("Same", "[[Same|here]]", top);
    add("Same", "second", top);
    (void)run(top);
    EXPECT_EQ(body("Top/Same.md"), "[here](Same%20%282%29.md)\n");
}

TEST_F(MarkdownExportTest, SeveralNotesGoTogether)
{
    const Id a = add("A", "[[C]] [[Other]]"), b = add("B");
    add("C", "[[A]]", b);
    add("Other");
    const auto result = exportMarkdown(vault, {a, b}, root / "out");
    const std::string name = tree.name;
    EXPECT_EQ(result.notes, 3);
    EXPECT_EQ(result.outside, 1);
    EXPECT_EQ(result.path, root / "out" / name);
    EXPECT_EQ(result.note, root / "out" / name / "A.md");
    EXPECT_EQ(body(name + "/A.md"), "[C](B/C.md) [[Other]]\n");
    EXPECT_EQ(body(name + "/B/C.md"), "[A](../A.md)\n");
    EXPECT_NE(read(name + "/B/B.md").find("\norder: 2\n"), std::string::npos);
}

TEST_F(MarkdownExportTest, EqualNamesAndTablesWork)
{
    const Id top = add("Top");
    const Id a = add("Same", "first", top);
    const Id b = add("Same", "second", top);
    store.setContent(top, "| x |\n| - |\n| [[" + store.info(a)->uuid + "\\|a]] [[" + store.info(b)->uuid + "]] |\n\n[[Same]]");
    const auto result = run(top);
    EXPECT_EQ(body("Top/Top.md"), "| x |\n| - |\n| [a](Same.md) [Same](Same%20%282%29.md) |\n\n[[Same]]\n");
    EXPECT_EQ(result.outside, 1) << "it could be either";
    EXPECT_THROW((void)exportMarkdown(vault, {top}, root / "nowhere"), ModelError);
}

TEST_F(MarkdownExportTest, OnlyWhatIsALinkToAFileIsReplaced)
{
    const Id note = add("N");
    (void)vault.attachData(note, "a.png", "x");
    (void)vault.attachData(note, "b.txt", "x");
    store.setContent(note, "![p](attachment:a.png) `![p](attachment:a.png)` attachment:a.png [q][r] [q][r]\n\n    [c](attachment:b.txt)\n\n"
                           "| ![[a.png\\|30]] | ![[b.txt]] |\n|---|---|\n| `![[b.txt]]` | ![[none.txt]] |\n\n[x](<attachment:b.txt> \"attachment:b.txt\") [y](attachment:attachment:b.txt)\n\n[r]: attachment:b.txt\n");
    (void)run(note);
    const std::string text = read("N/N.md");
    EXPECT_EQ(text.substr(text.find("\n---\n\n") + 6), "![p](./a.png) `![p](attachment:a.png)` attachment:a.png [q][r] [q][r]\n\n    [c](attachment:b.txt)\n\n"
                                                      "| ![a.png\\|30](a.png) | [b.txt](b.txt) |\n|---|---|\n| `![[b.txt]]` | ![[none.txt]] |\n\n[x](<./b.txt> \"attachment:b.txt\") [y](./attachment:b.txt)\n\n[r]: ./b.txt\n");
}

TEST_F(MarkdownExportTest, ALinkLeadsToTheFileOfExactlyThisName)
{
    const Id note = add("N");
    for (const char* name : {"Photo.png", "photo.png", "Only.png", "a b.png"})
        (void)vault.attachData(note, name, name);
    if (std::filesystem::exists(vault.attachmentsDirectory() / store.info(note)->uuid / "PHOTO.PNG"))
        GTEST_SKIP() << "this system does not tell the names apart";
    store.setContent(note, "![[photo.png]] ![[Photo.png]] ![[PHOTO.png]] ![[only.png]] ![[a%20b.png]]");
    (void)run(note);
    EXPECT_TRUE(read("N/N.md").ends_with("\n![photo.png](photo.png) ![Photo.png](Photo.png) ![[PHOTO.png]] ![only.png](Only.png) ![a%20b.png](a%20b.png)\n")) << read("N/N.md");
    EXPECT_EQ(read("N/photo.png"), "photo.png");
    EXPECT_EQ(read("N/Photo.png"), "Photo.png");
}

TEST_F(MarkdownExportTest, ThousandsOfLinksTakeNoTime)
{
    const Id note = add("N");
    (void)vault.attachData(note, "a.png", "x");
    std::string text, wanted;
    for (int i = 0; i < 4000; ++i)
        text += "See ![p](attachment:a.png) and ![[a.png]].\n\n", wanted += "See ![p](./a.png) and ![a.png](a.png).\n\n";
    store.setContent(note, text);
    const auto begin = std::chrono::steady_clock::now();
    (void)run(note);
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(3)) << "it took minutes when the text was parsed for each of them";
    EXPECT_TRUE(read("N/N.md").ends_with(wanted));
}

TEST_F(MarkdownExportTest, NothingIsMixedUpWhereNamesAreTaken)
{
    const Id note = add("Alone", "To [[Alone]].");
    std::ofstream(root / "out" / "Alone.md") << "of somebody else";
    EXPECT_EQ(run(note).note.filename(), "Alone (2).md");
    EXPECT_EQ(body("Alone (2).md"), "To [Alone](Alone%20%282%29.md).\n");
    EXPECT_EQ(read("Alone.md"), "of somebody else");

    const Id keys = add("Keys");
    for (const char* key : {"title", "property-title", "Title", "id"})
        store.setProperty(keys, key, key);
    run(keys);
    const std::string head = read("Keys.md");
    std::set<std::string> found;
    std::istringstream lines(head);
    for (std::string line; std::getline(lines, line);)
        if (const auto colon = line.find(": "); colon != std::string::npos)
        {
            EXPECT_TRUE(found.insert(line.substr(0, colon)).second) << line;
        }
    EXPECT_NE(head.find("property-title: \"property-title\"\n"), std::string::npos) << head;
    EXPECT_NE(head.find("property-property-title: \"title\"\n"), std::string::npos) << head;
}

TEST_F(MarkdownExportTest, LinksToHeadingsLeadThere)
{
    const Id book = add("Book", "# Start\n\n[[Chapter#Two words!]] [[Chapter#Two words!|here]] [[#start]] [[Chapter#none]]");
    add("Chapter", "# One\n\n## Two *words*!\n\n## Two words!", book);
    run(book);
    EXPECT_EQ(body("Book/Book.md"), "# Start\n\n[Chapter › Two words!](Chapter.md#two-words) [here](Chapter.md#two-words) [start](#start) [Chapter › none](Chapter.md)\n");
}

TEST_F(MarkdownExportTest, AHeadingWithALinkInItIsFound)
{
    const Id book = add("Book"), other = add("Named Destination", "# [[Book#Start]]", book);
    const std::string uuid = store.info(other)->uuid;
    store.setContent(book, "# Start\n\n# [[" + uuid + "]]\n\n# [[" + uuid + "|Named destination]]\n\n# [[#Start]]\n\n[[#" + uuid + "|a]] [[#Named destination|b]] [[##Start|c]] [[Named Destination#Book#Start|d]]");
    run(book);
    const std::string text = body("Book/Book.md");
    EXPECT_NE(text.find("# [Named Destination](Named%20Destination.md)\n"), std::string::npos) << text;
    EXPECT_NE(text.find("[a](#named-destination) [b](#named-destination-1)"), std::string::npos) << text;
}

TEST_F(MarkdownExportTest, NotesInsideOfOthersBecomeLinks)
{
    const Id top = add("Top", "![[Soup]] ![[Soup#Boil it]] ![[Soup|300]] ![[Soup|the soup]] ![[Hidden]] ![[gone.png]] `![[Soup]]`");
    add("Soup", "# Boil it", top);
    add("Hidden");
    run(top);
    EXPECT_EQ(body("Top/Top.md"), "[Soup](Soup.md) [Soup › Boil it](Soup.md#boil-it) [Soup](Soup.md) [the soup](Soup.md) ![[Hidden]] ![[gone.png]] `![[Soup]]`\n");
}
