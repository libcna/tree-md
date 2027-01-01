#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

#include "FakeGitHub.hpp"
#include "LocalServer.hpp"
#include "RemovedDirectory.hpp"
#include "treemd/core/Platform.hpp"
#include "treemd/core/Sync.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::sync;
using namespace treemd::core::utils;

using treemd::test::FakeGitHub;
namespace fs = std::filesystem;

namespace
{
    const std::atomic<bool> GO{false};
    constexpr std::int64_t NOW = 1'798'741'805'000; // 2026-12-31

    std::string read(const fs::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    }
    void write(const fs::path& file, const std::string& text) { std::ofstream(file, std::ios::binary | std::ios::trunc) << text; }
    std::string failureOf(const std::function<void()>& work)
    {
        try
        {
            work();
        }
        catch (const std::exception& failure)
        {
            return failure.what();
        }
        return {};
    }
    bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

    /// Two computers with one repository.
    class SyncTest : public ::testing::Test
    {
    protected:
        struct Desk
        {
            fs::path directory;
            std::unique_ptr<Vault> vault;
            Link link;
            Store& store() { return vault->store(); }
            State state() { return check(link, lookAt(*vault), GO).state; }
            std::optional<Base> send(int over = 0, const std::optional<Account>& next = {}, std::int64_t now = NOW)
            {
                const auto base = Sending(*vault).send(link, over, next, now, {}, GO);
                if (base)
                    setBase(store(), *base);
                return base;
            }
            /// Takes the present version of GitHub in place of the vault.
            fs::path fetch(bool isKept = false, std::int64_t now = NOW)
            {
                const auto local = lookAt(*vault);
                const auto found = check(link, local, GO);
                Fetching fetching(directory, found.head.vault, found.head.present(), local.files);
                fetching.fetch(link, {}, GO);
                vault.reset();
                const auto copy = fetching.replace(directory, isKept, now).path;
                vault = std::make_unique<Vault>(directory);
                return copy;
            }
            Id note(const std::string& title)
            {
                const auto found = store().quickFind(title);
                return found.empty() ? 0 : found.front().id;
            }
            std::string text(const std::string& title) { return store().note(note(title))->content; }
            void write(const std::string& title, const std::string& text)
            {
                store().setContent(note(title), text);
            }
            [[nodiscard]] int unfinished() const
            {
                return static_cast<int>(std::ranges::count_if(fs::directory_iterator(directory), [](const auto& each) { return each.path().extension() == ".part"; }));
            }
        };

        void SetUp() override
        {
            github::pause = std::chrono::milliseconds(1);
            home.directory = root / "home";
            home.vault = std::make_unique<Vault>(home.directory);
            home.link = {{"me/notes", "github_pat_x", {}, {}}, {newUuid(), "HomeComputer"}, server.ask()};
            const Id tree = home.store().createTree("Garden").id;
            home.store().setContent(home.store().createNote(tree, std::nullopt, "Tomatoes").id, "Water them daily");
            EXPECT_TRUE(tryRepository("me/notes", "github_pat_x", server.ask(), GO).box.empty());
            choosePassword(home.link.account, "five words are quite long");
        }
        /// The second computer gets the vault from GitHub.
        void openAtWork()
        {
            work.directory = root / "work";
            work.link = {{"me/notes", "github_pat_x", {}, {}}, {newUuid(), "WorkComputer"}, server.ask()};
            const auto lock = tryRepository("me/notes", "github_pat_x", server.ask(), GO);
            ASSERT_FALSE(usePassword(work.link.account, lock, "wrong password"));
            ASSERT_TRUE(usePassword(work.link.account, lock, "five words are quite long"));
            const auto found = check(work.link, {}, GO);
            ASSERT_FALSE(found.head.versions.empty());
            Fetching fetching(root, found.head.vault, found.head.present());
            fetching.fetch(work.link, {}, GO);
            fetching.makeVault(work.directory, true);
            work.vault = std::make_unique<Vault>(work.directory);
        }
        [[nodiscard]] std::vector<sync::Version> versions() { return check(home.link, lookAt(*home.vault), GO).head.versions; }

        RemovedDirectory root{fs::temp_directory_path() / ("treemd-sync-" + newUuid())};
        FakeGitHub server;
        Desk home, work;
    };
}

TEST(GitHub, KnowsTheAddressOfARepository)
{
    for (const char* address : {"https://github.com/me/my.notes", "https://github.com/me/my.notes.git", " github.com/me/my.notes/ ", "git@github.com:me/my.notes.git", "me/my.notes", "https://GitHub.com/me/my.notes/tree/main?tab=readme#top"})
        EXPECT_EQ(github::repositoryOf(address), "me/my.notes") << address;
    for (const char* address : {"", "me", "https://github.com/me", "https://example.org/me/notes", "me/no tes", "me/..", "a/b/c", "me/notes\nX: y"})
        EXPECT_FALSE(github::repositoryOf(address)) << address;
}

TEST(GitHub, SendsTheTokenToGitHubOnlyAndAsksAgainWhenItIsBusy)
{
    github::pause = std::chrono::milliseconds(1);
    std::vector<http::Question> questions;
    std::vector<http::Answer> answers;
    const auto ask = [&](const http::Question& question, const std::atomic<bool>&) {
        questions.push_back(question);
        const auto answer = answers.front();
        if (answers.size() > 1)
            answers.erase(answers.begin());
        return answer;
    };
    github::Repository repository("me/notes", "secret", ask, GO);
    answers = {{502, "", {}, 0}, {0, "", "no connection", 0}, {403, R"({"message":"You have exceeded a secondary rate limit"})", {}, 5}, {200, R"({"private":true,"default_branch":"trunk"})", {}, 0}};
    const auto description = repository.describe();
    EXPECT_TRUE(description.isPrivate);
    EXPECT_EQ(description.branch, "trunk");
    ASSERT_EQ(questions.size(), 4u);
    EXPECT_EQ(questions[0].address, "https://api.github.com/repos/me/notes");
    EXPECT_TRUE(questions[0].encryptedOnly);
    EXPECT_FALSE(questions[0].follows) << "the token must not go to another server";

    const auto failure = [&](long status, const std::string& body) {
        answers = {{status, body, {}, 0}};
        return failureOf([&] { (void)repository.describe(); });
    };
    EXPECT_TRUE(has(failure(401, "{}"), "does not take the token"));
    EXPECT_TRUE(has(failure(404, "{}"), "There is no repository me/notes"));
    EXPECT_TRUE(has(failure(403, R"({"message":"Resource not accessible"})"), "Contents: Read and write"));
    EXPECT_TRUE(has(failure(429, "{}"), "wants a pause"));
    EXPECT_TRUE(has(failure(301, "{}"), "another address"));
    EXPECT_EQ(failure(200, "no json"), "");
    EXPECT_FALSE(repository.describe().isPrivate) << "nothing says that it is private";
    EXPECT_THROW(github::Repository("me/notes", "a\r\nX: y", ask, GO), github::Failure);

    const std::atomic<bool> stop{true};
    github::Repository cancelled("me/notes", "secret", ask, stop);
    EXPECT_THROW((void)cancelled.describe(), github::Cancelled);
}

TEST(GitHub, AsksAServerWithABody)
{
    treemd::test::Server server({"HTTP/1.1 201 Created\r\nRetry-After: 7\r\nContent-Length: 2\r\n\r\n{}", "HTTP/1.1 301 Moved\r\nLocation: http://127.0.0.1:1/\r\nContent-Length: 0\r\n\r\n"});
    http::Session session;
    http::Question question{.address = server.url(), .headers = {"Authorization: Bearer x"}, .encryptedOnly = false};
    question.method = "PATCH";
    question.body = "{\"a\":1}";
    question.follows = false;
    question.silence = 90;
    const auto answer = session.ask(question, GO);
    EXPECT_EQ(answer.status, 201);
    EXPECT_EQ(answer.body, "{}");
    EXPECT_EQ(answer.retryAfter, 7);
    question.method = "GET";
    EXPECT_EQ(session.ask(question, GO).status, 301) << "it does not go on to the other place";
    const auto requests = server.requests();
    ASSERT_EQ(requests.size(), 2u);
    EXPECT_TRUE(startsWith(requests[0], "PATCH /v1/messages HTTP/1.1\r\n"));
    EXPECT_TRUE(requests[0].ends_with("\r\n\r\n{\"a\":1}"));
    EXPECT_TRUE(startsWith(requests[1], "GET "));
    EXPECT_FALSE(has(requests[1], "{\"a\":1}"));
}

TEST_F(SyncTest, AVaultGoesToAnotherComputerAndNobodyElseCanReadIt)
{
    (void)home.vault->attachData(home.note("Tomatoes"), "SecretPlan.txt", "beans at the fence");
    EXPECT_EQ(home.state(), State::Empty);
    std::uint64_t done = 0, all = 0;
    const auto base = Sending(*home.vault).send(home.link, 0, {}, NOW, [&](std::uint64_t d, std::uint64_t a) { done = d, all = a; }, GO);
    ASSERT_TRUE(base);
    EXPECT_EQ(base->number, 1);
    EXPECT_EQ(done, all);
    setBase(home.store(), *base);
    EXPECT_EQ(home.state(), State::Same);
    EXPECT_EQ(home.unfinished(), 0);

    ASSERT_EQ(server.branches().size(), 2u);
    EXPECT_TRUE(startsWith(server.branches()[1], "v0001_2026-12-31_"));
    // Whatever was sent, also what no branch leads to.
    for (const auto& question : server.questions)
        for (const char* secret : {"Tomatoes", "Water", "SecretPlan", "beans", "Garden", "HomeComputer", "five words", "SQLite"})
        {
            EXPECT_FALSE(has(question.body, secret)) << secret;
            EXPECT_FALSE(has(question.body, secrets::base64(secret).substr(0, 5))) << secret;
            EXPECT_FALSE(has(question.address, secret)) << secret;
        }
    for (const auto& [hash, text] : server.texts)
        EXPECT_FALSE(has(text, home.link.account.key)) << text.substr(0, 100);

    openAtWork();
    EXPECT_EQ(work.text("Tomatoes"), "Water them daily");
    EXPECT_EQ(read(*work.vault->attachmentFile(work.note("Tomatoes"), "SecretPlan.txt")), "beans at the fence");
    EXPECT_EQ(work.state(), State::Same);
    EXPECT_FALSE(work.send()->commit.empty());
    EXPECT_EQ(versions().size(), 1u) << "without a change there is no new version";
}

TEST_F(SyncTest, OneComputerAfterTheOther)
{
    const Id note = home.note("Tomatoes");
    (void)home.vault->attachData(note, "stays.txt", "the same");
    (void)home.vault->attachData(note, "changes.txt", "before");
    (void)home.vault->attachData(note, "goes.txt", "gone soon");
    home.store().setSetting("session.tabs", "of home");
    ASSERT_TRUE(home.send());
    openAtWork();
    work.store().setSetting("session.tabs", "of work");
    EXPECT_EQ(work.state(), State::Same) << "which tabs are open is no change";
    work.store().setExpanded(work.note("Tomatoes"), true);
    EXPECT_EQ(work.state(), State::Same) << "nor is how the tree is shown";

    work.write("Tomatoes", "Water them twice");
    write(*work.vault->attachmentFile(note, "changes.txt"), "after, and longer");
    work.vault->removeAttachment(work.store().attachments(note)[1].id); // by name: changes, goes, stays
    (void)work.vault->attachData(note, "new.txt", "new");
    work.vault->setProtected(note, true, false);
    EXPECT_EQ(work.state(), State::Changed);
    EXPECT_EQ(home.state(), State::Same);
    const auto second = work.send();
    ASSERT_TRUE(second);
    EXPECT_EQ(second->number, 2);
    EXPECT_EQ(work.state(), State::Same);

    EXPECT_EQ(home.state(), State::Newer);
    // It does not send what is older, however it is asked.
    EXPECT_FALSE(home.send());
    EXPECT_EQ(versions().size(), 2u);
    const auto copy = home.fetch();
    EXPECT_EQ(home.state(), State::Same);
    EXPECT_EQ(home.text("Tomatoes"), "Water them twice");
    EXPECT_EQ(home.store().setting("session.tabs"), "of home");
    std::set<std::string> names;
    for (const auto& each : fs::directory_iterator(home.vault->attachmentsDirectory() / home.store().info(note)->uuid))
        names.insert(each.path().filename().string() + "=" + read(each.path()));
    EXPECT_EQ(names, (std::set<std::string>{"changes.txt=after, and longer", "new.txt=new", "stays.txt=the same"}));
    EXPECT_EQ(fs::status(*home.vault->attachmentFile(note, "stays.txt")).permissions() & fs::perms::owner_write, fs::perms::none) << "the note is protected now";
    EXPECT_EQ(home.unfinished(), 0);

    // What was there before is a vault of its own.
    Vault before(copy);
    EXPECT_EQ(before.store().note(note)->content, "Water them daily");
    EXPECT_EQ(read(*before.attachmentFile(note, "changes.txt")), "before");
    EXPECT_EQ(read(*before.attachmentFile(note, "goes.txt")), "gone soon");
}

TEST_F(SyncTest, WithChangesOnBothSidesNothingIsWrittenOver)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    home.write("Tomatoes", "of home");
    work.write("Tomatoes", "of work");
    ASSERT_TRUE(work.send());
    EXPECT_EQ(home.state(), State::Both);
    const auto before = server.refs;
    EXPECT_FALSE(home.send());
    EXPECT_FALSE(home.send(1)) << "the user has not seen the version 2";
    EXPECT_EQ(server.refs, before);
    EXPECT_EQ(home.text("Tomatoes"), "of home");

    // The user prefers this computer: the other version stays, however many come.
    ASSERT_TRUE(home.send(2));
    EXPECT_EQ(home.state(), State::Same);
    auto all = versions();
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0].computer, "HomeComputer");
    EXPECT_FALSE(all[0].isKept);
    EXPECT_TRUE(all[1].isKept);
    EXPECT_EQ(all[1].computer, "WorkComputer");
    EXPECT_FALSE(all[2].isKept);

    // At work something was written, too. This time what is on GitHub is preferred.
    work.write("Tomatoes", "of work, later");
    EXPECT_EQ(work.state(), State::Both);
    const auto copy = work.fetch(true);
    EXPECT_TRUE(startsWith(copy.filename().string(), "not-sent-"));
    EXPECT_EQ(work.text("Tomatoes"), "of home");
    EXPECT_EQ(work.state(), State::Same);
    Vault kept(copy);
    EXPECT_EQ(kept.store().note(work.note("Tomatoes"))->content, "of work, later");

    // The version that was not preferred can be made a vault of its own.
    Fetching fetching(root, home.store().setting("sync.vault"), all[1]);
    fetching.fetch(home.link, {}, GO);
    fetching.makeVault(root / "beside", false);
    Vault beside(root / "beside");
    EXPECT_EQ(beside.store().note(home.note("Tomatoes"))->content, "of work");
    EXPECT_TRUE(baseOf(beside.store()).vault.empty());
}

TEST_F(SyncTest, TheComputerThatIsFasterWins)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    home.write("Tomatoes", "of home");
    work.write("Tomatoes", "of work");
    // While home sends, work is done with it: the list has moved on when home wants to write it.
    bool isDone = false;
    server.before = [&](const http::Question& question) -> std::optional<http::Answer> {
        if (question.method == "PATCH" && !std::exchange(isDone, true))
        {
            EXPECT_TRUE(work.send(0, {}, NOW + 60'000));
        }
        return std::nullopt;
    };
    EXPECT_FALSE(home.send());
    EXPECT_TRUE(isDone);
    ASSERT_EQ(versions().size(), 2u);
    EXPECT_EQ(versions().front().computer, "WorkComputer");
    EXPECT_EQ(server.branches().size(), 3u) << "the branch of the version that did not count is gone";
    EXPECT_EQ(home.state(), State::Both);
    EXPECT_EQ(home.text("Tomatoes"), "of home");
}

TEST_F(SyncTest, ANoteOfAnotherComputerDoesNotStopASending)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    home.write("Tomatoes", "of home");
    bool isDone = false;
    server.before = [&](const http::Question& question) -> std::optional<http::Answer> {
        if (question.method == "PATCH" && !std::exchange(isDone, true))
            tellWork(work.link, true, NOW, GO);
        return std::nullopt;
    };
    EXPECT_TRUE(home.send());
    EXPECT_TRUE(isDone);
    server.before = nullptr;
    const auto found = check(home.link, lookAt(*home.vault), GO);
    EXPECT_EQ(found.state, State::Same);
    EXPECT_EQ(found.head.present().number, 2);
    ASSERT_EQ(found.others(home.link.computer).size(), 1u) << "and it is still there";
    EXPECT_EQ(server.branches().size(), 3u);
}

TEST_F(SyncTest, WhatIsCutOffDoesNoHarm)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    home.write("Tomatoes", "second");

    // The connection breaks at any of the requests: there is always a whole version, and the next try is successful.
    for (int at = 0; at < 60; ++at)
    {
        int left = at;
        const auto broken = [&left](const http::Question&) -> std::optional<http::Answer> { return left-- > 0 ? std::nullopt : std::optional(http::Answer{0, {}, "it broke", 0}); };
        server.before = broken;
        std::optional<Base> base;
        const std::string failure = failureOf([&] { base = Sending(*home.vault).send(home.link, 0, {}, NOW + at * 1000, {}, GO); });
        server.before = nullptr;
        const auto found = check(work.link, lookAt(*work.vault), GO);
        if (base) // only after the new version counts; what is old may be removed the next time
        {
            EXPECT_GT(at, 10);
            EXPECT_EQ(found.state, State::Newer);
            break;
        }
        ASSERT_TRUE(has(failure, "GitHub cannot be reached")) << failure;
        Fetching fetching(root, found.head.vault, found.head.present());
        ASSERT_EQ(failureOf([&] { fetching.fetch(work.link, {}, GO); }), "") << at;
        ASSERT_LT(at, 59);
    }

    // GitHub has it all, but Tree MD ended before it could note that: it finds out that nothing is to be done.
    const auto found = check(home.link, lookAt(*home.vault), GO);
    EXPECT_EQ(found.state, State::Same);
    ASSERT_TRUE(found.known);
    EXPECT_EQ(found.known->number, 2);
    EXPECT_EQ(home.send(), found.known);
    EXPECT_EQ(home.state(), State::Same);
    EXPECT_EQ(versions().size(), 2u);

    // The answer of the last step is lost, though it was done.
    home.write("Tomatoes", "third");
    server.after = [&](const http::Question& question, http::Answer& answer) {
        if (question.method == "PATCH" || (question.method == "POST" && question.address.ends_with("/git/refs")))
            answer = {0, {}, "lost", 0};
    };
    EXPECT_TRUE(home.send());
    server.after = nullptr;
    EXPECT_EQ(home.state(), State::Same);
    EXPECT_EQ(server.branches().size(), 4u) << "nothing is left of all the tries";

    // Something is left of a try in the same second.
    home.write("Tomatoes", "fourth");
    std::string left = server.branches().back();
    left.replace(0, 5, "v0004");
    server.write(left, "a", "b");
    EXPECT_TRUE(home.send());
    EXPECT_EQ(versions().front().number, 4);
    EXPECT_FALSE(server.refs.contains(left));

    std::atomic<bool> stop{true};
    EXPECT_THROW((void)Sending(*home.vault).send(home.link, 0, {}, NOW, {}, stop), github::Cancelled);
    EXPECT_EQ(home.unfinished(), 0);
}

TEST_F(SyncTest, WhatWasTamperedWithIsRefusedAndChangesNothing)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    const std::string firstList = server.filesOf("main").at("tree-md.json");
    work.write("Tomatoes", "second");
    ASSERT_TRUE(work.send());

    // Each file of the version is changed in one letter.
    const auto found = check(home.link, lookAt(*home.vault), GO);
    for (const auto& [path, hash] : server.trees[server.commits[found.head.present().commit].tree])
    {
        const std::string right = server.texts[hash];
        server.texts[hash][right.size() / 2] = right[right.size() / 2] == 'A' ? 'B' : 'A';
        Fetching fetching(home.directory, found.head.vault, found.head.present(), lookAt(*home.vault).files);
        EXPECT_TRUE(has(failureOf([&] { fetching.fetch(home.link, {}, GO); }), "damaged")) << path;
        server.texts[hash] = right;
    }
    // The manifest of an older version in the place of this one.
    {
        auto& now = server.trees[server.commits[found.head.present().commit].tree];
        const auto right = now;
        now = server.trees[server.commits[found.head.versions[1].commit].tree];
        Fetching fetching(home.directory, found.head.vault, found.head.present());
        EXPECT_TRUE(has(failureOf([&] { fetching.fetch(home.link, {}, GO); }), "damaged"));
        now = right;
    }
    EXPECT_EQ(home.text("Tomatoes"), "Water them daily");
    EXPECT_EQ(home.unfinished(), 0);

    // An old list in the place of the present one: the vault here is newer, so the user is asked.
    server.write("main", "tree-md.json", firstList);
    EXPECT_EQ(work.state(), State::Both);
    EXPECT_FALSE(work.send());
    // A list that cannot be read.
    auto list = nlohmann::json::parse(firstList);
    list["head"] = "1:AAAA";
    server.write("main", "tree-md.json", list.dump());
    EXPECT_EQ(work.state(), State::Locked);
    EXPECT_FALSE(failureOf([&] { (void)work.send(); }).empty());
    list["tree-md"] = 2;
    server.write("main", "tree-md.json", list.dump());
    EXPECT_TRUE(has(failureOf([&] { (void)work.state(); }), "newer version"));
}

TEST_F(SyncTest, OldVersionsAreRemovedAndNothingElse)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    server.write("v-mine", "a", "b");
    server.write("v0001_of_somebody", "a", "b");
    server.write("v9999_2026-12-31_19-30-05", "a", "b"); // a number that is still to come
    // The second one is not preferred, so it stays.
    work.write("Tomatoes", "of work");
    ASSERT_TRUE(work.send());
    home.write("Tomatoes", "of home");
    ASSERT_TRUE(home.send(2));
    for (int i = 4; i <= 33; ++i)
    {
        home.write("Tomatoes", "text " + std::to_string(i));
        ASSERT_TRUE(home.send(0, {}, NOW + i * 1000)) << i;
    }
    const auto all = versions();
    ASSERT_EQ(all.size(), MOST_VERSIONS + 1);
    EXPECT_EQ(all.front().number, 33);
    EXPECT_EQ(all[MOST_VERSIONS - 1].number, 4);
    EXPECT_EQ(all.back().number, 2);
    std::set<std::string> wanted{"main", "v-mine", "v0001_of_somebody", "v9999_2026-12-31_19-30-05"};
    for (const auto& each : all)
        wanted.insert(each.branch);
    const auto there = server.branches();
    EXPECT_EQ(std::set<std::string>(there.begin(), there.end()), wanted);
    for (const auto& each : all)
        EXPECT_TRUE(server.commits[server.refs[each.branch]].parents.empty()) << "a version has no past, or the old ones could not go";

    removeVersion(home.link, 2, GO);
    removeVersion(home.link, 33, GO);
    EXPECT_FALSE(server.refs.contains(all.back().branch));
    EXPECT_TRUE(server.refs.contains(all.front().branch)) << "the present one stays";
    EXPECT_EQ(versions().size(), MOST_VERSIONS);
}

TEST_F(SyncTest, OnlyWhatIsNewIsSent)
{
    std::string big;
    for (int i = 0; i < 700'000; ++i)
        big += std::to_string(i * 7);
    (void)home.vault->attachData(home.note("Tomatoes"), "big", big); // more than one piece
    (void)home.vault->attachData(home.note("Tomatoes"), "again", big);
    (void)home.vault->attachData(home.note("Tomatoes"), "empty", "");
    ASSERT_TRUE(home.send());
    const int large = server.count("POST", "/git/blobs");
    EXPECT_GE(large, 2);
    EXPECT_LE(large, 4) << "two files with the same in them are there once";
    openAtWork();
    EXPECT_EQ(read(*work.vault->attachmentFile(work.note("Tomatoes"), "big")), big);
    EXPECT_EQ(read(*work.vault->attachmentFile(work.note("Tomatoes"), "again")), big);
    EXPECT_EQ(read(*work.vault->attachmentFile(work.note("Tomatoes"), "empty")), "");

    server.questions.clear();
    home.write("Tomatoes", "other");
    ASSERT_TRUE(home.send());
    EXPECT_EQ(server.count("POST", "/git/blobs"), 0) << "the large file is there already";
    server.questions.clear();
    work.fetch();
    std::size_t reads = 0;
    for (const auto& question : server.questions)
        reads += question.address.find("/git/blobs/") != std::string::npos ? 1 : 0;
    EXPECT_LE(reads, 5u) << "nor is it fetched again";
    EXPECT_EQ(read(*work.vault->attachmentFile(work.note("Tomatoes"), "big")), big);
    EXPECT_EQ(work.state(), State::Same);
}

TEST_F(SyncTest, AnotherPassword)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    Account next = home.link.account;
    choosePassword(next, "another password");
    ASSERT_TRUE(home.send(0, next));
    home.link.account = next;
    EXPECT_EQ(home.state(), State::Same);

    EXPECT_EQ(work.state(), State::Locked);
    EXPECT_TRUE(has(failureOf([&] { (void)work.send(); }), "password was changed"));
    const auto lock = lockOf(work.link, GO);
    EXPECT_FALSE(usePassword(work.link.account, lock, "five words are quite long"));
    ASSERT_TRUE(usePassword(work.link.account, lock, "another password"));
    EXPECT_EQ(work.state(), State::Same) << "the notes are the same";

    // The versions from before can still be read.
    const auto all = versions();
    ASSERT_EQ(all.size(), 2u);
    Fetching fetching(root, home.store().setting("sync.vault"), all[1]);
    EXPECT_EQ(failureOf([&] { fetching.fetch(home.link, {}, GO); }), "");
}

TEST_F(SyncTest, TellsWhoHasChangesThatWereNotSent)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    tellWork(work.link, true, NOW, GO);
    const int commits = server.count("POST", "/git/commits");
    tellWork(work.link, true, NOW + 1, GO);
    EXPECT_EQ(server.count("POST", "/git/commits"), commits) << "it is told once";
    auto found = check(home.link, lookAt(*home.vault), GO);
    EXPECT_EQ(found.state, State::Same);
    ASSERT_EQ(found.others(home.link.computer).size(), 1u);
    EXPECT_EQ(found.others(home.link.computer)[0].computer.name, "WorkComputer");
    EXPECT_EQ(found.others(home.link.computer)[0].since, NOW);
    EXPECT_TRUE(found.others(work.link.computer).empty());

    // It stays while home sends, and goes when work does.
    home.write("Tomatoes", "x");
    ASSERT_TRUE(home.send());
    EXPECT_EQ(check(home.link, lookAt(*home.vault), GO).head.works.size(), 1u);
    work.fetch();
    work.write("Tomatoes", "y");
    ASSERT_TRUE(work.send());
    EXPECT_TRUE(check(home.link, lookAt(*home.vault), GO).head.works.empty());

    tellWork(work.link, true, NOW, GO);
    tellWork(work.link, false, NOW, GO);
    EXPECT_TRUE(check(home.link, lookAt(*home.vault), GO).head.works.empty());
    tellWork(work.link, true, NOW, GO);
    forgetWork(home.link, work.link.computer.id, GO);
    EXPECT_TRUE(check(home.link, lookAt(*home.vault), GO).head.works.empty());
}

TEST_F(SyncTest, ARepositoryThatDoesNotFitIsRefused)
{
    server.isPrivate = false;
    EXPECT_TRUE(has(failureOf([&] { (void)home.send(); }), "public"));
    EXPECT_TRUE(has(failureOf([&] { (void)tryRepository("me/notes", "github_pat_x", server.ask(), GO); }), "public"));
    server.isPrivate = true;
    server.mayWrite = false;
    EXPECT_TRUE(has(failureOf([&] { (void)tryRepository("me/notes", "github_pat_x", server.ask(), GO); }), "Contents: Read and write"));
    server.mayWrite = true;
    EXPECT_TRUE(has(failureOf([&] { (void)tryRepository("me/notes", "old", server.ask(), GO); }), "does not take the token"));
    server.write("main", "program.cpp", "int main() {}");
    EXPECT_TRUE(has(failureOf([&] { (void)tryRepository("me/notes", "github_pat_x", server.ask(), GO); }), "program.cpp"));

    // The versions of another vault.
    FakeGitHub other;
    Vault vault(root / "other");
    Link link{{"me/notes", "github_pat_x", {}, {}}, {newUuid(), "X"}, other.ask()};
    choosePassword(link.account, "password");
    const auto base = Sending(vault).send(link, 0, {}, NOW, {}, GO);
    ASSERT_TRUE(base);
    ASSERT_TRUE(home.send());
    Link mixed = home.link;
    mixed.ask = other.ask();
    EXPECT_EQ(check(mixed, lookAt(*home.vault), GO).state, State::Foreign);
    EXPECT_TRUE(has(failureOf([&] { (void)Sending(*home.vault).send(mixed, 0, {}, NOW, {}, GO); }), "another vault"));

    // A new repository in place of the first one goes on with the numbers, so that the other computer sees what is newer.
    FakeGitHub fresh;
    mixed.ask = fresh.ask();
    EXPECT_EQ(Sending(*home.vault).send(mixed, 0, {}, NOW, {}, GO)->number, 2);
}

TEST_F(SyncTest, AVersionOfANewerProgramIsNotFetched)
{
    ASSERT_TRUE(home.send());
    auto version = versions().front();
    version.format = Store::FORMAT + 1;
    EXPECT_TRUE(has(failureOf([&] { Fetching(home.directory, "x", version); }), "newer version of Tree MD"));
}

TEST_F(SyncTest, ACopyThatIsPutBackKnowsHowOldItIs)
{
    ASSERT_TRUE(home.send());
    home.store().copyTo(root / "copy.sqlite3");
    home.write("Tomatoes", "second");
    ASSERT_TRUE(home.send());
    home.vault.reset();
    fs::copy_file(root / "copy.sqlite3", home.directory / Vault::DATABASE_FILE, fs::copy_options::overwrite_existing);
    home.vault = std::make_unique<Vault>(home.directory);
    EXPECT_EQ(home.state(), State::Newer) << "it is not sent over the newer one";
    EXPECT_FALSE(home.send());
}

TEST_F(SyncTest, TheVaultStaysAsItIsIfItCannotBeReplaced)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    work.write("Tomatoes", "second");
    ASSERT_TRUE(work.send());
    const auto found = check(home.link, lookAt(*home.vault), GO);
    Fetching fetching(home.directory, found.head.vault, found.head.present());
    fetching.fetch(home.link, {}, GO);
    EXPECT_TRUE(has(failureOf([&] { fetching.replace(home.directory, false, NOW); }), "open in another window"));
    EXPECT_EQ(home.text("Tomatoes"), "Water them daily");

    // Only the last copies stay, and all that were not sent.
    home.vault.reset();
    for (const char* name : {"before-fetching-2026-01-01_10-00-00", "before-fetching-2026-01-02_10-00-00", "before-fetching-2026-01-03_10-00-00", "not-sent-2026-01-01_10-00-00", "mine"})
        fs::create_directories(home.directory / "backups" / name);
    fetching.replace(home.directory, false, NOW);
    std::set<std::string> names;
    for (const auto& each : fs::directory_iterator(home.directory / "backups"))
        names.insert(each.path().filename().string().substr(0, 26));
    EXPECT_EQ(names, (std::set<std::string>{"before-fetching-2026-01-02", "before-fetching-2026-01-03", "before-fetching-2026-12-31", "not-sent-2026-01-01_10-00-", "mine"}));
    home.vault = std::make_unique<Vault>(home.directory);
    EXPECT_EQ(home.text("Tomatoes"), "second");
}

TEST_F(SyncTest, WhatWasWrittenWhileAVersionIsFetchedIsKept)
{
    ASSERT_TRUE(home.send());
    openAtWork();
    work.write("Tomatoes", "second");
    ASSERT_TRUE(work.send());
    const auto found = check(home.link, lookAt(*home.vault), GO);
    ASSERT_EQ(found.state, State::Newer);
    Fetching fetching(home.directory, found.head.vault, found.head.present());
    fetching.fetch(home.link, {}, GO);
    home.write("Tomatoes", "written at the last moment");
    home.vault.reset();
    const auto copy = fetching.replace(home.directory, false, NOW);
    EXPECT_TRUE(copy.isKept);
    EXPECT_TRUE(copy.path.filename().string().starts_with("not-sent-"));
    Vault kept(copy.path);
    EXPECT_EQ(kept.store().note(kept.store().quickFind("Tomatoes").front().id)->content, "written at the last moment");
    home.vault = std::make_unique<Vault>(home.directory);
    EXPECT_EQ(home.text("Tomatoes"), "second");
}

TEST(GitHub, DoesNotWaitForAServerThatIsSilent)
{
    treemd::test::Server server({""}, true);
    http::Question question{.address = server.url(), .headers = {}, .encryptedOnly = false};
    question.silence = 1;
    const auto start = std::chrono::steady_clock::now();
    const auto answer = http::ask(question, GO);
    EXPECT_FALSE(answer.error.empty());
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(20));
}

TEST_F(SyncTest, TheConnectionIsKeptForEachVault)
{
    AppConfig config(root / "config");
    EXPECT_FALSE(accountOf(config, home.directory).isSet());
    keepAccount(config, home.directory, home.link.account);
    const auto computer = thisComputer(config);
    ASSERT_TRUE(config.save());
    AppConfig again(root / "config");
    EXPECT_EQ(accountOf(again, home.directory), home.link.account);
    EXPECT_EQ(accountOf(again, home.directory / "." / ""), home.link.account);
    EXPECT_FALSE(accountOf(again, root / "work").isSet());
    EXPECT_EQ(thisComputer(again).id, computer.id);
    EXPECT_FALSE(has(read(root / "config"), "five words"));
    keepAccount(again, home.directory, {});
    ASSERT_TRUE(again.save());
    EXPECT_FALSE(has(read(root / "config"), "github_pat_x"));
}
