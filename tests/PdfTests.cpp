#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <random>

#include "core/Pdf.hpp"

using namespace treemd;

namespace
{
    /// Puts a PDF together of objects as they are written, with a table of their places or a wrong one.
    std::string file(const std::vector<std::string>& objects, const std::string& trailer = "/Root 1 0 R", int wrong = 0)
    {
        std::string text = "%PDF-1.4\n", table = "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
        for (std::size_t i = 0; i < objects.size(); ++i)
        {
            const std::string offset = std::to_string(static_cast<int>(text.size()) + wrong);
            table += std::string(10 - offset.size(), '0') + offset + " 00000 n \n";
            text += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
        }
        const std::size_t at = text.size();
        return text + table + "trailer\n<</Size " + std::to_string(objects.size() + 1) + " " + trailer + ">>\nstartxref\n" + std::to_string(at) + "\n%%EOF\n";
    }
    std::string stream(const std::string& data) { return "<</Length " + std::to_string(data.size()) + ">>\nstream\n" + data + "\nendstream"; }
    /// Three pages, which lead to each other by links, a group and the text of an article.
    std::vector<std::string> book()
    {
        return {"<</Type /Catalog /Pages 2 0 R /Outlines 12 0 R /OCProperties <</OCGs [13 0 R]>>>>",
                "<</Type /Pages /Kids [3 0 R 4 0 R] /Count 3 /MediaBox [0 0 100 200] /Resources <</Font <</F1 9 0 R>>>>>>",
                "<</Type /Page /Parent 2 0 R /Contents 6 0 R /Annots [<</Subtype /Link /Dest [5 0 R /Fit]>> 10 0 R] /B [11 0 R]>>",
                "<</Type /Pages /Parent 2 0 R /Kids [5 0 R 14 0 R] /Count 2 /Rotate 90>>",
                "<</Type /Page /Parent 4 0 R /Contents [7 0 R] /MediaBox [0 0 50 50] % a remark >>\n>>",
                stream("(first page) Tj"),
                "<</Length 8 0 R>>\nstream\r\n(second endstream page) Tj\nendstream",
                "26",
                "<</Type /Font /BaseFont /Helv#65tica /Name (a \\) (b) ) /W <0a0B>>>",
                "<</Subtype /Text /Contents (a remark) /P 3 0 R>>",
                "<</P 5 0 R /N 11 0 R /Secret (whole article)>>",
                "<</First 5 0 R /Title (the outline)>>",
                "<</Type /OCG /Name (layer)>>",
                "<</Type /Page /Parent 4 0 R /Contents 6 0 R /StructParents 3 /Next 11 0 R>>"};
    }
    bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
    std::string failure(const std::string& bytes)
    {
        try
        {
            (void)pdf::Document(bytes);
        }
        catch (const std::runtime_error& error)
        {
            return error.what();
        }
        return {};
    }
}

TEST(Pdf, PagesAreWrittenAsNumbers)
{
    using List = std::vector<std::size_t>;
    EXPECT_EQ(pdf::pagesIn("1-3, 7", 9), (List{1, 2, 3, 7}));
    EXPECT_EQ(pdf::pagesIn(" 7 ; 2 – 3,2,, ", 9), (List{2, 3, 7}));
    EXPECT_EQ(pdf::pagesIn("8-", 9), (List{8, 9}));
    for (const char* wrong : {"", " , ", "a", "0", "10", "3-2", "1-2-3", "-3", "1.5", "99999999999999999999999"})
        EXPECT_THROW((void)pdf::pagesIn(wrong, 9), std::runtime_error) << wrong;
    EXPECT_EQ(pdf::pagesText({1, 2, 3, 7, 9, 10}), "1-3, 7, 9, 10");
    EXPECT_EQ(pdf::pagesText({4}), "4");
}

TEST(Pdf, PagesAreTakenWithWhatTheyNeed)
{
    const pdf::Document document(file(book()));
    ASSERT_EQ(document.pages(), 3u);
    const std::string first = document.pick({1});
    EXPECT_TRUE(has(first, "(first page) Tj") && has(first, "/Helv#65tica") && has(first, "(a \\) (b) )") && has(first, "<0a0B>") && has(first, "/MediaBox [0 0 100 200 ]") && has(first, "(a remark)") && has(first, "(layer)")) << first;
    EXPECT_FALSE(has(first, "second") || has(first, "article") || has(first, "outline") || has(first, "/Link")) << first;
    const std::string others = document.pick({2, 3});
    EXPECT_TRUE(has(others, "(second endstream page) Tj") && has(others, "(first page) Tj") && has(others, "/MediaBox [0 0 50 50 ]") && has(others, "/Rotate 90") && has(others, "/Count 2")) << others;

    // What comes out can be read again.
    const pdf::Document again(others);
    ASSERT_EQ(again.pages(), 2u);
    EXPECT_TRUE(has(again.pick({1}), "second endstream page"));
    EXPECT_FALSE(has(again.pick({2}), "second endstream page"));
    EXPECT_THROW((void)document.pick({4}), std::runtime_error);
    EXPECT_THROW((void)document.pick({0}), std::runtime_error);
}

TEST(Pdf, PicturesThatThePageDoesNotShowAreLeftOut)
{
    const auto pages = [](const std::string& form) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R] /Resources 4 0 R>>", "<</Type /Page /Contents [5 0 R 6 0 R]>>", "<</Font 9 0 R /XObject <</Im1 7 0 R /Im10 8 0 R /Fm1 10 0 R>>>>",
                                   stream("q /Im10 Do Q /Fm1"), stream("Do"), stream("(other)"), stream("(shown)"), "<</F1 (font)>>", "<</Subtype /Form " + form + "/Length 6>>\nstream\n(form)\nendstream"}))
            .pick({1});
    };
    const std::string some = pages("/Resources <<>> ");
    EXPECT_TRUE(has(some, "(shown)") && has(some, "(font)") && has(some, "(form)") && !has(some, "(other)")) << some;
    EXPECT_TRUE(has(pages(""), "(other)")) << "the form may use what the page has";
}

TEST(Pdf, ADamagedTableIsMadeAnew)
{
    const std::string whole = pdf::Document(file(book())).pick({2});
    EXPECT_EQ(pdf::Document(file(book(), "/Root 1 0 R", 7)).pick({2}), whole) << "wrong places";
    EXPECT_EQ(pdf::Document(file(book(), "/Size 3", 0)).pick({2}), whole) << "no catalog is named";
    const std::string good = file(book());
    EXPECT_EQ(pdf::Document(good.substr(0, good.find("xref"))).pick({2}), whole) << "the end is missing";
    EXPECT_EQ(pdf::Document("some lines before\n" + good).pick({2}), whole);
    // The pages are found, but the table is wrong for what is on them.
    std::string half = good;
    const std::size_t entry = half.find("xref\n") + std::string("xref\n0 15\n").size() + 20 * 7;
    half.replace(entry, 10, "0000000011");
    EXPECT_EQ(pdf::Document(half).pick({2}), whole);
}

TEST(Pdf, OtherFilesAreRefused)
{
    EXPECT_EQ(failure(""), "This is not a PDF.");
    EXPECT_EQ(failure("PK\3\4"), "This is not a PDF.");
    EXPECT_TRUE(has(failure("%PDF-1.4\nnothing"), "damaged"));
    EXPECT_TRUE(has(failure(file(book(), "/Root 1 0 R /Encrypt <</Filter /Standard>>")), "encrypted"));
    // Pages that are below themselves, and values without an end.
    EXPECT_TRUE(has(failure(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [2 0 R 2 0 R]>>"})), "damaged"));
    EXPECT_TRUE(has(failure(file({"<</Type /Catalog /Pages 2 0 R>>", "2 0 R"})), "damaged"));
    EXPECT_TRUE(has(failure(file({"<</Type /Catalog /Pages 2 0 R>>", std::string(100'000, '[')})), "damaged"));
}

TEST(Pdf, NothingMakesItCrash)
{
    const std::string good = file(book());
    std::mt19937 random(7);
    for (int i = 0; i < 3000; ++i)
    {
        std::string broken = good;
        for (int k = 0; k < 1 + i % 5; ++k)
            broken[random() % broken.size()] = i % 2 == 0 ? static_cast<char>(random()) : "0123456789<>[]()/R "[random() % 19];
        if (i % 7 == 0)
            broken.resize(random() % broken.size());
        try
        {
            const pdf::Document document(broken);
            (void)document.pick({document.pages()});
        }
        catch (const std::runtime_error&)
        {
            continue;
        }
    }
}

TEST(Pdf, CompressedDataAreUnpacked)
{
    const auto bytes = [](std::initializer_list<int> values) { return std::string(values.begin(), values.end()); };
    // "hello hello hello hello" by zlib, with codes that are fixed, and "ab" that is only stored.
    const std::string packed = bytes({0x78, 0x9c, 0xcb, 0x48, 0xcd, 0xc9, 0xc9, 0x57, 0xc8, 0x40, 0x27, 0x01, 0x68, 0x03, 0x08, 0xb1});
    EXPECT_EQ(pdf::inflate(packed, 1000), "hello hello hello hello");
    EXPECT_EQ(pdf::inflate(packed, 7), "hello h");
    EXPECT_EQ(pdf::inflate(packed.substr(0, 6), 1000).substr(0, 3), "hel") << "what is there of a part";
    EXPECT_EQ(pdf::inflate(bytes({0x78, 0x01, 0x01, 0x02, 0x00, 0xfd, 0xff, 'a', 'b'}), 1000), "ab");
    EXPECT_EQ(pdf::inflate("", 1000), "");
}

/// With files that are on this computer: TREEMD_PDFS is a folder, whose files are split into TREEMD_PDFS_OUT.
TEST(Pdf, DISABLED_RealFiles)
{
    const char *in = std::getenv("TREEMD_PDFS"), *out = std::getenv("TREEMD_PDFS_OUT");
    ASSERT_TRUE(in && out);
    for (const auto& each : std::filesystem::directory_iterator(in))
    {
        std::ifstream stream(each.path(), std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(stream), {}};
        std::cout << each.path().filename().string() << " " << bytes.size();
        try
        {
            const pdf::Document document(bytes);
            const std::size_t count = document.pages();
            std::vector<std::size_t> wanted{1, (count + 1) / 2, count};
            wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
            const std::string picked = document.pick(wanted);
            std::ofstream(std::filesystem::path(out) / each.path().filename(), std::ios::binary) << picked;
            std::cout << " pages " << count << " picked " << pdf::pagesText(wanted) << " bytes " << picked.size() << std::endl;
        }
        catch (const std::runtime_error& error)
        {
            std::cout << " refused: " << error.what() << std::endl;
        }
    }
}
