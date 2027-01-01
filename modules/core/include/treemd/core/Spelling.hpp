#pragma once

#include <filesystem>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class Hunspell;

namespace treemd::core
{
    /// The text with blanks in place of its markup: code, links in brackets, addresses, tags of HTML. Code inside of a line becomes
    /// digits, so that what hangs on it is no word either. All bytes keep their places.
    [[nodiscard]] std::string withoutMarkup(std::string_view markdown);

    struct WordPlace
    {
        std::size_t at = 0, length = 0;
        friend bool operator==(const WordPlace&, const WordPlace&) = default;
    };
    /// The words of a markdown text that are worth checking: not code, addresses, targets of links and tags of HTML, and
    /// nothing that looks like a name of a program or a file ("std::move", "main.cpp", "camelCase", "x86", "HTML").
    [[nodiscard]] std::vector<WordPlace> wordsToCheck(std::string_view markdown);

    /// Tells which words are spelled right, with the dictionaries of Hunspell. A word is right if it is in one of the
    /// languages that are used, so that a text may mix them. Nothing leaves the computer.
    class Spelling
    {
    public:
        /// @p folders are searched for dictionaries, the first one that has a language gives it. @p ownWords is the file
        /// with the words that the user has added, one in a line; it is made with the first one.
        Spelling(std::vector<std::filesystem::path> folders, std::filesystem::path ownWords);
        ~Spelling();
        Spelling(const Spelling&) = delete;
        Spelling& operator=(const Spelling&) = delete;

        /// The folder that comes with the program, that of the user and those of the system.
        [[nodiscard]] static std::vector<std::filesystem::path> defaultFolders();
        /// The languages that there are dictionaries for, such as "cs_CZ".
        [[nodiscard]] std::vector<std::string> languages() const;
        /// The dictionaries are read when the first word is asked for. Languages that are not there are left out.
        void use(const std::vector<std::string>& languages);
        /// False if no language is used: every word is right then.
        [[nodiscard]] bool isActive() const { return !used_.empty(); }

        [[nodiscard]] bool isRight(const std::string& word);
        /// The best ones first, at most @p most.
        [[nodiscard]] std::vector<std::string> suggestions(const std::string& word, std::size_t most = 6);
        /// Adds a word to those of the user, in any case of its letters.
        void learn(const std::string& word);

    private:
        [[nodiscard]] std::filesystem::path fileOf(const std::string& language) const;
        void load();
        std::vector<std::filesystem::path> folders_;
        std::filesystem::path ownWordsFile_;
        std::set<std::string> ownWords_; ///< in lower case
        std::vector<std::string> used_;
        bool loaded_ = false;
        std::vector<std::unique_ptr<Hunspell>> dictionaries_;
        std::unordered_map<std::string, bool> known_; ///< the answers that were given
    };
}
