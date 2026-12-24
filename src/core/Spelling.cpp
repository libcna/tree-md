#include "core/Spelling.hpp"

#include <algorithm>
#include <fstream>

#include <hunspell.hxx>

#include "core/Platform.hpp"
#include "core/Util.hpp"

namespace treemd
{
    namespace
    {
        enum class Sign
        {
            Letter,
            Other,  ///< of a script that no dictionary here is for, or a digit
            Between ///< blanks, punctuation
        };

        Sign signAt(std::string_view text, std::size_t at)
        {
            const auto byte = [&](std::size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(i < text.size() ? text[i] : 0)); };
            const unsigned first = byte(at);
            if (first < 0x80)
                return (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z') ? Sign::Letter : first >= '0' && first <= '9' ? Sign::Other : Sign::Between;
            const unsigned code = first < 0xE0 ? (first & 0x1F) << 6 | (byte(at + 1) & 0x3F) : first < 0xF0 ? (first & 0x0F) << 12 | (byte(at + 1) & 0x3F) << 6 | (byte(at + 2) & 0x3F) : 0x10000;
            if ((code >= 0xC0 && code <= 0x52F && code != 0xD7 && code != 0xF7) || (code >= 0x1E00 && code <= 0x1FFF))
                return Sign::Letter;
            return code < 0xC0 || (code >= 0x2000 && code <= 0x2BFF) || (code >= 0x3000 && code <= 0x303F) ? Sign::Between : Sign::Other;
        }

        /// The text with blanks in place of what is not checked. Code becomes digits, so that what hangs on it is not checked
        /// either. All bytes keep their places.
        std::string withoutMarkup(std::string_view markdown)
        {
            std::string text(markdown);
            const auto blank = [&text](std::size_t from, std::size_t to, char with = ' ') {
                for (std::size_t i = from; i < std::min(to, text.size()); ++i)
                    if (text[i] != '\n')
                        text[i] = with;
            };
            std::string fence; // that of the block of code which is open
            bool indented = false, blankBefore = true, inList = false;
            for (std::size_t begin = 0; begin < text.size();)
            {
                const std::size_t end = std::min(text.find('\n', begin), text.size());
                const std::string_view line(text.data() + begin, end - begin);
                const std::size_t start = std::min(line.find_first_not_of(" \t>"), line.size());
                const std::string_view content = line.substr(start);
                const bool empty = content.empty();
                if (!fence.empty())
                {
                    if (startsWith(content, fence) && trim(content).find_first_not_of(fence[0]) == std::string::npos)
                        fence.clear();
                    blank(begin, end);
                }
                else if (startsWith(content, "```") || startsWith(content, "~~~"))
                {
                    fence = std::string(content.substr(0, std::min(content.find_first_not_of(content[0]), content.size())));
                    blank(begin, end);
                }
                else if (!empty && !inList && (startsWith(line, "    ") || startsWith(line, "\t")) && (blankBefore || indented))
                {
                    indented = true;
                    blank(begin, end);
                }
                else if (!empty)
                {
                    indented = false;
                    const bool item = content.size() > 1 && ((std::string_view("-*+").find(content[0]) != std::string_view::npos && content[1] == ' ') || (content[0] >= '0' && content[0] <= '9'));
                    inList = item || (inList && start > 0);
                }
                blankBefore = empty;
                begin = end + 1;
            }
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                if (text[i] == '\\')
                {
                    ++i;
                    continue;
                }
                if (text[i] == '`')
                {
                    std::size_t count = 1;
                    while (i + count < text.size() && text[i + count] == '`')
                        ++count;
                    // A run of the same length ends the code; without one the signs are only signs.
                    std::size_t close = i + count;
                    for (;;)
                    {
                        close = text.find('`', close);
                        if (close == std::string::npos)
                            break;
                        std::size_t length = 1;
                        while (close + length < text.size() && text[close + length] == '`')
                            ++length;
                        if (length == count)
                            break;
                        close += length;
                    }
                    if (close != std::string::npos)
                        blank(i, close + count, '0');
                    i = (close == std::string::npos ? i : close) + count - 1;
                    continue;
                }
                const auto until = [&](std::string_view sign) -> std::size_t {
                    const auto found = text.find(sign, i);
                    return found == std::string::npos || text.find('\n', i) < found ? 0 : found + sign.size();
                };
                std::size_t end = 0;
                if (text.compare(i, 4, "<!--") == 0)
                    end = std::min(text.find("-->", i), text.size());
                else if (text[i] == '<' && i + 1 < text.size() && (text[i + 1] == '/' || signAt(text, i + 1) == Sign::Letter))
                    end = until(">");
                else if (text.compare(i, 2, "[[") == 0)
                    end = until("]]");
                else if (text.compare(i, 2, "](") == 0)
                    end = until(")");
                else if (text.compare(i, 2, "{{") == 0)
                    end = until("}}");
                if (end > i)
                {
                    blank(i, end);
                    i = end - 1;
                }
            }
            return text;
        }

        /// The apostrophe of typographers as that of the dictionaries.
        std::string plain(const std::string& word)
        {
            std::string result = word;
            for (std::size_t at; (at = result.find("’")) != std::string::npos;)
                result.replace(at, 3, "'");
            return result;
        }

        std::string pathForHunspell(const std::filesystem::path& file)
        {
#if defined(_WIN32)
            // With this prefix Hunspell takes the path for UTF-8.
            return "\\\\?\\" + std::filesystem::absolute(file).make_preferred().string();
#else
            return file.string();
#endif
        }
    }

    std::vector<WordPlace> wordsToCheck(std::string_view markdown)
    {
        const std::string text = withoutMarkup(markdown);
        std::vector<WordPlace> result;
        const auto isBlank = [](char c) { return c == ' ' || c == '\n' || c == '\t' || c == '\r'; };
        for (std::size_t at = 0; at < text.size();)
        {
            if (isBlank(text[at]))
            {
                ++at;
                continue;
            }
            std::size_t end = at;
            while (end < text.size() && !isBlank(text[end]))
                ++end;
            // What stands between two blanks, looked at as a whole: "main.cpp" is no two words.
            bool isName = false;
            const std::string_view chunk(text.data() + at, end - at);
            for (const char* sign : {"::", "\\", "/", "@", "_", "=", "$", "#", "&"})
                isName = isName || chunk.find(sign) != std::string_view::npos;
            const std::size_t first = result.size();
            for (std::size_t i = at; i < end && !isName;)
            {
                const Sign sign = signAt(text, i);
                if (sign == Sign::Other)
                    isName = true;
                else if (sign == Sign::Between)
                {
                    if (text[i] == '.' && i > at && i + 1 < end && signAt(text, i + 1) == Sign::Letter && signAt(text, i - 1) == Sign::Letter)
                        isName = true;
                    i += static_cast<std::size_t>(utf8Length(text, i));
                }
                else
                {
                    std::size_t to = i;
                    int letters = 0;
                    while (to < end)
                    {
                        if (signAt(text, to) == Sign::Letter)
                        {
                            ++letters;
                            to += static_cast<std::size_t>(utf8Length(text, to));
                            continue;
                        }
                        const std::size_t length = text[to] == '\'' || text[to] == '-' ? 1 : text.compare(to, 3, "’") == 0 ? 3 : 0;
                        if (length == 0 || to + length >= end || signAt(text, to + length) != Sign::Letter)
                            break;
                        to += length;
                    }
                    const std::string word = text.substr(i, to - i), rest = word.substr(static_cast<std::size_t>(utf8Length(word, 0)));
                    // Capitals behind the first letter: an abbreviation, or a name of a program.
                    if (letters > 1 && (rest == foldCase(rest) || rest.find('-') != std::string::npos))
                        result.push_back({i, to - i});
                    i = to;
                }
            }
            if (isName)
                result.resize(first);
            at = end;
        }
        return result;
    }

    Spelling::Spelling(std::vector<std::filesystem::path> folders, std::filesystem::path ownWords) : folders_(std::move(folders)), ownWordsFile_(std::move(ownWords))
    {
        std::ifstream in(ownWordsFile_);
        for (std::string line; std::getline(in, line);)
            if (const std::string word = trim(line); !word.empty())
                ownWords_.insert(foldCase(word));
    }
    Spelling::~Spelling() = default;

    std::vector<std::filesystem::path> Spelling::defaultFolders()
    {
        const auto program = platform::programDirectory();
        std::vector<std::filesystem::path> folders{platform::configDirectory() / "dictionaries", program / "dictionaries", program / "../share/tree-md/dictionaries"};
#if !defined(_WIN32)
        folders.insert(folders.end(), {"/usr/share/hunspell", "/usr/share/myspell/dicts", "/usr/share/myspell"});
#endif
        return folders;
    }

    std::vector<std::string> Spelling::languages() const
    {
        std::set<std::string> found;
        for (const auto& folder : folders_)
        {
            std::error_code error;
            for (std::filesystem::directory_iterator at(folder, error), end; !error && at != end; at.increment(error))
            {
                const auto name = at->path().stem().string();
                std::error_code missing;
                if (at->path().extension() == ".dic" && !startsWith(name, "hyph_") && std::filesystem::exists(folder / (name + ".aff"), missing))
                    found.insert(name);
            }
        }
        return {found.begin(), found.end()};
    }

    std::filesystem::path Spelling::fileOf(const std::string& language) const
    {
        for (const auto& folder : folders_)
        {
            std::error_code error;
            if (std::filesystem::exists(folder / (language + ".dic"), error) && std::filesystem::exists(folder / (language + ".aff"), error))
                return folder / (language + ".dic");
        }
        return {};
    }

    void Spelling::use(const std::vector<std::string>& languages)
    {
        std::vector<std::string> wanted;
        for (const auto& language : languages)
            if (!fileOf(language).empty())
                wanted.push_back(language);
        if (wanted == used_)
            return;
        used_ = std::move(wanted);
        dictionaries_.clear();
        known_.clear();
        loaded_ = false;
    }

    void Spelling::load()
    {
        if (loaded_)
            return;
        loaded_ = true;
        for (const auto& language : used_)
        {
            auto file = fileOf(language);
            const std::string words = pathForHunspell(file);
            const std::string rules = pathForHunspell(file.replace_extension(".aff"));
            auto dictionary = std::make_unique<Hunspell>(rules.c_str(), words.c_str());
            // Words are given as UTF-8. Old dictionaries of other languages are in other encodings; every word of those
            // would be wrong.
            if (foldCase(dictionary->get_dict_encoding()) == "utf-8")
                dictionaries_.push_back(std::move(dictionary));
        }
    }

    bool Spelling::isRight(const std::string& word)
    {
        if (!isActive())
            return true;
        if (const auto known = known_.find(word); known != known_.end())
            return known->second;
        load();
        const auto isKnown = [this](const std::string& each) {
            return ownWords_.contains(foldCase(each)) || std::ranges::any_of(dictionaries_, [&](const auto& dictionary) { return dictionary->spell(each); });
        };
        const std::string wanted = plain(word);
        // With no dictionary that can be read nothing is told to be wrong.
        const bool right = dictionaries_.empty() || isKnown(wanted) || (wanted.find('-') != std::string::npos && std::ranges::all_of(split(wanted, '-'), isKnown));
        if (known_.size() > 100000)
            known_.clear();
        known_.emplace(word, right);
        return right;
    }

    std::vector<std::string> Spelling::suggestions(const std::string& word, std::size_t most)
    {
        load();
        std::vector<std::vector<std::string>> lists;
        for (const auto& dictionary : dictionaries_)
            lists.push_back(dictionary->suggest(plain(word)));
        // The best one of each language, then the second ones.
        std::vector<std::string> result;
        for (std::size_t i = 0; result.size() < most && std::ranges::any_of(lists, [i](const auto& list) { return i < list.size(); }); ++i)
            for (const auto& list : lists)
                if (i < list.size() && result.size() < most && std::ranges::find(result, list[i]) == result.end())
                    result.push_back(list[i]);
        return result;
    }

    void Spelling::learn(const std::string& word)
    {
        const std::string added = trim(plain(word));
        if (added.empty() || !ownWords_.insert(foldCase(added)).second)
            return;
        known_.clear();
        std::error_code error;
        std::filesystem::create_directories(ownWordsFile_.parent_path(), error);
        std::ofstream out(ownWordsFile_, std::ios::app);
        out << added << '\n';
        if (!out.flush())
            throw std::runtime_error("The word could not be written to " + ownWordsFile_.string() + ".");
    }
}
