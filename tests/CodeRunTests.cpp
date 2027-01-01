#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <thread>

#include "RemovedDirectory.hpp"
#include "treemd/core/CodeRun.hpp"
#include "treemd/core/Settings.hpp"
#include "treemd/core/utils/Utils.hpp"

using namespace treemd::core;
using namespace treemd::core::utils;

namespace
{
    /// Reads until the run has ended or the text has come.
    std::string readUntil(code::Run& run, const std::string& wanted = {})
    {
        std::string text;
        for (const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(20); std::chrono::steady_clock::now() < end;)
        {
            text += run.read();
            if (run.phase() == code::Run::Phase::Ended || (!wanted.empty() && text.find(wanted) != std::string::npos))
                return text;
            std::this_thread::sleep_for(std::chrono::milliseconds(3));
        }
        ADD_FAILURE() << "it takes too long; until now: " << text;
        return text;
    }

    /// A place for temporary files that no other program uses, such as another part of the tests that runs at the same time.
    class OwnTemporaryFiles
    {
    public:
        OwnTemporaryFiles()
        {
            std::filesystem::create_directory(root_);
            set(root_.string());
        }
        ~OwnTemporaryFiles() { set(before_); }
        OwnTemporaryFiles(const OwnTemporaryFiles&) = delete;
        OwnTemporaryFiles& operator=(const OwnTemporaryFiles&) = delete;
        [[nodiscard]] auto count() const { return std::distance(std::filesystem::directory_iterator(root_), std::filesystem::directory_iterator()); }

    private:
#if defined(_WIN32)
        static constexpr const char* NAME = "TMP";
        static void set(const std::string& value) { _putenv_s(NAME, value.c_str()); }
#else
        static constexpr const char* NAME = "TMPDIR";
        static void set(const std::string& value) { value.empty() ? unsetenv(NAME) : setenv(NAME, value.c_str(), 1); }
#endif
        std::string before_ = std::getenv(NAME) ? std::getenv(NAME) : "";
        RemovedDirectory root_{std::filesystem::temp_directory_path() / ("treemd-run-tests-" + newUuid())};
    };

#if defined(_WIN32)
    const code::Runner SCRIPT{"batch", "main.bat", "", "cmd /d /q /c {source}"};
    const std::string ASK = "@echo off\nset /p name=Name?\necho Hello %name%.\nexit /b 3\n", FOREVER = "@echo off\necho begun\n:again\ngoto again\n";
#else
    const code::Runner SCRIPT{"shell", "main.sh", "", "sh {source}"};
    const std::string ASK = "printf 'Name? '; read name; echo \"Hello $name.\"; exit 3", FOREVER = "echo begun; sleep 1000 & while true; do :; done";
#endif
}

TEST(CodeRun, CommandsAreDividedIntoWords)
{
    using Words = std::vector<std::string>;
    EXPECT_EQ(code::words("  a  -b \t c "), (Words{"a", "-b", "c"}));
    EXPECT_EQ(code::words(R"("C:\Program Files\x.exe" -D'a b'c "")"), (Words{R"(C:\Program Files\x.exe)", "-Da bc", ""}));
    EXPECT_TRUE(code::words("").empty());
    EXPECT_THROW((void)code::words("a 'b"), std::runtime_error);
}

TEST(CodeRun, TheRunnerIsFoundByTheNameOfTheLanguage)
{
    const auto& runners = code::defaultRunners();
    EXPECT_NE(code::runnerFor(runners, "cpp")->compile.find("clang++"), std::string::npos);
    EXPECT_EQ(code::runnerFor(runners, "C++ {numbers}"), code::runnerFor(runners, "cpp"));
    EXPECT_EQ(code::runnerFor(runners, "bash")->language, "shell");
    EXPECT_EQ(code::runnerFor(runners, ""), nullptr);
    EXPECT_EQ(code::runnerFor(runners, "yaml"), nullptr);
    EXPECT_EQ(code::readRunners(code::writeRunners(runners)), runners);
}

TEST(CodeRun, TheBlockAtTheCaret)
{
    const std::string text = "Text\n\n```cpp\n\nint a;\n```\nbetween\n\n- item\n\n  ```sh\n  ls\n  ```\n";
    EXPECT_FALSE(code::blockAt(text, 0));
    for (const char* place : {"```cpp", "\nint a", "int a", "a;", "```\nbetween"})
        ASSERT_TRUE(code::blockAt(text, text.find(place))) << place;
    EXPECT_EQ(code::blockAt(text, text.find("int"))->info, "cpp");
    EXPECT_EQ(code::blockAt(text, text.find("int"))->text, "\nint a;");
    EXPECT_FALSE(code::blockAt(text, text.find("between")));
    EXPECT_EQ(code::blockAt(text, text.find("ls"))->text, "ls");
    EXPECT_FALSE(code::blockAt("", 0));
}

TEST(CodeRun, OutputBecomesPlainText)
{
    code::PlainText plain;
    EXPECT_EQ(plain.take("\x1b[31mred\x1b[0m \x1b]0;title\x07ok\x1b(B\x07\n"), "red ok\n");
    EXPECT_EQ(plain.take("a\r\nb\r"), "a\nb");
    EXPECT_EQ(plain.take("c"), "\nc");
    // Letters and sequences that come in two parts.
    EXPECT_EQ(plain.take("\xC5"), "");
    EXPECT_EQ(plain.take("\xBE\x1b[3"), "\xC5\xBE");
    EXPECT_EQ(plain.take("1mx"), "x");
    EXPECT_EQ(plain.take("\xFF" "a\xC0\x80" "b\xED\xA0\x80"), "\xEF\xBF\xBD" "a\xEF\xBF\xBD\xEF\xBF\xBD" "b\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD");
}

TEST(CodeRun, AProgramAsksAndGetsAnAnswer)
{
    const OwnTemporaryFiles files;
    {
        code::Run run(SCRIPT, ASK);
        EXPECT_EQ(files.count(), 1) << "the code is there";
        EXPECT_NE(readUntil(run, "Name?").find("Name?"), std::string::npos) << "the question comes before the answer";
        EXPECT_EQ(run.phase(), code::Run::Phase::Running);
        run.write("Žofie\n");
        const std::string text = readUntil(run);
        EXPECT_NE(text.find("Hello Žofie."), std::string::npos) << text;
        EXPECT_FALSE(run.succeeded());
        EXPECT_EQ(run.state().rfind("Ended with 3 after ", 0), 0u) << run.state();
    }
    EXPECT_EQ(files.count(), 0) << "and nothing is left of it";
}

TEST(CodeRun, StoppingEndsAllOfIt)
{
    code::Run run(SCRIPT, FOREVER);
    (void)readUntil(run, "begun");
    run.stop();
    (void)readUntil(run);
    EXPECT_EQ(run.state(), "Stopped");
    // Leaving a run that still goes on ends it too, without waiting long.
    const auto begin = std::chrono::steady_clock::now();
    {
        code::Run other(SCRIPT, FOREVER);
        (void)readUntil(other, "begun");
    }
    EXPECT_LT(std::chrono::steady_clock::now() - begin, std::chrono::seconds(5));
}

TEST(CodeRun, AMissingProgramIsNamed)
{
    try
    {
        code::Run run({"x", "main.x", "", "no-such-program-here {source}"}, "x");
        FAIL();
    }
    catch (const std::runtime_error& error)
    {
        EXPECT_STREQ(error.what(), "The program 'no-such-program-here' was not found.");
    }
    EXPECT_THROW(code::Run({"x", "..", "", "sh"}, "x"), std::runtime_error);
}

#if !defined(_WIN32)
TEST(CodeRun, TheCompilerComesFirst)
{
    const code::Runner made{"x", "main.sh", "sh -c \"echo compiled; cp {source} {program}; chmod +x {program}\"", "{program}"};
    code::Run run(made, "#!/bin/sh\ncat; echo end");
    EXPECT_EQ(run.phase(), code::Run::Phase::Compiling);
    run.write("ignored\n");
    std::string text = readUntil(run, "compiled");
    while (run.phase() == code::Run::Phase::Compiling)
        text += run.read();
    run.write("one\n");
    text += readUntil(run, "one\none\n"); // typed, and written by cat
    run.closeInput();
    text += readUntil(run);
    EXPECT_EQ(text, "compiled\none\none\nend\n");
    EXPECT_TRUE(run.succeeded());

    code::Run wrong({"x", "main.sh", "sh -c 'echo wrong; exit 1'", "{program}"}, "");
    EXPECT_EQ(readUntil(wrong), "wrong\n");
    EXPECT_EQ(wrong.state(), "Not compiled");
}

TEST(CodeRun, MuchOutputComesWholeAndACrashIsTold)
{
    code::Run run(SCRIPT, "seq 1 300000; kill -SEGV $$");
    const std::string text = readUntil(run);
    EXPECT_EQ(std::count(text.begin(), text.end(), '\n'), 300000);
    EXPECT_TRUE(text.ends_with("\n300000\n"));
    EXPECT_NE(run.state().find("signal 11"), std::string::npos) << run.state();
}

TEST(CodeRun, CppWithTheDefaultCompiler)
{
    if (std::system("command -v clang++ > /dev/null") != 0)
        GTEST_SKIP() << "no clang++ here";
    code::Run run(*code::runnerFor(code::defaultRunners(), "cpp"), "#include <iostream>\n#include <print>\nint main() { int a, b; std::cout << \"Two numbers: \"; std::cin >> a >> b; std::cout << a + b << \"\\n\"; }");
    EXPECT_NE(readUntil(run, "numbers: ").find("Two numbers: "), std::string::npos);
    run.write("40 2\n");
    EXPECT_NE(readUntil(run).find("42\n"), std::string::npos);
    EXPECT_TRUE(run.succeeded());
}
#endif
