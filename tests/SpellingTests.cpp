#include <gtest/gtest.h>

#include <chrono>
#include <fstream>

#include "RemovedDirectory.hpp"
#include "treemd/core/Spelling.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    std::string checked(const std::string& text)
    {
        std::string result;
        for (const auto& place : wordsToCheck(text))
            result += (result.empty() ? "" : ",") + text.substr(place.at, place.length);
        return result;
    }
}

TEST(Spelling, OnlyWordsAreChecked)
{
    EXPECT_EQ(checked("# Žluťoučký kůň, *don't* „ahoj“ (e-mail) – ne."), "Žluťoučký,kůň,don't,ahoj,e-mail,ne");
    EXPECT_EQ(checked("std::move main.cpp a/b x86 snake_case camelCase HTML me@x.cz #tag $x End.Next word"), "word");
    EXPECT_EQ(checked("one `code here`s two ``a ` b`` three"), "one,two,three");
    EXPECT_EQ(checked("[shown](https://nic.cz/slovo) [[target|label]] <b class=\"x\">bold</b> <!-- no --> {{date}} last"), "shown,bold,last");
    EXPECT_EQ(checked("one\n```cpp\nint nope;\n```\ntwo\n\n    indented code\n\nthree\n- item\n\n    still item\n"), "one,two,three,item,still,item");
    EXPECT_EQ(checked("~~~\nopen block"), "");
    EXPECT_EQ(checked("Слово 日本語 ab日本"), "Слово");
    EXPECT_EQ(checked("[[open `open [open](x"), "open,open,open");
}

TEST(Spelling, CzechAndEnglishTogether)
{
    RemovedDirectory root{std::filesystem::temp_directory_path() / ("treemd-spelling-" + newUuid())};
    std::filesystem::create_directories(root);
    const auto own = root / "own" / "words.txt";
    {
        Spelling spelling({TREEMD_DICTIONARIES}, own);
        EXPECT_EQ(join(spelling.languages(), ","), "cs_CZ,en_US");
        EXPECT_FALSE(spelling.isActive());
        EXPECT_TRUE(spelling.isRight("qwrtz")) << "without a language nothing is wrong";
        spelling.use({"cs_CZ", "en_US", "xx_XX"});
        const auto begin = std::chrono::steady_clock::now();
        EXPECT_TRUE(spelling.isRight("nejkrásnějšího"));
        EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(3));
        for (const char* word : {"kočka", "Praha", "beautiful", "don’t", "Kočičkami", "kočka-pes"})
            EXPECT_TRUE(spelling.isRight(word)) << word;
        for (const char* word : {"kočkaa", "beatiful", "Tremd", "bílí-beatiful"})
            EXPECT_FALSE(spelling.isRight(word)) << word;
        const auto suggestions = spelling.suggestions("beatiful");
        EXPECT_NE(std::ranges::find(suggestions, "beautiful"), suggestions.end());
        EXPECT_LE(suggestions.size(), 6u);
        spelling.learn("Tremd");
        spelling.learn("tremd");
        EXPECT_TRUE(spelling.isRight("Tremd"));
        spelling.use({"en_US"});
        EXPECT_FALSE(spelling.isRight("kočka"));
    }
    std::ifstream in(own);
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in), {}), "Tremd\n");
    Spelling again({root, TREEMD_DICTIONARIES}, own);
    again.use({"en_US"});
    EXPECT_TRUE(again.isRight("tremd"));
}
