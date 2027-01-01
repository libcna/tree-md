#include <gtest/gtest.h>

#include "treemd/core/CodeColors.hpp"

using namespace treemd::core;

namespace
{
    /// "k:int t:x" for the pieces that are not plain.
    std::string marked(const std::string& text, const std::string& info)
    {
        const char* letters = " ktsncdN+-";
        std::string result;
        std::size_t at = 0;
        for (const auto& piece : code::colour(text, code::languageOf(info)))
        {
            EXPECT_EQ(piece.begin, at) << "the pieces follow each other";
            EXPECT_LT(piece.begin, piece.end);
            at = piece.end;
            if (piece.kind != code::Kind::Plain)
                result += std::string(result.empty() ? "" : " ") + letters[static_cast<int>(piece.kind)] + ":" + text.substr(piece.begin, piece.end - piece.begin);
        }
        EXPECT_EQ(at, text.size());
        return result;
    }
}

TEST(CodeColors, LanguagesHaveManyNames)
{
    EXPECT_EQ(code::languageOf("C++"), "cpp");
    EXPECT_EQ(code::languageOf(" cpp title=\"x\""), "cpp");
    EXPECT_EQ(code::languageOf("{.py}"), "python");
    EXPECT_EQ(code::languageOf("bash"), "shell");
    EXPECT_EQ(code::languageOf("Brainfuck"), "brainfuck");
    EXPECT_EQ(code::languageOf(""), "");
    EXPECT_FALSE(code::isKnown("brainfuck"));
    EXPECT_EQ(marked("int x;", "brainfuck"), "");
    EXPECT_EQ(marked("", "cpp"), "");
}

TEST(CodeColors, PartsOfProgramsAreToldApart)
{
    EXPECT_EQ(marked("#include <vector> // x\nint main() { return 0x1F; }", "cpp"), "d:#include s:<vector> c:// x t:int k:return n:0x1F");
    EXPECT_EQ(marked("auto s = R\"a(\" // )\")a\"; char c = '\\''; /* open", "cpp"), "k:auto s:R\"a(\" // )\")a\" t:char s:'\\'' c:/* open");
    EXPECT_EQ(marked("n = 1'000'000 + 1.5e-3f;", "cpp"), "n:1'000'000 n:1.5e-3f");
    EXPECT_EQ(marked("\"not closed\nint", "cpp"), "s:\"not closed t:int");
    EXPECT_EQ(marked("@app.get\ndef f(x): # hi\n  '''a\nb'''\n  return None", "py"), "d:@app.get k:def c:# hi s:'''a\nb''' k:return t:None");
    EXPECT_EQ(marked("select Count(*) FROM t -- all\nWHERE a = 'it''s'", "sql"), "k:select t:Count k:FROM c:-- all k:WHERE s:'it''s'");
    EXPECT_EQ(marked("for f in \"$x\"; do echo ${y} $# a#b; done # end", "sh"), "k:for k:in s:\"$x\" k:do t:echo d:${y} d:$# k:done c:# end");
    EXPECT_EQ(marked("fn f<'a>(x: &'a str) { 'x' }", "rust"), "k:fn d:'a d:'a t:str s:'x'");
    EXPECT_EQ(marked("{\"a\": [1, true, \"b\"]}", "json"), "N:\"a\" n:1 t:true s:\"b\"");
    EXPECT_EQ(marked("name: yes # x\nlist-of: 'a'", "yaml"), "N:name t:yes c:# x N:list-of s:'a'");
    EXPECT_EQ(marked("<a href=\"x\">T &amp; <br/></a><!-- c -->", "html"), "k:<a N:href s:\"x\" k:> d:&amp; k:<br/></a> c:<!-- c -->");
    EXPECT_EQ(marked("@@ 1\n+new\n-old\n same", "diff"), "d:@@ 1 +:+new -:-old");
}

TEST(CodeColors, AnythingCanBeGiven)
{
    // Every beginning of a text is one that is being typed.
    const std::string text = "#include \"a\nR\"( \\ '\\ /* */ ${ $ @ 0x 1e+ <!-- <a b='c' \"\"\" ''' {- =begin ř $";
    for (const char* language : {"c", "cpp", "java", "csharp", "javascript", "go", "rust", "php", "python", "ruby", "lua", "shell", "powershell", "sql", "css", "json", "yaml", "ini", "cmake", "haskell", "pascal", "html", "diff", "assembly"})
    {
        ASSERT_TRUE(code::isKnown(language)) << language;
        for (std::size_t length = 0; length <= text.size(); ++length)
            (void)marked(text.substr(0, length), language);
    }
}
