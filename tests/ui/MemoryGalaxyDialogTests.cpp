// The import from Memory Galaxy as the user does it. To be removed with core/MemoryGalaxy.hpp.
#include "WindowFixture.hpp"

#include "../LocalServer.hpp" // last: the headers of Windows give words such as TRANSPARENT another meaning

using namespace treemd;
using namespace treemd::test;

namespace
{
    class GalaxyDialogTest : public WindowTest
    {
    protected:
        void connect(const std::string& address, const std::string& port, const std::string& token)
        {
            answer([=, this](const std::shared_ptr<scene::Parent>& pane) {
                fieldWith(pane, "http://127.0.0.1")->setText(address);
                fieldWith(pane, "8000")->setText(port);
                clickText(pane, "Connect");
                EXPECT_NE(find(pane, "A token of Memory Galaxy is needed. Its settings make one; 'read only' is enough."), nullptr);
                field(pane, "mg_…")->setText(token);
                clickText(pane, "Connect");
            });
        }
    };
    std::string answerOf(const std::string& text) { return "HTTP/1.1 200 OK\r\nContent-Length: " + std::to_string(text.size()) + "\r\nConnection: close\r\n\r\n" + text; }
}

TEST_F(GalaxyDialogTest, CardsComeBelowTheOpenNote)
{
    const Id home = add("From the galaxy", ""), other = add("alpha", "");
    show(home);
    const std::string card = R"("space_id":"2","is_deleted":false,"tags":[],"aliases":[],"sources":[],"created_at":"2026-12-21T13:07:29+00:00","updated_at":"2026-12-21T13:07:29+00:00")";
    Server server({answerOf(R"({"data":[{"id":"1","name":"Empty"},{"id":"2","name":"C++"}]})"),
                   answerOf(R"({"sources":[],"cards":[{"public_id":"20261221000001","title":"alpha","content":"[[std::beta 20261221000002]]",)" + card + R"(},{"public_id":"20261221000002","title":"std::beta","content":"",)" + card + "}]}")});
    const std::string url = server.url();
    connect("127.0.0.1", url.substr(17, url.find('/', 17) - 17), "mg_x");
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        std::dynamic_pointer_cast<ComboBox<std::string>>(pane->lookup(".combo-box"))->getSelectionModel()->select(1);
        clickText(pane, "Read the cards");
    });
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "Import 2 cards of 'C++'?"), nullptr) << textsIn(pane);
        clickText(pane, "Import");
    });
    answer([this](const std::shared_ptr<scene::Parent>& pane) {
        EXPECT_NE(find(pane, "2 cards were imported."), nullptr) << textsIn(pane);
        EXPECT_EQ(fieldArea(pane)->getText(), "alpha");
        clickText(pane, "OK");
    });
    menu("Import from Memory Galaxy…");
    frames(4);
    treemd::Store& store = window->vault().store();
    const auto groups = store.children(store.info(home)->treeId, home);
    ASSERT_EQ(groups.size(), 2u);
    EXPECT_EQ(groups[0].title, "aIMPORTMG");
    EXPECT_EQ(groups[1].title, "bIMPORTMG");
    const auto cards = store.children(groups[0].treeId, groups[0].id);
    ASSERT_EQ(cards.size(), 1u);
    EXPECT_EQ(store.note(cards[0].id)->content, "[[std::beta]]");
    EXPECT_EQ(store.note(other)->content, "");
    int copies = 0;
    for (const auto& each : std::filesystem::directory_iterator(directory / "vault"))
        copies += each.path().string().ends_with("-before-import.sqlite3") ? 1 : 0;
    EXPECT_EQ(copies, 1);
}

TEST_F(GalaxyDialogTest, RawLinksAreSuggested)
{
    add("||", "");
    show(add("A", ""));
    editor()->requestFocus();
    type("[[[[|");
    frames(3);
    key(KeyCode::ENTER);
    EXPECT_EQ(editor()->getText(), "[[[[||]]]]");
    EXPECT_EQ(editor()->getCaretPosition(), 10);
}

/// With a Memory Galaxy that runs: TREEMD_GALAXY_PORT, TREEMD_GALAXY_TOKEN, and TREEMD_GALAXY_COPY for the folder that gets the database.
TEST_F(GalaxyDialogTest, DISABLED_ARealOne)
{
    const char *port = std::getenv("TREEMD_GALAXY_PORT"), *token = std::getenv("TREEMD_GALAXY_TOKEN"), *folder = std::getenv("TREEMD_GALAXY_COPY");
    ASSERT_TRUE(port && token && folder);
    show(add("From the galaxy", ""));
    connect("http://127.0.0.1", port, token);
    answerWith("Read the cards"); // of the first space
    std::chrono::steady_clock::time_point begin;
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        std::cout << textsIn(pane) << std::endl;
        begin = std::chrono::steady_clock::now();
        clickText(pane, "Import");
    });
    answer([&](const std::shared_ptr<scene::Parent>& pane) {
        std::cout << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count() << " ms " << textsIn(pane) << std::endl;
        clickText(pane, "OK");
    });
    menu("Import from Memory Galaxy…");
    frames(4);
    (void)window->vault().store().backUpInto(folder, "imported");
}
