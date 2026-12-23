#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>

#include "core/MarkdownExport.hpp"
#include "core/Util.hpp"

using namespace treemd;
namespace fs = std::filesystem;

namespace
{
    class MarkdownExportTest : public ::testing::Test
    {
    protected:
        fs::path root = fs::temp_directory_path() / ("treemd-export-" + newUuid());
        Vault vault{root / "vault"};
        Store& store = vault.store();
        Tree tree = store.createTree("T");

        void SetUp() override { fs::create_directories(root / "out"); }
        void TearDown() override { fs::remove_all(root); }
        Id add(const std::string& title, const std::string& content = {}, std::optional<Id> parent = std::nullopt)
        {
            const Id id = store.createNote(tree.id, parent, title).id;
            store.setContent(id, content);
            return id;
        }
        MarkdownExport run(Id id) { return exportMarkdown(vault, id, root / "out"); }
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
    store.setProperty(note, "pages", "12");
    store.setProperty(note, "version", "1.10");
    store.setProperty(note, "Title", "other");
    store.setProperty(note, "my key", "x");
    store.setProperty(note, "no", "x");
    const auto result = run(note);
    EXPECT_EQ(made(), (Files{"The -one-.md"})) << "one file is enough";
    const std::string text = read("The -one-.md");
    EXPECT_TRUE(startsWith(text, "---\ntitle: \"The \\\"one\\\"\"\ntags:\n")) << text;
    for (const char* line : {"  - \"stl & co\"\n", "  - \"work\"\n", "\nstatus: \"to: do #1\"\n", "\ndue: 2026-12-24\n", "\npages: 12\n", "\nversion: \"1.10\"\n", "\nproperty-Title: \"other\"\n", "\n\"my key\": \"x\"\n", "\n\"no\": \"x\"\n"})
        EXPECT_NE(text.find(line), std::string::npos) << line << text;
    EXPECT_TRUE(text.ends_with("\n---\n\ntext\n"));
    EXPECT_EQ(result.path, result.note);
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
    EXPECT_THROW((void)exportMarkdown(vault, top, root / "nowhere"), ModelError);
}
