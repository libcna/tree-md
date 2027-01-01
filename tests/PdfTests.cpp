#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <random>

#include "treemd/core/Pdf.hpp"

using namespace treemd::core;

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
                "<</Type /Pages /Kids [3 0 R 4 0 R] /Count 3 /MediaBox [0 0 100 200] /Resources <</Font <</F1 9 0 R /F2 11 0 R>> /Properties <</L 13 0 R>>>>>>",
                "<</Type /Page /Parent 2 0 R /Contents 6 0 R /Annots [<</Subtype /Link /Dest [5 0 R /Fit]>> 10 0 R] /B [11 0 R]>>",
                "<</Type /Pages /Parent 2 0 R /Kids [5 0 R 14 0 R] /Count 2 /Rotate 90>>",
                "<</Type /Page /Parent 4 0 R /Contents [7 0 R] /MediaBox [0 0 50 50] % a remark >>\n>>",
                stream("/OC /L BDC /F#31 9 Tf (first page) Tj EMC"),
                "<</Length 8 0 R>>\nstream\r\n(second endstream page) Tj\nendstream",
                "26",
                "<</Type /Font /BaseFont /Helv#65tica /Name (a \\) (b) ) /W <0a0B>>>",
                "<</Subtype /Text /Contents (a remark) /P 3 0 R>>",
                "<</P 5 0 R /N 11 0 R /Secret (whole article)>>",
                "<</First 5 0 R /Title (the outline)>>",
                "<</Type /OCG /Name (layer)>>",
                "<</Type /Page /Parent 4 0 R /Contents 6 0 R /StructParents 3 /Next 11 0 R>>"};
    }
    /// Two pages; all pages, and what is drawn on them, have the resources of the whole book.
    std::vector<std::string> shared()
    {
        const auto form = [](const std::string& content, const std::string& more = "") { return "<</Subtype /Form " + more + "/Length " + std::to_string(content.size()) + ">>\nstream\n" + content + "\nendstream"; };
        return {
            "<</Type /Catalog /Pages 2 0 R /AcroForm <</Fields [16 0 R]>> /OCProperties <</OCGs [20 0 R 21 0 R] /D <</Order [(chapter of page 2) 21 0 R] /OFF [20 0 R 21 0 R]>>>>>>",
            "<</Kids [3 0 R 4 0 R] /Resources 5 0 R>>",
            "<</Type /Page /Contents 6 0 R /Annots [17 0 R]>>",
            "<</Type /Page /Contents 7 0 R /Annots [18 0 R]>>",
            "<</XObject <</One 8 0 R /Inner 9 0 R /Two 10 0 R /Own 11 0 R>> /Pattern <</P1 12 0 R /P2 13 0 R>> /ExtGState <</G1 <</SMask <</S /Alpha /G 14 0 R>>>> /G2 <</SMask <</G 10 0 R>>>>>>"
            " /Properties <</L1 20 0 R /L2 21 0 R /T2 <</ActualText (text of page 2)>>>> /Font <</T 19 0 R>> /Other (of page 2)>>",
            stream("/One Do /Own%x\nDo /Pattern cs /P1 scn /G1 gs /T 1 Tf /OC /L1 BDC (a /Two /P2 /G2 /T2) Tj"),
            stream("/Two Do /P2 scn /G2 gs /T2 BDC"),
            form("(one) Tj /Inner Do"),
            form("(inner) Tj /One Do"),
            form("(words of page 2) Tj"),
            form("(own) Tj /Pattern cs /P1 SCN", "/Resources 5 0 R "),
            form("(pattern) Tj"),
            form("(pattern of page 2) Tj"),
            form("(mask) Tj /Glyph Do"),
            form("(glyph) Tj /Inner Do"),
            "<</T (form) /V (value of page 2) /Kids [22 0 R 18 0 R]>>",
            "<</Subtype /Widget /Parent 22 0 R /AA <</K <</JS (script)>>>> /AP <</N 9 0 R>>>>",
            "<</Subtype /Widget /Parent 16 0 R /MK <</CA (field of page 2)>>>>",
            "<</Type /Font /Subtype /Type3 /Resources 5 0 R /CharProcs <</a 15 0 R>>>>",
            "<</Type /OCG /Name (layer)>>",
            "<</Type /OCG /Name (layer of page 2)>>",
            "<</FT /Tx /V (value) /Parent 16 0 R /Kids [17 0 R]>>",
        };
    }
    bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
    std::string packedByLzw(const std::string& text)
    {
        std::map<std::string, unsigned> words;
        const auto restart = [&words] {
            words.clear();
            for (unsigned i = 0; i < 256; ++i)
                words[std::string(1, static_cast<char>(i))] = i;
        };
        std::string packed;
        unsigned long hold = 0;
        unsigned held = 0, next = 258, width = 9;
        const auto put = [&](unsigned code) {
            hold = (hold << width) | code;
            for (held += width; held >= 8; held -= 8)
                packed += static_cast<char>(hold >> (held - 8));
        };
        restart();
        put(256);
        std::string word;
        for (const char c : text)
        {
            if (words.contains(word + c))
            {
                word += c;
                continue;
            }
            put(words.at(word));
            words[word + c] = next++;
            width = next > 2047 ? 12 : next > 1023 ? 11 : next > 511 ? 10 : 9;
            if (next == 4094)
            {
                put(256);
                restart();
                next = 258;
                width = 9;
            }
            word = c;
        }
        put(words.at(word));
        put(257);
        return packed + static_cast<char>(hold << (8 - held));
    }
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
    EXPECT_FALSE(has(first, "second") || has(first, "article") || has(first, "outline") || has(first, "/Link") || has(first, "/F2")) << first;
    const std::string others = document.pick({2, 3});
    EXPECT_TRUE(has(others, "(second endstream page) Tj") && has(others, "(first page) Tj") && has(others, "/MediaBox [0 0 50 50 ]") && has(others, "/Rotate 90") && has(others, "/Count 2")) << others;

    EXPECT_FALSE(has(document.pick({2}), "Helv") || has(document.pick({2}), "(layer)")) << "fonts and layers of other pages";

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
                                   stream("q /Im10 Do Q /F1 9 Tf /Fm1"), stream("Do"), stream("(other)"), stream("(shown)"), "<</F1 (font)>>", "<</Subtype /Form " + form + "/Length 6>>\nstream\n(form)\nendstream"}))
            .pick({1});
    };
    const std::string some = pages("/Resources <<>> ");
    EXPECT_TRUE(has(some, "(shown)") && has(some, "(font)") && has(some, "(form)") && !has(some, "(other)")) << some;
    const std::string borrowed = pages("");
    EXPECT_TRUE(has(borrowed, "(shown)") && has(borrowed, "(form)") && !has(borrowed, "(other)")) << borrowed;
}

TEST(Pdf, NothingOfOtherPagesComesAlong)
{
    const pdf::Document document(file(shared()));
    const std::string first = document.pick({1});
    for (const char* wanted : {"(one)", "(inner)", "(own)", "(pattern)", "(mask)", "(glyph)", "(layer)", "/OFF ["})
        EXPECT_TRUE(has(first, wanted)) << wanted << "\n" << first;
    EXPECT_FALSE(has(first, "of page 2") || has(first, "script") || has(first, "(value)")) << first;
    EXPECT_EQ(pdf::Document(first).pick({1}).size(), first.size()) << "nothing more can be left out";
    const std::string second = document.pick({2});
    EXPECT_TRUE(has(second, "words of page 2") && has(second, "pattern of page 2") && has(second, "text of page 2") && has(second, "field of page 2") && has(second, "value of page 2") && !has(second, "(one)")) << second;
}

TEST(Pdf, WhatStandsInATextIsNoUse)
{
    const auto picked = [](const std::string& content) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>",
                                   "<</Type /Page /Contents 4 0 R /Resources <</XObject <</F1 5 0 R /F2 6 0 R>> /ColorSpace <</F2 7 0 R /C1 8 0 R>> /Font <</F2 9 0 R>> /Shading <</F2 10 0 R>>>>>>", stream(content), stream("(shown)"), stream("(other 1)"),
                                   "[/Indexed /DeviceRGB 0 (other 2)]", "[/Indexed /DeviceRGB 0 (colors)]", "<</Name (other 3)>>", "<</Name (other 4)>>"}))
            .pick({1});
    };
    for (const std::string& text : std::vector<std::string>{
             "(the words /F2 Do in a text) Tj", "(one (in /F2 Do another\\) /F2 Do) /F2 Do) Tj", "(\\\\) Tj (/F2 Do) Tj", "% /F2 Do\n", "[(/F2 Do) -20 (/F2 sh)] TJ", "/Span <</ActualText (/F2 Do) /F2 (x)>> BDC EMC", "<2F4632> Tj", "/F2 pop 1 Do",
             "BI /W 21 /H 1 /CS /C1 /BPC 8 ID ( /F2 Do EI \x01( /F2 cs\nEI", "BI /W 1 /H 1 ID \x80(\x02 EI Q (\x80\x81) Tj"})
    {
        const std::string page = picked("q " + text + " /F1 Do Q");
        EXPECT_TRUE(has(page, "(shown)")) << text;
        EXPECT_FALSE(has(page, "(other")) << text << "\n" << page.substr(0, 1500);
        EXPECT_EQ(has(page, "(colors)"), has(text, "/C1")) << text;
    }
    EXPECT_TRUE(has(picked("/F2 9 Tf"), "(other 3)"));
    EXPECT_TRUE(has(picked("/F2 sh"), "(other 4)"));
    EXPECT_TRUE(has(picked("/F2 cs"), "(other 2)"));
    EXPECT_TRUE(has(picked("(\\(/F1 Do) Tj/F2 Do"), "(other 1)"));
    for (const std::string& damaged : std::vector<std::string>{"(/F2 Do", "(\\", "<", "/", "BI ID", "BI ID EI BI /CS ID", "<<", "%"})
        (void)picked(damaged);
}

TEST(Pdf, PicturesInAContentEndWhereTheirDataEnd)
{
    const auto picked = [](const std::string& content) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>", "<</Type /Page /Contents 4 0 R /Resources <</XObject <</F1 5 0 R /F2 6 0 R>> /ColorSpace <</C1 [/Indexed /DeviceRGB 0 (colors)] /C3 [/ICCBased 7 0 R] /C5 [/DeviceN [/A /B /C /D /E] /DeviceCMYK 7 0 R]>>>>>>",
                                   stream(content), stream("(shown)"), stream("(other)"), "<</N 3 /Length 0>>\nstream\n\nendstream"}))
            .pick({1});
    };
    // The data look like the end of the picture and the content after it.
    const std::string trap = "\x01 EI /F2 Do q Q q Q q Q q Q \x02(", filler(60 - trap.size(), '\x03'), data = trap + filler; // 60 bytes
    const std::string stored = std::string("\x78\x01\x01\x3C\x00\xC3\xFF", 7) + data + "sum4";
    const std::string jpeg = std::string("\xFF\xD8\xFF\xFE\x00\x3E", 6) + data + std::string("\xFF\xDA\x00\x03\x01", 5) + data + std::string("\xFF\x00\xFF\xD3\x05\xFF\xD9", 7);
    const std::vector<std::pair<std::string, std::string>> pictures{
        {"/W 60 /H 1 /CS /G /BPC 8", data}, {"/W 5 /H 4 /CS /RGB /BPC 8", data}, {"/Width 5 /Height 3 /ColorSpace /DeviceCMYK /BitsPerComponent 8", data}, {"/W 60 /H 1 /CS /C1 /BPC 8", data}, {"/W 20 /H 1 /CS /C3 /BPC 8", data},
        {"/W 12 /H 1 /CS /C5 /BPC 8", data}, {"/W 60 /H 1 /CS [/Indexed /RGB 1 <000000FFFFFF>] /BPC 8", data}, {"/W 47 /H 10 /IM true", data}, {"/W 9 /H 9 /L 60 /CS /Nowhere", data},
        {"/F /Fl", stored}, {"/F [/FlateDecode]", stored}, {"/F /RL", std::string(1, '\x3B') + data + '\x80'}, {"/F /DCT", jpeg}, {"/F /A85", "9jq EI /F2 Do q Q q Q q Q ~>"},
        {"/F /CCF /DP <</K -1 /Columns 9>>", data + std::string("\x00\x10\x01", 3)}, {"/F /CCF", data + std::string("\x00\x10\x01\x00\x10\x01\x00\x10\x01", 9)}, {"/F /CCF /DP [<</K 4>>]", data + std::string("\x00\x18\x00\x80", 4)}};
    for (const auto& [about, bytes] : pictures)
        for (const char* gap : {" ", "\n", "\r\n"})
        {
            const std::string page = picked("BI " + about + " ID" + gap + bytes + "\nEI Q /F1 Do");
            EXPECT_TRUE(has(page, "(shown)")) << about;
            EXPECT_FALSE(has(page, "(other)")) << about;
        }
    EXPECT_TRUE(has(picked("BI /W 60 /H 1 /CS /C1 /BPC 8 ID " + data + " EI"), "(colors)"));
    // What is damaged does not take away what comes after it, if there are no other pages.
    for (const std::string& damaged : std::vector<std::string>{"/W 99 /H 99 /CS /G /BPC 8 ID \x01\x02", "/F /Fl ID \x01\x02", "/F /DCT ID \xFF\xD8\xFF\xFE", "/F /CCF ID \x01\x02", "(what) /W ID \x01", "/W 9"})
        EXPECT_TRUE(has(picked("BI " + damaged + "\nEI Q /F1 Do Q BI /W 1 /H 1 /CS /Nowhere /BPC 8 ID \x01\nEI /F2 Do"), "(shown)")) << damaged;
}

TEST(Pdf, NothingIsPickedIfItIsNotSureWhatBelongsToAPage)
{
    const auto book = [](const std::string& content) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R 7 0 R] /Resources <</XObject <</F1 5 0 R /F2 6 0 R>>>>>>", "<</Type /Page /Contents 4 0 R>>", stream(content), stream("(shown)"), stream("(other)"), "<</Type /Page /Contents 8 0 R>>", stream("/F2 Do")}));
    };
    const std::string start = "BI /W 9 /H 9 /BPC 8 /CS /Nowhere ID ";
    for (const std::string& unsure : std::vector<std::string>{start + "\x01 EI /F2 Do q Q q Q q Q \x02\nEI /F1 Do", start + "\x01 EI /F2 Do q Q q Q q Q (\x02\nEI /F1 Do", start + "\x01 /F1 Do", "BI /W (9 ID \x01\nEI /F1 Do", "BI /F /Fl ID \x01 EI /F2 Do q Q q Q q Q\nEI /F1 Do"})
    {
        const pdf::Document document = book(unsure);
        EXPECT_THROW((void)document.pick({1}), std::runtime_error) << unsure;
        EXPECT_FALSE(has(document.pick({2}), "(shown)")) << "the other page is good";
        const std::string all = document.pick({1, 2});
        EXPECT_TRUE(has(all, "(shown)") && has(all, "(other)")) << unsure;
    }
    // Only one place looks like the end.
    for (const std::string& sure : std::vector<std::string>{start + "\x01\x02\nEI /F1 Do", start + "\x01\nEI Q q BI /W 1 /H 1 /IM true ID \x01\nEI /F1 Do Q"})
    {
        const std::string page = book(sure).pick({1});
        EXPECT_TRUE(has(page, "(shown)") && !has(page, "(other)")) << sure;
    }
}

TEST(Pdf, OnlyTheSignsThatAreShownComeAlong)
{
    // Two pages have a font together, whose signs are contents.
    const std::string font = "/Type /Font /Subtype /Type3 /FontMatrix [1 0 0 1 0 0] /Own 13 0 R ", names = "/Encoding <</Differences [65 /A /B 200 /C 10 /D /E]>> ";
    const auto picked = [&](const std::string& content, const std::string& encoding, std::size_t page = 1) {
        const auto form = [](const std::string& text, const std::string& more = "") { return "<</Subtype /Form " + more + "/Length " + std::to_string(text.size()) + ">>\nstream\n" + text + "\nendstream"; };
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R 4 0 R] /Resources 5 0 R>>", "<</Type /Page /Contents 6 0 R>>", "<</Type /Page /Contents 7 0 R>>",
                                   "<</Font <</T 8 0 R /Direct <<" + font + encoding + "/CharProcs 14 0 R>> /H <</Subtype /Type1 /Name (plain)>>>> /XObject <</F 15 0 R /P 16 0 R /N 17 0 R>> /ExtGState <</G <</Font [8 0 R 9]>>>>>>", stream(content), stream("/T 1 Tf (B) Tj"),
                                   "<<" + font + encoding + "/CharProcs <</A 9 0 R /B 10 0 R /C 11 0 R /D 12 0 R /E 18 0 R>>>>", stream("(sign A)"), stream("(sign B)"), stream("(sign C)"), stream("(sign D)"), stream("(private)"), "<</A 9 0 R /B 10 0 R>>", form("(A) Tj"), form("/U 1 Tf (\\101) Tj", "/Resources <</Font <</U 8 0 R>>>> "),
                                   form("/None 1 Tf (B) Tj", "/Next 13 0 R "), stream("/T 1 Tf (A) Tj (sign E)")}))
            .pick({page});
    };
    const auto signs = [](const std::string& page) {
        std::string found;
        for (const char c : std::string("ABCDE"))
            if (has(page, std::string("(sign ") + c + ")"))
                found += c;
        return found;
    };
    const std::vector<std::pair<std::string, std::string>> contents{{"/T 1 Tf (A) Tj", "A"}, {"/T 1 Tf (AB) Tj", "AB"}, {"/T 1 Tf [(A) -5 <C8>] TJ", "AC"}, {"/T 1 Tf <41 4> Tj", "A"}, {"/T 1 Tf (\\101\\310\\012) Tj", "ACD"}, {"/T 1 Tf (\\n) '", "D"},
                                                                    {"/T 1 Tf 1 2 (\\\nA) \"", "A"}, {"/T 1 Tf (A) Tj /H 1 Tf (B) Tj", "A"}, {"/T 1 Tf q /H 1 Tf (B) Tj Q (A) Tj", "A"}, {"/Direct 1 Tf (A) Tj", "A"}, {"/T 1 Tf /F Do", "A"}, {"/P Do", "A"}, {"/T 1 Tf /N Do", ""},
                                                                    {"/G gs (A) Tj", "A"}, {"/H 1 Tf (B) Tj", ""}, {"/T 1 Tf (\\013) Tj", "AE"}, {"(B) Tj /T 1 Tf", ""}, {"/T 1 Tf (\\", ""}, {"/T 1 Tf (\\1", ""}, {"/T 1 Tf (\\\r", ""}};
    for (const auto& [content, wanted] : contents)
    {
        const std::string page = picked(content, names);
        EXPECT_EQ(signs(page), wanted) << content;
        EXPECT_FALSE(has(page, "(private)")) << content;
    }
    EXPECT_EQ(signs(picked("/T 1 Tf (A) Tj", names, 2)), "B");
    // Usual names, and those that are in tables only.
    EXPECT_EQ(signs(picked("/T 1 Tf (AC) Tj", "/Encoding /WinAnsiEncoding ")), "AC");
    EXPECT_EQ(signs(picked("/T 1 Tf (A\\240) Tj", "/Encoding /WinAnsiEncoding ")), "A") << "there is no other sign";
}

TEST(Pdf, OfTwoEntriesWithOneNameTheLastCounts)
{
    const auto picked = [](const std::string& resources) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R 5 0 R]>>", "<</Type /Page /Contents 4 0 R /Resources <<" + resources + ">>>>", stream("/B gs /B 1 Tf"), "<</Type /Page>>"})).pick({1});
    };
    const std::string first = "/ExtGState <</A <</CA 1>> /B <</CA 2>>>> ", last = "/ExtGState <</B <</CA 3>>>> ";
    std::string page = picked(first + "/Font <</B <</Name (font)>>>> " + last);
    EXPECT_TRUE(has(page, "/CA 3") && has(page, "(font)")) << page;
    EXPECT_FALSE(has(page, "/CA 1") || has(page, "/CA 2")) << page;
    page = picked(last + first);
    EXPECT_TRUE(has(page, "/CA 2")) << page;
    EXPECT_FALSE(has(page, "/CA 1") || has(page, "/CA 3")) << page;
    page = picked("/Font <</B <</Name (one)>> /#42 <</Name (two)>>>>");
    EXPECT_TRUE(has(page, "(two)")) << page;
    EXPECT_FALSE(has(page, "(one)")) << page;
}

TEST(Pdf, PartsThatLeadToThemselvesAreWrittenOnce)
{
    const auto picked = [](const std::string& resources, const std::string& glyphs) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R 8 0 R]>>", "<</Type /Page /Contents 4 0 R /Resources 5 0 R>>", stream("/T 1 Tf (A) Tj"), resources, stream("/T 1 Tf (sign A)"), glyphs, "<</Type /Page>>"})).pick({1});
    };
    const auto count = [](const std::string& text, const std::string& part) {
        int found = 0;
        for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + 1))
            ++found;
        return found;
    };
    // The signs of a font use the resources that the font itself is in.
    const std::string page = picked("<</Font <</T <</Type /Font /Subtype /Type3 /Resources 5 0 R /CharProcs <</A 6 0 R>>>>>>>>", "null");
    EXPECT_EQ(count(page, "(sign A)"), 1) << page;
    EXPECT_EQ(count(page, "/Type3"), 2) << page; // in the page, and in the resources of the signs
    EXPECT_EQ(pdf::Document(page).pages(), 1u);
    EXPECT_EQ(count(pdf::Document(page).pick({1}), "(sign A)"), 1);
    // Damaged: a sign that is a font with these signs.
    const std::string font = "<</Subtype /Type3 /CharProcs 7 0 R>>";
    EXPECT_LT(picked("<</Font <</T " + font + ">>>>", "<</A " + font + " /#41 6 0 R /B " + font + ">>").size(), 3000u);
    EXPECT_LT(picked("<</Font <</T " + font + ">>>>", "<</A " + font + ">>").size(), 3000u);
}

TEST(Pdf, NoPasswordComesAlong)
{
    const std::string look = "/Tx BMC /Span <</ActualText (secret)>> BDC (***) Tj EMC EMC";
    for (const char* field : {"/Ff 8192 /V (secret)", "/Parent 7 0 R"})
    {
        const std::string page = pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>", "<</Type /Page /Contents 4 0 R /Annots [5 0 R]>>", stream("(text)"), std::string("<</Subtype /Widget /FT /Tx /Rect [0 0 9 9] /AP <</N 6 0 R>> ") + field + ">>", stream(look), "<</Ff 12288 /V (secret)>>"}))
                                     .pick({1});
        EXPECT_TRUE(has(page, "(text)") && !has(page, "secret")) << page;
    }
}

TEST(Pdf, OnlyThePresentLookOfAFieldComesAlong)
{
    const auto picked = [](const std::string& field) {
        return pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>", "<</Type /Page /Contents 4 0 R /Annots [5 0 R]>>", stream(""), "<</Subtype /Widget /Rect [0 0 9 9] /Parent 8 0 R " + field + ">>", stream("(look 1)"), stream("(look 2)"), "<</FT /Tx /V (value) /Opt [(choice)]>>", "<</Yes 6 0 R /Off 7 0 R>>"}))
            .pick({1});
    };
    const auto isOnly = [&](const std::string& field, const char* wanted) {
        const std::string page = picked(field);
        for (const char* each : {"(look 1)", "(look 2)", "(value)"})
            EXPECT_EQ(has(page, each), std::string(each) == wanted) << field << " " << each;
    };
    isOnly("/AP <</N <</Yes 6 0 R /Off 7 0 R>>>> /AS /Yes", "(look 1)");
    isOnly("/AP <</N 9 0 R>> /AS /Y#65s", "(look 1)");
    isOnly("/AP <</N 9 0 R>> /AS /Off", "(look 2)");
    isOnly("/AP <</N 9 0 R>>", "(look 2)");
    isOnly("/AP <</N 9 0 R>> /AS /Other", "");
    isOnly("/AP <</N 6 0 R /D 7 0 R>>", "(look 1)");
    isOnly("", "(value)");
    isOnly("/Ff 8192", ""); // a password; the field is not there at all
}

TEST(Pdf, FilesOfNotesStayAtHome)
{
    const std::string note = "/Rect [0 0 9 9] /AP <</N 7 0 R /D 8 0 R>> ";
    const std::string picked = pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>", "<</Type /Page /Contents 4 0 R /Annots [5 0 R <</Subtype /FileAttachment " + note + "/FS 6 0 R>> 9 0 R 10 0 R 11 0 R 12 0 R 13 0 R]>>", stream(""),
                                                   "<</Type /Annot /Subtype /FileAttachment /Contents (a plan) /Name /Paperclip " + note + "/FS 6 0 R /AF [6 0 R]>>", "<</Type /Filespec /F (secret.txt) /EF <</F 14 0 R>>>>", "<</Subtype /Form /AF [6 0 R] /Length 7>>\nstream\n(icon) \nendstream", stream("(secret look)"),
                                                   "<</Subtype /Sound " + note + "/Sound 14 0 R>>", "<</Subtype /RichMedia " + note + "/RichMediaContent <</Assets <</Names [(a) 6 0 R]>>>>>>", "<</Subtype /Text /F 2 /Contents (secret note)>>",
                                                   "<</Subtype /Popup /Parent 11 0 R /Open true>>", "<</Subtype /Widget /FT /Sig /V <</Contents (secret signature)>> " + note + ">>", stream("(secret file)")}))
                                   .pick({1});
    for (const char* wanted : {"/FileAttachment", "(a plan)", "/Paperclip", "(icon)", "/Sound", "/RichMedia", "/Widget"})
        EXPECT_TRUE(has(picked, wanted)) << wanted << "\n" << picked;
    EXPECT_FALSE(has(picked, "secret") || has(picked, "/Popup")) << picked;
}

TEST(Pdf, ContentsAreReadHoweverTheyArePacked)
{
    const auto isRight = [](const std::string& filter, const std::string& content) {
        const std::string picked = pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>", "<</Type /Page /Contents 4 0 R /Resources <</XObject <</A 5 0 R /B 6 0 R>>>>>>",
                                                       "<</Filter " + filter + " /Length " + std::to_string(content.size()) + ">>\nstream\n" + content + "\nendstream", stream("(shown)"), stream("(other)")}))
                                       .pick({1});
        return has(picked, "(shown)") && !has(picked, "(other)");
    };
    EXPECT_TRUE(isRight("/ASCIIHexDecode", "2F 41 20 44 6f>")); // "/A Do"
    EXPECT_TRUE(isRight("[/AHx /AHx]", "3246 3431 3230 3434 3646>"));
    EXPECT_TRUE(isRight("/ASCII85Decode", "00p^KDZ~>"));
    EXPECT_TRUE(isRight("/RunLengthDecode", std::string("\4/A Do\200", 7)));
    EXPECT_TRUE(isRight("[/ASCIIHexDecode /LZWDecode]", "800BC8220221BE02>")) << "codes of nine bits";
    // A long one, whose codes get longer, up to a full table that begins anew.
    std::string text;
    for (int i = 0; i < 9000; ++i)
        text += std::to_string(i * 7919 % 10007) + (i % 9 == 0 ? "\n" : " ");
    EXPECT_TRUE(isRight("/LZWDecode", packedByLzw(text + "/A Do")));
    // Nobody can draw it, and nothing of it is known.
    const std::string unknown = pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R]>>", "<</Type /Page /Contents 4 0 R /Resources <</XObject <</A 5 0 R>>>>>>", "<</Filter /Secret /Length 5>>\nstream\n/A Do\nendstream", stream("(other)")})).pick({1});
    EXPECT_FALSE(has(unknown, "(other)")) << unknown;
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
    const std::string books[] = {file(book()), file(shared())};
    std::mt19937 random(7);
    for (int i = 0; i < 3000; ++i)
    {
        std::string broken = books[i / 2 % 2];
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
    std::string signs;
    for (int i = 0; i < 1'000'000; ++i)
        signs += "/%";
    EXPECT_EQ(pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R] /Resources <<>>>>", "<</Type /Page /Contents 4 0 R>>", stream(signs)})).pages(), 1u);
    (void)pdf::Document(file({"<</Type /Catalog /Pages 2 0 R>>", "<</Kids [3 0 R] /Resources <<>>>>", "<</Type /Page /Contents 4 0 R>>", stream(signs)})).pick({1}); // not forever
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
