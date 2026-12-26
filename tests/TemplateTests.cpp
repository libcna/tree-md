#include <gtest/gtest.h>

#include <fstream>
#include <set>

#include "RemovedDirectory.hpp"
#include "core/Sources.hpp"
#include "core/Templates.hpp"
#include "core/Util.hpp"
#include "core/WikiLink.hpp"

using namespace treemd;

namespace
{
    const Moment DAY{"2026-12-23", "18:05", "Wednesday"};

    class TemplateTest : public ::testing::Test
    {
    protected:
        RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-templates-" + newUuid())};
        Vault vault{root};
        Store& store = vault.store();
        Id tree = store.createTree("T").id;
    };
}

TEST(Templates, NamesInBracesAreFilledIn)
{
    const auto filled = fill("# {{title}}\n{{ Date }} {{time}} {{weekday}} {{other}} {{cursor}}here {{", "T", DAY);
    EXPECT_EQ(filled.text, "# T\n2026-12-23 18:05 Wednesday {{other}} here {{");
    ASSERT_TRUE(filled.caret.has_value());
    EXPECT_EQ(filled.text.substr(*filled.caret), "here {{");
    const Moment now = Moment::now();
    EXPECT_EQ(now.date.size(), 10u);
    EXPECT_EQ(now.time.size(), 5u);
}

TEST_F(TemplateTest, ANoteTakesOverWhatTheTemplateHas)
{
    const Id model = store.createNote(tree, std::nullopt, "Meeting").id;
    store.setContent(model, "{{title}} on {{date}}: {{cursor}}");
    store.addTag(model, "Template");
    store.addTag(model, "work");
    store.setProperty(model, "date", "{{date}}");
    vault.attachData(model, "form.txt", "x");
    const auto created = createFromTemplate(vault, model, tree, std::nullopt, "Team", Store::AT_END, DAY);
    EXPECT_EQ(store.note(created.id)->content, "Team on 2026-12-23: ");
    EXPECT_EQ(created.caret, 20u);
    EXPECT_EQ(store.tags(created.id), (std::vector<std::string>{"work"}));
    EXPECT_EQ(store.properties(created.id), (std::vector<Property>{{"date", "2026-12-23"}}));
    EXPECT_EQ(store.attachments(created.id).size(), 1u);
}

TEST_F(TemplateTest, EveryDayHasOneNote)
{
    const auto first = dailyNote(vault, tree, DAY);
    EXPECT_FALSE(first.existed);
    EXPECT_EQ(store.pathText(first.id), "T / Daily notes / 2026-12-23");
    EXPECT_TRUE(dailyNote(vault, tree, DAY).existed);
    EXPECT_EQ(dailyNote(vault, tree, DAY).id, first.id);

    const Id model = store.createNote(tree, std::nullopt, "daily NOTE").id;
    store.addTag(model, TEMPLATE_TAG);
    store.setContent(model, "Plans for {{weekday}}");
    // The parent may be renamed and moved.
    const auto parent = *store.info(first.id)->parentId;
    store.setTitle(parent, "Diary");
    const auto next = dailyNote(vault, tree, {"2026-12-24", "08:00", "Thursday"});
    EXPECT_EQ(store.pathText(next.id), "T / Diary / 2026-12-24");
    EXPECT_EQ(store.note(next.id)->content, "Plans for Thursday");
    EXPECT_EQ(store.children(tree, parent).front().id, next.id) << "the newest day first";
    store.trashNote(parent);
    EXPECT_EQ(store.pathText(dailyNote(vault, tree, DAY).id), "T / Daily notes / 2026-12-23");
}

TEST_F(TemplateTest, HalfANoteIsNeverMade)
{
    const Id model = store.createNote(tree, std::nullopt, "Daily note").id;
    store.addTag(model, TEMPLATE_TAG);
    vault.attachData(model, "form.txt", "x");
    // What is attached second cannot be stored, as if the disk was full.
    vault.attachData(model, "plan.txt", "y");
    store.database().execute("CREATE TEMP TRIGGER full BEFORE INSERT ON attachment WHEN NEW.file_name = 'plan.txt' BEGIN SELECT RAISE(ABORT, 'full'); END");
    const auto folders = [&] { return std::distance(std::filesystem::directory_iterator(vault.attachmentsDirectory()), std::filesystem::directory_iterator()); };
    EXPECT_ANY_THROW((void)createFromTemplate(vault, model, tree, std::nullopt, "Team", Store::AT_END, DAY));
    EXPECT_ANY_THROW((void)dailyNote(vault, tree, DAY));
    EXPECT_EQ(store.noteCount(), 1) << "also no 'Daily notes'";
    EXPECT_EQ(folders(), 1);
    store.database().execute("DROP TRIGGER full");
    // All goes well until the very end.
    store.database().execute("CREATE TABLE late (note INTEGER REFERENCES note(id) DEFERRABLE INITIALLY DEFERRED);"
                             "CREATE TEMP TRIGGER late BEFORE INSERT ON attachment BEGIN INSERT INTO late VALUES (-1); END");
    EXPECT_ANY_THROW((void)dailyNote(vault, tree, DAY));
    EXPECT_ANY_THROW((void)createFromTemplate(vault, model, tree, std::nullopt, "Team", Store::AT_END, DAY));
    EXPECT_EQ(store.noteCount(), 1);
    EXPECT_EQ(folders(), 1);
    store.database().execute("DROP TRIGGER late");
    EXPECT_EQ(store.attachments(dailyNote(vault, tree, DAY).id).size(), 2u);
}

TEST_F(TemplateTest, ACopyHasTheTextAndItsFiles)
{
    const Id parent = store.createNote(tree, std::nullopt, "Kitchen").id, soup = store.createNote(tree, parent, "Soup").id;
    (void)store.createNote(tree, parent, "Tea");
    (void)store.createNote(tree, soup, "below");
    for (const char* file : {"a.png", "my plan.pdf", "b.png", "unused.txt", "in code.png"})
        vault.attachData(soup, file, std::string("data of ") + file);
    const std::string text = "# {{title}}\n\n![[a.png|300]] and > [the plan](attachment:my%20plan.pdf)\n\n| x |\n|---|\n| ![](b.png) |\n\n`![[in code.png]]` [[Soup]]\n";
    store.setContent(soup, text);
    store.addTag(soup, "hot");
    store.setProperty(soup, "icon", "🍲");
    store.addAlias(soup, "Broth");
    store.setFavorite(soup, true);
    Sources sources(store);
    Source book;
    book.title = "The book";
    Citation citation;
    citation.noteId = soup;
    citation.source.id = sources.save(book);
    (void)sources.cite(citation);
    vault.setProtected(soup, true, false);

    const Id copy = duplicateNote(vault, soup, titleOfCopy(store, *store.info(soup)), false).id;
    const auto made = store.note(copy);
    EXPECT_EQ(made->title, "Soup (copy)");
    EXPECT_EQ(made->content, text) << "nothing is filled in";
    EXPECT_FALSE(made->isProtected || made->favorite || made->childCount > 0);
    std::vector<std::string> names;
    for (const auto& child : store.children(tree, parent))
        names.push_back(child.title);
    EXPECT_EQ(names, (std::vector<std::string>{"Soup", "Soup (copy)", "Tea"}));
    std::set<std::string> files;
    for (const auto& attachment : store.attachments(copy))
    {
        files.insert(attachment.fileName);
        std::ifstream in(vault.attachmentFile(attachment), std::ios::binary);
        EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in), {}), "data of " + attachment.fileName);
    }
    EXPECT_EQ(files, (std::set<std::string>{"a.png", "my plan.pdf", "b.png"}));
    EXPECT_EQ(store.attachments(soup).size(), 5u);
    EXPECT_TRUE(store.tags(copy).empty() && store.properties(copy).empty() && store.aliases(copy).empty() && sources.of(copy).empty());

    EXPECT_EQ(titleOfCopy(store, *store.info(soup)), "Soup (copy 2)");
    const Id whole = duplicateNote(vault, soup, "Stew", true).id;
    EXPECT_EQ(store.tags(whole), store.tags(soup));
    EXPECT_EQ(store.properties(whole), store.properties(soup));
    EXPECT_EQ(sources.of(whole).size(), 1u);
    EXPECT_TRUE(store.aliases(whole).empty()) << "a link by another name would mean both";

    // Nothing is left of one that cannot be finished, and nothing is added below a protected note.
    const int before = store.noteCount();
    store.database().execute("CREATE TEMP TRIGGER full BEFORE INSERT ON attachment WHEN NEW.file_name = 'b.png' BEGIN SELECT RAISE(ABORT, 'full'); END");
    EXPECT_ANY_THROW((void)duplicateNote(vault, soup, "Half", false));
    store.database().execute("DROP TRIGGER full");
    vault.setProtected(parent, true, false);
    EXPECT_THROW((void)duplicateNote(vault, soup, "Below", false), ModelError);
    EXPECT_EQ(store.noteCount(), before);
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(vault.attachmentsDirectory()), std::filesystem::directory_iterator()), 3);
}

TEST_F(TemplateTest, ACopyOfAnEncryptedNoteIsEncrypted)
{
    const Id diary = store.createNote(tree, std::nullopt, "Diary").id;
    store.setContent(diary, "the wombat sleeps");
    store.choosePassword("correct horse");
    store.encrypt({diary});
    const Id copy = duplicateNote(vault, diary, "Copy", false).id;
    EXPECT_TRUE(store.info(copy)->isEncrypted);
    EXPECT_EQ(store.note(copy)->content, "the wombat sleeps");
    EXPECT_TRUE(store.search("wombat", 9).empty());
    auto row = store.database().query("SELECT count(*) FROM note WHERE content LIKE '%wombat%'");
    row.step();
    EXPECT_EQ(row.integer(0), 0);
    store.lock();
    EXPECT_EQ(store.note(copy)->content, "");
    EXPECT_THROW((void)duplicateNote(vault, diary, "Empty", false), ModelError) << "not a note without its text";
    EXPECT_THROW(store.encryptNew(store.createNote(tree, std::nullopt, "x").id), ModelError);
}

TEST(WikiLinks, AreRecognizedWhileTheyAreTyped)
{
    const auto typed = [](const std::string& marked) {
        const auto at = marked.find('^');
        std::string text = marked;
        text.erase(at, 1);
        const auto link = linkBeingTyped(text, at);
        return link ? (link->embed ? "!" : link->raw ? "=" : "") + link->query : std::string("-");
    };
    EXPECT_EQ(typed("see [[vec^"), "vec");
    EXPECT_EQ(typed("see [[^ and more"), "");
    EXPECT_EQ(typed("![[pic^"), "!pic");
    EXPECT_EQ(typed("[[done]] x^"), "-");
    EXPECT_EQ(typed("[[a|lab^"), "-") << "the label is free text";
    EXPECT_EQ(typed("[[first\nsecond^"), "-");
    EXPECT_EQ(typed("no link^"), "-");
    EXPECT_EQ(typed("```cpp\n[[nodis^\n```"), "-") << "an attribute of C++";
    EXPECT_EQ(typed("`a[[^`"), "-");
    EXPECT_EQ(typed("| [[a^ | b |\n"), "a");
    EXPECT_EQ(typed("see [[[[^"), "=");
    EXPECT_EQ(typed("see [[[[|^"), "=|");
    EXPECT_EQ(typed("see [[[[std::map::operator[]^]]]]"), "=std::map::operator[]");
    EXPECT_EQ(typed("[[[[||]]]] [[vec^"), "vec");
    EXPECT_EQ(typed("`[[[[|^`"), "-");
}
