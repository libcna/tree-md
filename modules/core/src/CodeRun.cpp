#include "treemd/core/CodeRun.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <utility>

#include "treemd/core/CodeColors.hpp"
#include "treemd/core/Markdown.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::code
{
    using namespace treemd::core::utils;
    
    const std::vector<Runner>& defaultRunners()
    {
        static const std::vector<Runner> runners = {
            {"c", "main.c", "clang -std=c17 -Wall -o {program} {source}", "{program}"},
            {"cpp", "main.cpp", "clang++ -std=c++23 -Wall -o {program} {source}", "{program}"},
            {"go", "main.go", "", "go run {source}"},
            {"java", "Main.java", "", "java {source}"},
            {"javascript", "main.js", "", "node {source}"},
            {"lua", "main.lua", "", "lua {source}"},
            {"perl", "main.pl", "", "perl {source}"},
            {"php", "main.php", "", "php {source}"},
#if defined(_WIN32)
            {"batch", "main.bat", "", "cmd /d /q /c {source}"},
            {"powershell", "main.ps1", "", "powershell -NoProfile -ExecutionPolicy Bypass -File {source}"},
            {"python", "main.py", "", "python -u {source}"},
#else
            {"python", "main.py", "", "python3 -u {source}"},
#endif
            {"ruby", "main.rb", "", "ruby {source}"},
            {"rust", "main.rs", "rustc -o {program} {source}", "{program}"},
            {"shell", "main.sh", "", "bash {source}"},
        };
        return runners;
    }

    const Runner* runnerFor(const std::vector<Runner>& runners, std::string_view info)
    {
        const std::string language = languageOf(info);
        const auto found = std::ranges::find(runners, language, &Runner::language);
        return language.empty() || found == runners.end() || trim(found->run).empty() ? nullptr : &*found;
    }

    std::string writeRunners(const std::vector<Runner>& runners)
    {
        std::vector<std::string> lines;
        for (const auto& each : runners)
            lines.push_back(join({each.language, each.file, each.compile, each.run}, "\t"));
        return join(lines, "\n");
    }

    std::vector<Runner> readRunners(const std::string& text)
    {
        std::vector<Runner> runners;
        for (const auto& line : split(text, '\n'))
            if (const auto parts = split(line, '\t'); parts.size() == 4 && !parts[0].empty())
                runners.push_back({parts[0], parts[1], parts[2], parts[3]});
        return runners;
    }

    std::vector<std::string> words(std::string_view command)
    {
        std::vector<std::string> result;
        std::string word;
        bool begun = false;
        char quote = 0;
        for (const char c : command)
        {
            if (quote != 0 ? c == quote : c == '"' || c == '\'')
            {
                quote = quote != 0 ? 0 : c;
                begun = true;
            }
            else if (quote == 0 && (c == ' ' || c == '\t' || c == '\n' || c == '\r'))
            {
                if (begun)
                    result.push_back(std::exchange(word, {}));
                begun = false;
            }
            else
            {
                word += c;
                begun = true;
            }
        }
        if (quote != 0)
            throw std::runtime_error("A quote is not closed in the command: " + std::string(command));
        if (begun)
            result.push_back(word);
        return result;
    }

    namespace
    {
        void collect(const md::Block& block, std::vector<const md::Block*>& into)
        {
            if (block.kind == md::BlockKind::CodeBlock && block.place.offset != md::SourcePlace::UNKNOWN)
                into.push_back(&block);
            for (const auto& child : block.children)
                collect(child, into);
        }
    }

    std::optional<CodeBlock> blockAt(std::string_view markdown, std::size_t offset)
    {
        const auto document = md::parse(std::string(markdown));
        std::vector<const md::Block*> blocks;
        collect(document, blocks);
        const auto line = [&](std::size_t at) { return std::count(markdown.begin(), markdown.begin() + static_cast<std::ptrdiff_t>(std::min(at, markdown.size())), '\n'); };
        const auto wanted = line(offset);
        for (const md::Block* block : blocks)
        {
            // The place is that of the first letter, which may have empty lines before it.
            const auto letter = block->text.find_first_not_of(" \t\n");
            const auto first = line(block->place.offset) - std::count(block->text.begin(), block->text.begin() + static_cast<std::ptrdiff_t>(letter == std::string::npos ? 0 : letter), '\n');
            const auto lines = std::count(block->text.begin(), block->text.end(), '\n') + (block->text.empty() || block->text.back() == '\n' ? 0 : 1);
            if (wanted >= first - 1 && wanted <= first + lines)
                return CodeBlock{block->info, block->text};
        }
        return std::nullopt;
    }

    std::string PlainText::take(std::string_view output)
    {
        std::string text = std::exchange(rest_, {});
        text += output;
        std::string plain;
        for (std::size_t i = 0; i < text.size();)
        {
            const auto c = static_cast<unsigned char>(text[i]);
            // A return that no new line follows begins the line again; here it becomes a line of its own.
            if (std::exchange(returned_, false) && c != '\n' && c != '\r')
                plain += '\n';
            if (c == '\r')
            {
                returned_ = true;
                ++i;
            }
            else if (c == 0x1B)
            {
                std::size_t end = i + 1;
                bool whole = false;
                if (end < text.size() && text[end] == '[')
                {
                    for (++end; end < text.size() && !whole; ++end)
                        whole = text[end] >= 0x40 && text[end] <= 0x7E;
                }
                else if (end < text.size() && text[end] == ']')
                {
                    for (++end; end < text.size() && !whole; ++end)
                        whole = text[end] == 7 || (text[end] == '\\' && text[end - 1] == 0x1B);
                }
                else if (end < text.size())
                {
                    while (end < text.size() && text[end] >= 0x20 && text[end] <= 0x2F)
                        ++end;
                    whole = end < text.size();
                    ++end;
                }
                if (!whole && text.size() - i < 4096)
                {
                    rest_ = text.substr(i);
                    break;
                }
                i = whole ? end : i + 1;
            }
            else if (c < 0x80)
            {
                if (c == '\n' || c == '\t' || (c >= 0x20 && c != 0x7F))
                    plain += static_cast<char>(c);
                ++i;
            }
            else
            {
                const std::size_t length = c >= 0xC2 && c <= 0xDF ? 2 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
                std::size_t good = length == 0 ? 0 : 1;
                while (good > 0 && good < length && i + good < text.size())
                {
                    const auto next = static_cast<unsigned char>(text[i + good]);
                    const bool fits = (next & 0xC0) == 0x80 && (good != 1 || !((c == 0xE0 && next < 0xA0) || (c == 0xED && next > 0x9F) || (c == 0xF0 && next < 0x90) || (c == 0xF4 && next > 0x8F)));
                    if (!fits)
                        break;
                    ++good;
                }
                if (length != 0 && good < length && i + good == text.size())
                {
                    rest_ = text.substr(i);
                    break;
                }
                if (length != 0 && good == length)
                    plain += text.substr(i, length);
                else
                    plain += "\xEF\xBF\xBD";
                i += std::max<std::size_t>(1, good);
            }
        }
        return plain;
    }

    Run::Run(const Runner& runner, const std::string& code) : runner_(runner)
    {
        const std::filesystem::path name = std::filesystem::path(runner.file.empty() ? "main" : runner.file).filename();
        if (name.empty() || name == "." || name == "..")
            throw std::runtime_error("The name of the file for the code is no name: " + runner.file);
        runner_.file = name.string();
        directory_ = std::filesystem::temp_directory_path() / ("tree-md-run-" + newUuid());
        std::filesystem::create_directory(directory_);
        try
        {
            // The code may come from an encrypted note.
            std::filesystem::permissions(directory_, std::filesystem::perms::owner_all);
            std::ofstream file(directory_ / name, std::ios::binary);
            file << code;
            if (!code.empty() && code.back() != '\n')
                file << '\n';
            file.close();
            if (!file)
                throw std::runtime_error("The file for the code cannot be written.");
            if (trim(runner.compile).empty())
                begin(runner.run, Phase::Running);
            else
                begin(runner.compile, Phase::Compiling);
        }
        catch (...)
        {
            std::error_code error;
            std::filesystem::remove_all(directory_, error);
            throw;
        }
    }

    Run::~Run()
    {
        process_.reset();
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    std::vector<std::string> Run::command(const std::string& pattern) const
    {
        auto list = words(pattern);
#if defined(_WIN32)
        const std::string program = (directory_ / "program.exe").string();
#else
        const std::string program = (directory_ / "program").string();
#endif
        for (auto& word : list)
            for (const auto& [mark, value] : {std::pair<std::string, std::string>{"{source}", runner_.file}, {"{program}", program}, {"{directory}", directory_.string()}})
                for (std::size_t at = 0; (at = word.find(mark, at)) != std::string::npos; at += value.size())
                    word.replace(at, mark.size(), value);
        return list;
    }

    void Run::begin(const std::string& pattern, Phase phase)
    {
        process_ = std::make_unique<Process>(command(pattern), directory_);
        phase_ = phase;
        began_ = std::chrono::steady_clock::now();
    }

    std::string Run::read()
    {
        if (!process_)
            return std::exchange(own_, {});
        // Asked first: what comes between both is read the next time.
        const auto code = process_->exitCode();
        std::string text = std::exchange(own_, {}) + plain_.take(process_->read());
        if (!code)
            return text;
        exitCode_ = *code;
        over_ = std::chrono::steady_clock::now();
        process_.reset();
        if (phase_ == Phase::Compiling && *code == 0 && !stopped_)
        {
            try
            {
                begin(runner_.run, Phase::Running);
                return text;
            }
            catch (const std::exception& error)
            {
                text += std::string(error.what()) + "\n";
                exitCode_ = 127;
            }
        }
        compiled_ = phase_ != Phase::Compiling;
        phase_ = Phase::Ended;
        return text;
    }

    std::string Run::state() const
    {
        if (phase_ != Phase::Ended)
            return phase_ == Phase::Compiling ? "Compiling…" : "Running…";
        if (stopped_)
            return "Stopped";
        if (!compiled_)
            return "Not compiled";
        char time[32];
        std::snprintf(time, sizeof time, " after %.1f s", std::chrono::duration<double>(over_ - began_).count());
#if !defined(_WIN32)
        if (exitCode_ < 0)
            return "Ended by the signal " + std::to_string(-exitCode_) + (exitCode_ == -11 ? " (a wrong access to memory)" : exitCode_ == -6 ? " (abort)" : exitCode_ == -8 ? " (a wrong calculation)" : "") + time;
#endif
        return (exitCode_ == 0 ? "Ended" : "Ended with " + std::to_string(exitCode_)) + time;
    }

    void Run::write(const std::string& text)
    {
        if (!process_ || phase_ != Phase::Running)
            return;
        if (!Process::echoes())
            own_ += text;
        process_->write(text);
    }
    void Run::closeInput()
    {
        if (process_ && phase_ == Phase::Running)
            process_->closeInput();
    }
    void Run::stop()
    {
        if (!process_)
            return;
        stopped_ = true;
        process_->stop();
    }
}
