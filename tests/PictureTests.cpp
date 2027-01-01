#include <gtest/gtest.h>

#include <chrono>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/Picture.hpp"
#include "treemd/core/PictureEdit.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace std::string_literals;

namespace
{
    /// The colour of a pixel as "rrggbbaa".
    std::string pixel(const picture::Pixels& pixels, int x, int y)
    {
        std::string out;
        for (std::size_t i = 0; i < 4; ++i)
        {
            const auto value = pixels.rgba.at((static_cast<std::size_t>(y) * static_cast<std::size_t>(pixels.width) + static_cast<std::size_t>(x)) * 4 + i);
            out += "0123456789abcdef"[value >> 4];
            out += "0123456789abcdef"[value & 15];
        }
        return out;
    }
    std::string failure(const std::string& bytes)
    {
        try
        {
            (void)picture::decode(bytes);
        }
        catch (const std::runtime_error& error)
        {
            return error.what();
        }
        return "";
    }
    /// One red pixel, without loss.
    const std::string WEBP = "RIFF\x1A\0\0\0WEBPVP8L\x0D\0\0\0\x2F\0\0\0\x10\x07\x10\x11\x11\x88\x88\xFE\x07\0"s;
}

TEST(Picture, WebP)
{
    EXPECT_EQ(picture::formatOf(WEBP), picture::Format::WebP);
    const auto size = picture::sizeOf(WEBP);
    ASSERT_TRUE(size);
    EXPECT_EQ(size->width, 1);
    EXPECT_EQ(size->height, 1);
    const auto pixels = picture::decode(WEBP);
    EXPECT_EQ(pixels.rgba.size(), 4u);
    EXPECT_EQ(pixels.width * pixels.height, 1);
    for (std::size_t length = 0; length < WEBP.size(); ++length)
        EXPECT_FALSE(failure(WEBP.substr(0, length)).empty()) << length;
}

TEST(Picture, Svg)
{
    const std::string svg = "<?xml version=\"1.0\"?>\n<!-- x --><svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20\" height=\"10\"><rect width=\"10\" height=\"10\" fill=\"#f00\"/><g opacity=\".5\"><rect x=\"10\" width=\"10\" height=\"10\" fill=\"blue\"/></g></svg>";
    EXPECT_EQ(picture::formatOf(svg), picture::Format::Svg);
    const auto pixels = picture::decode(svg);
    EXPECT_EQ(pixels.width, 40);
    EXPECT_EQ(pixels.height, 20);
    EXPECT_DOUBLE_EQ(pixels.scale, 2);
    EXPECT_EQ(pixel(pixels, 5, 5), "ff0000ff");
    EXPECT_EQ(pixel(pixels, 30, 5).substr(0, 6), "0000ff");
    EXPECT_LT(picture::decode("<svg viewBox='0 0 100000 50' xmlns='http://www.w3.org/2000/svg'/>").width, 4097);
    for (const std::string& wrong : {"<svg"s, "<svg xmlns='x' width='0' height='5'></svg>"s, "<svg><g></svg>"s})
        EXPECT_FALSE(failure(wrong).empty()) << wrong;
    EXPECT_FALSE(picture::formatOf("<!DOCTYPE html><html><svg></svg></html>"));
    EXPECT_FALSE(picture::formatOf("<!-- x --><html><svg></svg></html>"));
}

TEST(Picture, AnSvgCannotTakeTheComputer)
{
    const auto begin = std::chrono::steady_clock::now();
    const auto picture = [](const std::string& inside) { return "<svg xmlns='http://www.w3.org/2000/svg' xmlns:xlink='http://www.w3.org/1999/xlink' width='100' height='100'>" + inside + "</svg>"; };
    // Ten of ten of ten …
    std::string uses = "<g id='a0'><rect width='1' height='1'/></g>";
    for (int i = 1; i < 12; ++i)
    {
        uses += "<g id='a" + std::to_string(i) + "'>";
        for (int k = 0; k < 10; ++k)
            uses += "<use xlink:href='#a" + std::to_string(i - 1) + "'/>";
        uses += "</g>";
    }
    EXPECT_NE(failure(picture(uses)).find("too many"), std::string::npos);
    std::string patterns = "<defs><pattern id='p0' width='2' height='2' patternUnits='userSpaceOnUse'><rect width='2' height='2'/></pattern>";
    for (int i = 1; i < 12; ++i)
    {
        patterns += "<pattern id='p" + std::to_string(i) + "' width='90' height='90' patternUnits='userSpaceOnUse'>";
        for (int k = 0; k < 10; ++k)
            patterns += "<rect width='90' height='90' fill='url(#p" + std::to_string(i - 1) + ")'/>";
        patterns += "</pattern>";
    }
    EXPECT_NE(failure(picture(patterns + "</defs><rect width='100' height='100' fill='url(#p11)'/>")).find("too long"), std::string::npos);
    std::string deep;
    for (int i = 0; i < 100'000; ++i)
        deep += "<g>";
    EXPECT_NE(failure(picture(deep)).find("too deep"), std::string::npos);
    // No file of this computer, whatever it is.
    const auto pixels = picture::decode(picture("<image xlink:href='/dev/zero' width='100' height='100'/><image href='file:///etc/passwd' width='9' height='9'/>"));
    EXPECT_EQ(pixel(pixels, 5, 5), "00000000");
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(15));
}

TEST(PictureEdit, TheWidthInTheText)
{
    const auto widths = [](const std::string& text) {
        std::string out;
        for (const auto& each : edit::picturesOf(text))
            out += each.target + "=" + std::to_string(each.width) + " ";
        return out;
    };
    EXPECT_EQ(widths("![a|300](x.png) ![[y.png|200]] ![[z.png|name|100x50]] ![b](w.png) ![300](v.png) ![[u.png|name]] <img src=\"t.png\" width=\"40\">"),
              "x.png=300 attachment:y.png=200 attachment:z.png=100 w.png=0 v.png=0 attachment:u.png=0 t.png=40 ");
    const auto spans = md::parse("![a *b*|300](x) ![[y.png|200]]").children.at(0).spans;
    EXPECT_EQ(md::plainText(spans[0].children), "a b");
    EXPECT_EQ(md::plainText(spans.back().children), "y.png");

    std::string text = "`![a](x)`\n\n![a](x)\n\n| a |\n| --- |\n| ![a](x) ![[y.png]] |\n\n<img src=\"x\" alt=\"h\">\n";
    EXPECT_TRUE(edit::setPictureWidth(text, "x", 0, 300));
    EXPECT_NE(text.find("`![a](x)`\n\n![a|300](x)\n"), std::string::npos) << "not in the code: " << text;
    EXPECT_TRUE(edit::setPictureWidth(text, "x", 1, 200));
    EXPECT_TRUE(edit::setPictureWidth(text, "attachment:y.png", 0, 50));
    EXPECT_NE(text.find("| ![a\\|200](x) ![[y.png\\|50]] |"), std::string::npos) << text;
    EXPECT_TRUE(edit::setPictureWidth(text, "x", 2, 70));
    EXPECT_NE(text.find("<img width=\"70\" src=\"x\" alt=\"h\">"), std::string::npos) << text;
    EXPECT_EQ(widths(text), "x=300 x=200 attachment:y.png=50 x=70 ");
    EXPECT_TRUE(edit::setPictureWidth(text, "x", 0, 0));
    EXPECT_TRUE(edit::setPictureWidth(text, "x", 1, 0));
    EXPECT_TRUE(edit::setPictureWidth(text, "x", 2, 0));
    EXPECT_TRUE(edit::setPictureWidth(text, "attachment:y.png", 0, 0));
    EXPECT_EQ(text, "`![a](x)`\n\n![a](x)\n\n| a |\n| --- |\n| ![a](x) ![[y.png]] |\n\n<img src=\"x\" alt=\"h\">\n");
    EXPECT_FALSE(edit::setPictureWidth(text, "x", 3, 10));
    EXPECT_FALSE(edit::setPictureWidth(text, "nowhere", 0, 10));
}

TEST(PictureEdit, FromTheWebToAnAttachment)
{
    const std::string address = "https://a.org/p.png?a=1&b=2";
    std::string text = "![x|300](" + address + ") [link](" + address + ") `![x](" + address + ")` " + address + "\n\n![r][1] <img src=\"https://a.org/p.png?a=1&amp;b=2\">\n\n[1]: " + address + "\n";
    EXPECT_EQ(edit::pictureToAttachment(text, address, "my p(1).png"), 3);
    EXPECT_EQ(text, "![x|300](attachment:my%20p%281%29.png) [link](" + address + ") `![x](" + address + ")` " + address + "\n\n![r][1] <img src=\"attachment:my%20p%281%29.png\">\n\n[1]: attachment:my%20p%281%29.png\n");
    EXPECT_EQ(edit::pictureToAttachment(text, address, "x.png"), 0);
}
