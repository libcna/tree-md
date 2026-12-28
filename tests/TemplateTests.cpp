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
        using Titles = std::vector<std::string>;
        Titles titlesBelow(Id note)
        {
            Titles titles;
            for (const auto& child : store.children(tree, note))
                titles.push_back(child.title);
            return titles;
        }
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
    EXPECT_EQ(store.pathText(first.id), "T / Daily notes / 2026 / 12 / 23");
    EXPECT_TRUE(dailyNote(vault, tree, DAY).existed);
    EXPECT_EQ(dailyNote(vault, tree, DAY).id, first.id);

    const Id model = store.createNote(tree, std::nullopt, "daily NOTE").id;
    store.addTag(model, TEMPLATE_TAG);
    store.setContent(model, "# {{title}}\nPlans for {{weekday}}");
    store.setProperty(model, "day", "{{title}}");
    // The parent may be renamed and moved.
    const auto month = *store.info(first.id)->parentId, parent = dailyNotesParent(store)->id;
    store.setTitle(parent, "Diary");
    const auto next = dailyNote(vault, tree, {"2026-12-24", "08:00", "Thursday"});
    EXPECT_EQ(store.pathText(next.id), "T / Diary / 2026 / 12 / 24");
    EXPECT_EQ(store.note(next.id)->content, "# 2026-12-24\nPlans for Thursday") << "a heading '24' would say little";
    EXPECT_EQ(store.properties(next.id), (std::vector<Property>{{"day", "2026-12-24"}}));
    EXPECT_EQ(store.children(tree, month).front().id, next.id) << "the newest day first";
    store.trashNote(parent);
    EXPECT_EQ(store.pathText(dailyNote(vault, tree, DAY).id), "T / Daily notes / 2026 / 12 / 23");
}

TEST_F(TemplateTest, DaysAreKeptByYearAndMonth)
{
    const auto make = [&](const std::string& day) { return dailyNote(vault, tree, Moment::ofDay(day)).id; };
    for (const char* day : {"2026-12-05", "2027-01-05", "2026-02-28", "2026-12-24", "2025-12-05", "2026-12-12"})
        make(day);
    const Id parent = dailyNotesParent(store)->id;
    (void)store.createNote(tree, parent, "About these notes");
    EXPECT_EQ(titlesBelow(parent), (Titles{"2027", "2026", "2025", "About these notes"}));
    const Id december = *store.info(make("2026-12-05"))->parentId, year = *store.info(december)->parentId;
    EXPECT_EQ(titlesBelow(year), (Titles{"12", "02"}));
    EXPECT_EQ(titlesBelow(december), (Titles{"24", "12", "05"}));
    EXPECT_TRUE(store.info(parent)->expanded && store.info(year)->expanded && store.info(december)->expanded) << "the new day is in sight";
    EXPECT_EQ(dailyNotes(store, "2026-02-28", "2026-12-12").size(), 3u);

    // "05" is there four times, but a link means one of them, also when more of them are made.
    const Id fifth = make("2026-12-05");
    EXPECT_EQ(store.linkTo(fifth), "[[2026-12-05]]");
    EXPECT_EQ(store.linkTo(fifth, "that day"), "[[2026-12-05|that day]]");
    EXPECT_EQ(store.resolveLink("2026-12-05").size(), 1u);
    EXPECT_EQ(store.linkTo(make("2026-02-28")), "[[2026-02-28]]") << "although no other note is called 28 yet";
    EXPECT_EQ(store.linkTo(store.createNote(tree, std::nullopt, "2026-12-31").id), "[[2026-12-31]]");
}

TEST_F(TemplateTest, OldDailyNotesAreSortedIntoTheirMonths)
{
    const Id parent = store.createNote(tree, std::nullopt, "Daily notes").id;
    store.setSetting("daily.parent", store.info(parent)->uuid);
    const auto old = [&](const std::string& day) {
        const Id id = store.createNote(tree, parent, day).id;
        store.setContent(id, "text of " + day);
        return id;
    };
    const Id last = old("2026-12-24"), first = old("2026-12-01"), november = old("2026-11-30"), kept = old("2026-11-02"), about = store.createNote(tree, parent, "2026 and I").id;
    store.setProtected(kept, true, false);
    store.choosePassword("correct horse");
    store.encrypt({november});
    store.lock();
    store.database().run("UPDATE note SET updated_at = 1000");
    const std::string text = "[[2026-12-24]], [[2026-12-24#Plans|plans]] and [[" + store.info(first)->uuid + "]]";
    const Id source = store.createNote(tree, std::nullopt, "Source").id;
    store.setContent(source, text);
    const auto links = store.linkedNotes(source).size();
    EXPECT_EQ(links, 2u);

    EXPECT_EQ(sortDailyNotes(store), 3);
    EXPECT_EQ(store.pathText(last), "T / Daily notes / 2026 / 12 / 24");
    EXPECT_EQ(store.pathText(first), "T / Daily notes / 2026 / 12 / 01");
    EXPECT_EQ(store.pathText(november), "T / Daily notes / 2026 / 11 / 30");
    EXPECT_EQ(titlesBelow(parent), (Titles{"2026", "2026-11-02", "2026 and I"})) << "nothing of a protected note is changed";
    EXPECT_EQ(store.info(about)->parentId, parent);
    EXPECT_EQ(titlesBelow(*store.info(last)->parentId), (Titles{"24", "01"}));
    EXPECT_EQ(store.note(last)->content, "text of 2026-12-24");
    EXPECT_EQ(store.info(last)->updatedAt, 1000) << "the user has not changed it";
    EXPECT_TRUE(store.info(november)->isEncrypted);
    EXPECT_EQ(store.note(source)->content, text);
    EXPECT_EQ(store.linkedNotes(source).size(), links);
    EXPECT_EQ(store.backlinks(last).size(), 1u);
    EXPECT_TRUE(store.wantedNotes(tree).empty());

    // All of them are the notes of their days, and once is enough.
    for (const auto& [day, id] : {std::pair("2026-12-24", last), std::pair("2026-12-01", first), std::pair("2026-11-30", november), std::pair("2026-11-02", kept)})
        EXPECT_EQ(dailyNote(vault, tree, Moment::ofDay(day)).id, id) << day;
    const int count = store.noteCount();
    EXPECT_EQ(sortDailyNotes(store), 0);
    EXPECT_EQ(store.noteCount(), count);

    // An older version makes a second note of a day. Neither is lost.
    const Id second = old("2026-12-24");
    EXPECT_EQ(sortDailyNotes(store), 0);
    EXPECT_EQ(store.info(second)->parentId, parent);
    EXPECT_EQ(dailyNote(vault, tree, Moment::ofDay("2026-12-24")).id, last);
    // An earlier state of the note brings its title back.
    store.restoreVersion(store.versions(last).front().id);
    EXPECT_EQ(store.info(last)->title, "2026-12-24");
    EXPECT_EQ(dailyNote(vault, tree, Moment::ofDay("2026-12-24")).id, last);
    // Below a protected year nothing can be put.
    const Id later = old("2026-10-10");
    store.setProtected(*store.info(*store.info(last)->parentId)->parentId, true, false);
    EXPECT_EQ(sortDailyNotes(store), 0);
    EXPECT_EQ(store.info(later)->parentId, parent);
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
