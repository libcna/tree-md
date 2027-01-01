#pragma once

#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "treemd/core/Process.hpp"

/// Runs blocks of code of notes with the compilers and interpreters of the computer.
namespace treemd::core::code
{
    /// How the code of one language is run. The commands are no lines of a shell: words are divided by spaces, and quotes
    /// keep a word with spaces together. `{source}` stands for the file with the code, `{program}` for the program that the
    /// compiler makes, `{directory}` for the directory of both.
    struct Runner
    {
        std::string language; ///< as languageOf() gives it
        std::string file;     ///< the name of the file for the code
        std::string compile;  ///< empty for a language that needs none
        std::string run;
        friend bool operator==(const Runner&, const Runner&) = default;
    };
    [[nodiscard]] const std::vector<Runner>& defaultRunners();
    /// The one for the word behind the ``` of a block, or null.
    [[nodiscard]] const Runner* runnerFor(const std::vector<Runner>& runners, std::string_view info);
    [[nodiscard]] std::string writeRunners(const std::vector<Runner>& runners);
    [[nodiscard]] std::vector<Runner> readRunners(const std::string& text);

    /// The words of a command. Throws std::runtime_error if a quote is not closed.
    [[nodiscard]] std::vector<std::string> words(std::string_view command);

    /// The block of code at a place of a markdown text, also when it is on the lines with ```.
    struct CodeBlock
    {
        std::string info, text;
    };
    [[nodiscard]] std::optional<CodeBlock> blockAt(std::string_view markdown, std::size_t offset);

    /// Makes plain UTF-8 of what a program writes to a terminal: no colours, no movements, no damaged letters.
    class PlainText
    {
    public:
        [[nodiscard]] std::string take(std::string_view output);

    private:
        std::string rest_; ///< the beginning of a letter or of a sequence whose end has not come yet
        bool returned_ = false;
    };

    /// One run, from compiling to the end. Nothing waits: read() is to be called again and again.
    class Run
    {
    public:
        enum class Phase
        {
            Compiling,
            Running,
            Ended
        };
        /// Throws std::runtime_error if it cannot begin.
        Run(const Runner& runner, const std::string& code);
        ~Run();
        Run(const Run&) = delete;
        Run& operator=(const Run&) = delete;

        /// What is new on the terminal.
        [[nodiscard]] std::string read();
        [[nodiscard]] Phase phase() const { return phase_; }
        /// How it stands, for the user.
        [[nodiscard]] std::string state() const;
        /// Whether it has done what it should.
        [[nodiscard]] bool succeeded() const { return phase_ == Phase::Ended && exitCode_ == 0; }
        void write(const std::string& text);
        void closeInput();
        void stop();

    private:
        [[nodiscard]] std::vector<std::string> command(const std::string& pattern) const;
        void begin(const std::string& pattern, Phase phase);

        Runner runner_;
        std::filesystem::path directory_;
        std::unique_ptr<Process> process_;
        Phase phase_ = Phase::Compiling;
        PlainText plain_;
        std::string own_; ///< text that does not come from the program
        std::chrono::steady_clock::time_point began_, over_;
        int exitCode_ = 0;
        bool stopped_ = false, compiled_ = true;
    };
}
