#include <gtest/gtest.h>

#include <fstream>

#include "treemd/core/EmojiText.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

TEST(Settings, AreKeptInTheConfiguration)
{
    const auto file = std::filesystem::temp_directory_path() / ("treemd-config-" + newUuid());
    {
        AppConfig config(file);
        EXPECT_EQ(Settings::read(config), Settings()) << "nothing is there yet";
        Settings settings;
        settings.headingColors[1] = "#0000ff";
        settings.previewFontSize = 18;
        settings.write(config);
        EXPECT_TRUE(config.save());
#if !defined(_WIN32) // where the directory of the user is what keeps others out
        EXPECT_EQ(std::filesystem::status(file).permissions(), std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
#endif
    }
    AppConfig config(file);
    EXPECT_EQ(Settings::read(config).headingColors[1], "#0000ff");
    EXPECT_EQ(Settings::read(config).previewFontSize, 18);
    config.set("heading.2.color", "blue");
    config.set("preview.font.size", "9000");
    config.set("editor.font.size", "x");
    EXPECT_EQ(Settings::read(config).headingColors[1], Settings::DEFAULT_HEADING_COLORS[1]);
    EXPECT_EQ(Settings::read(config).previewFontSize, 40);
    EXPECT_EQ(Settings::read(config).editorFontSize, 13);
    std::filesystem::remove(file);
}

TEST(Settings, TheServerOfBeforeIsForgotten)
{
    const auto file = std::filesystem::temp_directory_path() / ("treemd-config-" + newUuid());
    {
        AppConfig config(file); // as version 0.5.0 has written it
        config.set("api", "on");
        config.set("api.port", "9000");
        config.set("api.token.1", "write|1|0000000000000000000000000000000000000000000000000000000000000000|script");
        config.set("api.token.20", "");
        config.set("look", "dark");
        ASSERT_TRUE(config.save());
    }
    {
        AppConfig config(file);
        Settings::forgetServer(config);
        ASSERT_TRUE(config.save());
    }
    std::ifstream in(file);
    EXPECT_EQ(std::string(std::istreambuf_iterator<char>(in), {}), "look=dark\n");
    in.close();
    std::filesystem::remove(file);
}

TEST(Emoji, AreToldFromLetters)
{
    const auto shown = [](std::string_view text) {
        std::string result;
        for (const auto& piece : splitEmoji(text))
            result += piece.emoji ? "[" + piece.text + "]" : piece.text;
        return result;
    };
    EXPECT_EQ(shown("Žluťoučký kůň 1 # * © ❤ ☺"), "Žluťoučký kůň 1 # * © ❤ ☺");
    EXPECT_EQ(shown("a 😀😂 b"), "a [😀][😂] b");
    EXPECT_EQ(shown("❤️ ⚠️ ©️"), "[❤️] [⚠️] [©️]");
    EXPECT_EQ(shown("👍🏽"), "[👍🏽]");
    EXPECT_EQ(shown("👨‍👩‍👧x"), "[👨‍👩‍👧]x");
    EXPECT_EQ(shown("❤️‍🔥 🏳️‍🌈"), "[❤️‍🔥] [🏳️‍🌈]");
    EXPECT_EQ(shown("🇨🇿🇸🇰"), "[🇨🇿][🇸🇰]");
    EXPECT_EQ(shown("1️⃣ 2"), "[1️⃣] 2");
    EXPECT_EQ(shown("⌚︎"), "⌚︎") << "the text asks for a plain sign";
    EXPECT_EQ(shown(""), "");
    EXPECT_NO_THROW((void)splitEmoji("\xF0\x9F\x98 \xff"));
}
