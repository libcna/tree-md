#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace treemd::core
{
    /// A program that is running, whose output is read and whose input is written while it runs. None of the functions
    /// waits for it. On Linux it has a terminal, so it writes a question before it waits for the answer; on Windows it has
    /// pipes.
    class Process
    {
    public:
        /// For a program that speaks with this one and not with a person.
        struct Quiet
        {
            std::filesystem::path errors;      ///< the file that gets what it writes as errors
            std::vector<std::string> without;  ///< names of variables of the environment that it does not get
            std::vector<std::pair<std::string, std::string>> with; ///< variables that it gets
        };
        /// The same with pipes on every system: nothing is echoed, and errors are not mixed into the output.
        Process(const std::vector<std::string>& arguments, const std::filesystem::path& directory, const Quiet& quiet) : Process(arguments, directory, &quiet) {}
        /// Throws std::runtime_error if the program cannot be started. The first of @p arguments is the program: a path, or
        /// a name that is looked for as the system does it.
        Process(const std::vector<std::string>& arguments, const std::filesystem::path& directory) : Process(arguments, directory, nullptr) {}
        /// Ends the program and all that it has started.
        ~Process();
        Process(const Process&) = delete;
        Process& operator=(const Process&) = delete;

        /// What it has written since the last call, errors and the rest together. A program that writes faster than it is
        /// read has to wait.
        [[nodiscard]] std::string read();
        void write(const std::string& text);
        /// The end of the input, as Ctrl+D does it.
        void closeInput();
        void stop();
        /// The number the program has ended with; that of the signal below zero. Nothing while it runs or while there is
        /// something to read.
        [[nodiscard]] std::optional<int> exitCode() const;
        /// Whether the output has the input, too, as on a terminal; never if it is quiet.
        [[nodiscard]] static bool echoes();

    private:
        Process(const std::vector<std::string>& arguments, const std::filesystem::path& directory, const Quiet* quiet);
        struct State;
        std::unique_ptr<State> state_;
    };
}
