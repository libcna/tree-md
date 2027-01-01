#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "treemd/core/sheet/Sheets.hpp"
#include "treemd/core/Tasks.hpp"
#include "treemd/core/utils/Utils.hpp"

// People keep their notes in vaults of released versions. tests/data has one of each, written by that release; this
// version has to open all of them and find everything.

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    const std::string TEXT = "# Žluťoučký kůň\n\nSee [[std::vector]] 🐎\n\n- [x] done\n";

    void write(const std::filesystem::path& file)
    {
        Store store(file);
        store.setHistoryRules(0, 100);
        const Id tree = store.createTree("C++").id, other = store.createTree("Práce").id;
        const Id parent = store.createNote(tree, std::nullopt, "Containers").id;
        const Id vector = store.createNote(tree, parent, "std::vector").id;
        const Id horse = store.createNote(other, std::nullopt, "Kůň").id;
        store.setContent(horse, "the first text");
        store.setContent(horse, TEXT);
        store.addTag(horse, "zvíře");
        store.setProperty(horse, "colour", "yellow");
        store.setProperty(horse, "legs", "4");
        store.setFavorite(horse, true);
        store.addAttachment(horse, "horse.png", 1234);
        store.setContent(vector, "an array that grows");
        // Since 0.4.0.
        store.addAlias(vector, "vec; [dynamic]");
        store.addWanted(other, "Later");
        store.setProtected(vector, true, false);
        store.trashNote(store.createNote(tree, std::nullopt, "Thrown away").id);
        store.setSetting("a setting", "its value");
        Tasks tasks(store);
        Task task;
        task.noteId = horse;
        task.title = "Feed it";
        task.description = "hay";
        task.group = "farm";
        task.deadline = "2027-01-31";
        task.repeatDays = 30;
        task.asap = true;
        tasks.save(task);
        task = {};
        task.treeId = tree;
        task.title = "Finished";
        tasks.complete(tasks.save(task), "2026-12-24");
        // Since format 10.
        task.title = "Every Monday";
        task.repeatOn = "monday";
        task.deadline = "2027-01-04";
        tasks.save(task);
        tasks.remind(horse, 7, "look again", 1'000'000);
        // Since 0.2.0.
        store.saveSearch("Yellow ones", "colour:yellow");
        const auto addSecret = [&store, other](const std::string& title, const std::string& text) {
            const Id id = store.createNote(other, std::nullopt, title).id;
            store.setContent(id, "before: " + text);
            store.setContent(id, text);
            store.encrypt({id});
        };
        // Since 0.7.0.
        sheet::Workbook book(store, other);
        const int prices = book.addSheet("Prices");
        book.change(prices, {{{0, 0}, "What", {}}, {{0, 1}, "Price", {}}, {{0, 2}, "Twice", {}}, {{1, 0}, "Hay", sheet::BOLD}, {{1, 1}, "12.5", {}}, {{1, 2}, "=B2*2", {}}, {{2, 0}, "Oats", {}}, {{2, 1}, "30", {}}, {{2, 2}, "=SUM(B2:B3)", {}}});
        sheet::Rule rule;
        rule.kind = sheet::Rule::Kind::Decimal;
        rule.test = sheet::Rule::Test::AtLeast;
        rule.first = "0";
        book.setRule(prices, 1, rule);
        book.setFilter(prices, 0, std::set<std::string>{"Hay", "Oats"});
        book.setSort(prices, sheet::Sort{1, true});
        book.setFrozen(prices, 1);
        sheet::Chart chart;
        chart.kind = sheet::Chart::Kind::Lines;
        chart.title = "Fodder";
        chart.values = {1, 2};
        book.saveChart(prices, chart);
        store.choosePassword("the forgotten one");
        addSecret("Left behind", "the wombat sleeps");
        store.lock();
        store.replacePassword("the present one");
        addSecret("Secret", "the quokka smiles");
        store.database().execute("PRAGMA journal_mode = DELETE"); // one file
    }

    std::vector<std::filesystem::path> releasedVaults()
    {
        std::vector<std::filesystem::path> files;
        for (const auto& entry : std::filesystem::directory_iterator(TREEMD_TEST_DATA))
            if (entry.path().extension() == ".sqlite3")
                files.push_back(entry.path());
        return files;
    }

    Id only(const std::vector<NoteInfo>& notes)
    {
        EXPECT_EQ(notes.size(), 1u);
        return notes.empty() ? 0 : notes.front().id;
    }
}

TEST(ReleasedVaults, DISABLED_WriteOne)
{
    const char* file = std::getenv("TREEMD_NEW_VAULT");
    ASSERT_NE(file, nullptr);
    ASSERT_FALSE(std::filesystem::exists(file)) << "what is released stays as it is";
    write(file);
}

TEST(ReleasedVaults, KeepAllTheirContent)
{
    const auto files = releasedVaults();
    ASSERT_FALSE(files.empty());
    for (const auto& released : files)
    {
        SCOPED_TRACE(released.filename().string());
        const auto directory = std::filesystem::temp_directory_path() / ("treemd-released-" + newUuid());
        std::filesystem::create_directories(directory);
        const auto file = directory / "tree-md.sqlite3";
        std::filesystem::copy_file(released, file);
        {
            Store store(file);
            Tasks tasks(store);
            const auto trees = store.trees();
            ASSERT_EQ(trees.size(), 2u);
            EXPECT_EQ(trees[0].name, "C++");
            EXPECT_EQ(trees[1].name, "Práce");
            const Id horse = only(store.resolveLink("Kůň")), vector = only(store.resolveLink("std::vector"));
            EXPECT_EQ(store.pathText(vector).find("Containers") != std::string::npos, true);
            EXPECT_EQ(store.note(horse)->content, TEXT);
            EXPECT_TRUE(store.info(horse)->favorite);
            EXPECT_TRUE(store.info(vector)->isProtected);
            EXPECT_EQ(store.tags(horse), (std::vector<std::string>{"zvíře"}));
            EXPECT_EQ(store.properties(horse), (std::vector<Property>{{"colour", "yellow"}, {"legs", "4"}}));
            ASSERT_EQ(store.attachments(horse).size(), 1u);
            EXPECT_EQ(store.attachments(horse)[0].fileName, "horse.png");
            EXPECT_EQ(only(store.backlinks(vector)), horse);
            // Since format 6 there are other names, and links want the notes that their tree does not have: the same ones as if
            // the texts were written now.
            const auto wantedNow = [&] {
                std::vector<std::string> names;
                for (const auto& tree : trees)
                    for (const auto& wanted : store.wantedNotes(tree.id))
                        names.push_back(tree.name + "/" + wanted.title + "/" + std::to_string(wanted.links) + (wanted.byLink ? "" : "!"));
                return names;
            };
            const auto upgraded = wantedNow();
            const bool hasNames = released.filename().string() >= "vault-0.4";
            const std::vector<std::string> byUser = hasNames ? std::vector<std::string>{"Práce/Later/0!"} : std::vector<std::string>();
            auto expected = byUser;
            expected.push_back("Práce/std::vector/1");
            EXPECT_EQ(upgraded, expected);
            EXPECT_EQ(store.aliases(vector), hasNames ? std::vector<std::string>{"vec; [dynamic]"} : std::vector<std::string>());
            store.setContent(horse, "");
            EXPECT_EQ(wantedNow(), byUser);
            store.setContent(horse, TEXT);
            EXPECT_EQ(wantedNow(), upgraded);
            EXPECT_TRUE(store.aliases(horse).empty());
            EXPECT_TRUE(store.addAlias(horse, "Equus"));
            EXPECT_EQ(only(store.resolveLink("equus")), horse);
            ASSERT_EQ(store.search("zlutoucky").size(), 1u);
            EXPECT_EQ(store.trash().size(), 1u);
            EXPECT_EQ(store.setting("a setting"), "its value");
            const auto versions = store.versions(horse);
            EXPECT_TRUE(std::ranges::any_of(versions, [&](const Version& each) { return store.version(each.id)->content == "the first text"; }));

            ASSERT_EQ(tasks.ofNote(horse, true).size(), 1u);
            const Task task = tasks.ofNote(horse, true)[0];
            EXPECT_EQ(task.title + "|" + task.description + "|" + task.group + "|" + task.deadline, "Feed it|hay|farm|2027-01-31");
            EXPECT_EQ(task.repeatDays, 30);
            EXPECT_TRUE(task.asap);
            const bool isFormat10 = released.filename().string() > "vault-0.7.3.sqlite3";
            EXPECT_EQ(tasks.all(true).size(), isFormat10 ? 3u : 2u);
            EXPECT_EQ(tasks.all(false).size(), isFormat10 ? 2u : 1u);
            EXPECT_EQ(std::ranges::count_if(tasks.all(false), [](const Task& each) { return each.repeatOn == "monday" && each.next("2027-01-04") == "2027-01-11"; }), isFormat10 ? 1 : 0);
            EXPECT_EQ(std::ranges::any_of(versions, [](const Version& each) { return each.hasDetails && each.tags == std::vector<std::string>{"zvíře"} && each.properties.empty(); }), isFormat10);
            ASSERT_EQ(tasks.remindersOf(horse).size(), 1u);
            EXPECT_EQ(tasks.remindersOf(horse)[0].text, "look again");

            if (released.filename() != "vault-0.1.0.sqlite3" && released.filename() != "vault-0.1.1.sqlite3")
            {
                ASSERT_EQ(store.savedSearches().size(), 1u);
                EXPECT_EQ(store.savedSearches()[0].name + "|" + store.savedSearches()[0].query, "Yellow ones|colour:yellow");
                const Id secret = only(store.resolveLink("Secret")), left = only(store.resolveLink("Left behind"));
                EXPECT_TRUE(store.note(secret)->isLocked);
                EXPECT_FALSE(store.unlock("the forgotten one"));
                ASSERT_TRUE(store.unlock("the present one"));
                EXPECT_EQ(store.note(secret)->content, "the quokka smiles");
                EXPECT_TRUE(store.note(left)->isLeftBehind);
                EXPECT_EQ(store.recover("the forgotten one"), 1);
                EXPECT_EQ(store.note(left)->content, "the wombat sleeps");
                for (const Id id : {secret, left})
                {
                    const auto states = store.versions(id);
                    EXPECT_TRUE(std::ranges::any_of(states, [](const Version& each) { return each.content.starts_with("before: the "); }));
                }
            }

            const auto place = std::ranges::find(trees, "Práce", &Tree::name);
            ASSERT_NE(place, trees.end());
            sheet::Workbook book(store, place->id);
            if (released.filename().string() < "vault-0.7")
            {
                EXPECT_EQ(sheet::sheetsWithContent(store, place->id), 0);
            }
            else
            {
                ASSERT_EQ(sheet::sheetsWithContent(store, place->id), 1);
                int prices = 0;
                while (book.sheet(prices).name != "Prices")
                    ASSERT_LT(++prices, book.count());
                const sheet::Sheet& found = book.sheet(prices);
                EXPECT_EQ(found.cell({1, 0}).text, "Hay");
                EXPECT_EQ(found.cell({1, 0}).style, sheet::BOLD);
                EXPECT_EQ(book.shown(prices, {1, 2}), "25");
                EXPECT_EQ(book.shown(prices, {2, 2}), "42.5");
                EXPECT_EQ(found.columns[1].rule.kind, sheet::Rule::Kind::Decimal);
                EXPECT_EQ(found.columns[1].rule.first, "0");
                EXPECT_EQ(found.columns[0].filter, (std::set<std::string>{"Hay", "Oats"}));
                EXPECT_EQ(found.sort, (sheet::Sort{1, true}));
                EXPECT_EQ(found.frozen, 1);
                ASSERT_EQ(found.charts.size(), 1u);
                EXPECT_EQ(found.charts[0].title, "Fodder");
                EXPECT_EQ(found.charts[0].values, (std::vector<int>{1, 2}));
            }

            auto whole = store.database().query("PRAGMA integrity_check");
            ASSERT_TRUE(whole.step());
            EXPECT_EQ(whole.text(0), "ok");
            EXPECT_FALSE(store.database().query("PRAGMA foreign_key_check").step());
        }
        std::filesystem::remove_all(directory);
    }
}

TEST(ReleasedVaults, AnUpgradedVaultIsLikeANewOne)
{
    const auto directory = std::filesystem::temp_directory_path() / ("treemd-released-" + newUuid());
    std::filesystem::create_directories(directory);
    const auto released = directory / "released.sqlite3", made = directory / "made.sqlite3";
    std::filesystem::copy_file(std::filesystem::path(TREEMD_TEST_DATA) / "vault-0.5.0.sqlite3", released);
    const auto shape = [](Store& store) {
        std::vector<std::string> all;
        auto rows = store.database().query("SELECT type || ' ' || name || ' ' || ifnull(sql, '') FROM sqlite_master ORDER BY type, name");
        while (rows.step())
            all.push_back(rows.text(0));
        auto version = store.database().query("PRAGMA user_version");
        EXPECT_TRUE(version.step());
        EXPECT_EQ(version.integer(0), Store::FORMAT);
        return all;
    };
    {
        Store before(released), now(made);
        EXPECT_EQ(before.upgradeBackup(), directory / "released.sqlite3.v6.bak");
        EXPECT_EQ(shape(now), shape(before));
    }
    {
        // The last release opens the copy, which has the format of before.
        Database copy(directory / "released.sqlite3.v6.bak");
        auto version = copy.query("PRAGMA user_version");
        ASSERT_TRUE(version.step());
        EXPECT_EQ(version.integer(0), 6);
    }
    // Format 7 was never released. Such a vault is left as it is.
    {
        Database(made).execute("PRAGMA user_version = 7");
        try
        {
            Store seven(made);
            ADD_FAILURE() << "it was opened";
        }
        catch (const ModelError& refusal)
        {
            EXPECT_NE(std::string(refusal.what()).find("format_7_to_6.py"), std::string::npos);
        }
        Database untouched(made);
        auto version = untouched.query("PRAGMA user_version");
        ASSERT_TRUE(version.step());
        EXPECT_EQ(version.integer(0), 7);
        EXPECT_FALSE(std::filesystem::exists(directory / "made.sqlite3.v7.bak"));
    }
    std::filesystem::remove_all(directory);
}

TEST(ReleasedVaults, NotesThatAreShownInOthersBecomeLinks)
{
    // Up to 0.7.3 "![[…]]" was nothing but an attachment. What a text says now is kept as it was before, but it is a link.
    const auto directory = std::filesystem::temp_directory_path() / ("treemd-released-" + newUuid());
    std::filesystem::create_directories(directory);
    const auto file = directory / "released.sqlite3";
    std::filesystem::copy_file(std::filesystem::path(TREEMD_TEST_DATA) / "vault-0.7.3.sqlite3", file);
    const std::string text = "![[std::vector]] ![[horse.png]] ![[gone.png]] ![[Nobody]]", escaped = "[[Contain\\_ers]]";
    {
        Database old(file);
        old.execute("DROP TRIGGER IF EXISTS note_fts_update"); // the index of the search is not what this is about
        old.run("UPDATE note SET content = ? WHERE title = 'Containers'", text);
        old.run("UPDATE note SET content = ? WHERE title = 'std::vector'", escaped);
    }
    {
        Store store(file);
        const auto found = store.resolveLink("Containers");
        ASSERT_EQ(found.size(), 1u);
        EXPECT_EQ(store.note(found.front().id)->content, text);
        const auto links = store.backlinks(store.resolveLink("std::vector").at(0).id);
        EXPECT_TRUE(std::ranges::any_of(links, [](const NoteInfo& note) { return note.title == "Containers"; }));
        std::vector<std::string> wanted;
        for (const auto& each : store.wantedNotes(found.front().treeId))
            wanted.push_back(each.title);
        EXPECT_TRUE(std::ranges::contains(wanted, "Nobody"));
        EXPECT_FALSE(std::ranges::contains(wanted, "gone.png"));
        EXPECT_TRUE(std::ranges::contains(wanted, "Contain_ers")) << "as the link is read";
    }
    std::filesystem::remove_all(directory);
}
