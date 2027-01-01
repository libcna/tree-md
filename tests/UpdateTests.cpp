#include <gtest/gtest.h>

#include "treemd/core/Update.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

TEST(Update, VersionsAreComparedAsNumbers)
{
    EXPECT_TRUE(update::isNewer("0.10.0", "0.9.1"));
    EXPECT_TRUE(update::isNewer("1.0.0", "0.99.99"));
    EXPECT_FALSE(update::isNewer("0.2.0", "0.2.0"));
    EXPECT_FALSE(update::isNewer("0.1.9", "0.2.0"));
    for (const char* wrong : {"", "1", "1.2", "1.2.x", "v1.2.3", "1.2.3-beta", "1.2.3.4", "99999999999.0.0", "-1.0.0"})
        EXPECT_FALSE(update::isNewer(wrong, "0.0.1")) << wrong;
    EXPECT_FALSE(update::isNewer(appVersion(), appVersion()));
    EXPECT_TRUE(update::isNewer(appVersion(), "0.0.1")) << "our own version can be read";
}

TEST(Update, TheAnswerOfGitHub)
{
    const auto good = update::read(200, R"({"tag_name":"v0.3.0","html_url":"https://github.com/robertvokac/tree-md/releases/tag/v0.3.0","body":"- new","draft":false})");
    ASSERT_TRUE(good.release);
    EXPECT_EQ(good.release->version, "0.3.0");
    EXPECT_EQ(good.release->notes, "- new");
    EXPECT_FALSE(update::read(404, "{}").release);
    EXPECT_NE(update::read(403, "{}").error.find("later"), std::string::npos);
    for (const char* wrong : {"", "[]", "null", "{", "{}", R"({"tag_name":3,"html_url":"https://github.com/robertvokac/tree-md/"})", R"({"tag_name":"v0.3.0","html_url":"https://example.com/"})",
                              R"({"tag_name":"v0.3.0","html_url":"file:///etc/passwd"})", R"({"tag_name":"latest","html_url":"https://github.com/robertvokac/tree-md/x"})"})
    {
        const auto answer = update::read(200, wrong);
        EXPECT_FALSE(answer.release) << wrong;
        EXPECT_FALSE(answer.error.empty());
    }
}
