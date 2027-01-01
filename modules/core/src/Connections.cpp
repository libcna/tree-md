#include "treemd/core/Connections.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include "treemd/core/Spelling.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/WikiLink.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;

    namespace
    {
        constexpr char MARKUP = '\x01'; ///< in place of what is no plain text
        constexpr char SIGN = '\x02';   ///< in place of a sign that ASCII does not have

        bool isWordByte(char c) { return static_cast<unsigned char>(c) >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
        bool isInside(std::string_view text, std::size_t at) { return at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80; }

        /// A text as it is compared, and where each byte of that comes from.
        struct Folded
        {
            std::string key;
            std::vector<std::size_t> at; ///< one more than the key has bytes
        };

        /// One blank for several, and for a hyphen inside of a word; signs of typography as those of a keyboard.
        Folded fold(std::string_view text)
        {
            Folded result;
            result.key.reserve(text.size());
            result.at.reserve(text.size() + 1);
            const auto add = [&result](std::string_view key, std::size_t from) {
                result.key += key;
                result.at.insert(result.at.end(), key.size(), from);
            };
            for (std::size_t i = 0; i < text.size();)
            {
                const auto length = static_cast<std::size_t>(std::max(1, utf8Length(text, i)));
                const std::string_view letter = text.substr(i, length);
                const std::size_t next = i + length;
                const bool betweenWords = !result.key.empty() && isWordByte(result.key.back()) && next < text.size() && isWordByte(text[next]);
                if (letter == " " || letter == "\t" || letter == "\u00A0" || (letter == "-" && betweenWords))
                {
                    if (result.key.empty() || result.key.back() != ' ')
                        add(" ", i);
                }
                else if (length == 1)
                    add(std::string(1, letter[0] >= 'A' && letter[0] <= 'Z' ? static_cast<char>(letter[0] - 'A' + 'a') : letter[0]), i);
                else if (letter == "’")
                    add("'", i);
                else if (letter < "\u00C0" || (letter >= "\u2000" && letter < "\u2C00") || (letter >= "\u3000" && letter < "\u3040") || length > 3)
                    add(std::string(1, SIGN), i);
                else
                    add(searchKey(letter), i);
                i = next;
            }
            result.at.push_back(text.size());
            return result;
        }

        std::string nameKey(const std::string& name) { return trim(fold(name).key); }

        struct Word
        {
            std::size_t begin = 0, end = 0;
        };
        std::vector<Word> wordsOf(const std::string& key)
        {
            std::vector<Word> words;
            for (std::size_t i = 0; i < key.size();)
            {
                std::size_t end = i;
                while (end < key.size() && isWordByte(key[end]))
                    ++end;
                if (end > i)
                    words.push_back({i, end});
                i = std::max(end, i + 1);
            }
            return words;
        }

        /// In how many notes a word is. The index of the search knows it.
        class Frequency
        {
        public:
            explicit Frequency(Store& store) : store_(store)
            {
                store.database().execute("CREATE VIRTUAL TABLE IF NOT EXISTS temp.note_word USING fts5vocab(main, note_fts, row)");
                auto row = store.database().query("SELECT count(*) FROM note");
                notes_ = row.step() ? row.number(0) : 0;
            }
            [[nodiscard]] int of(const std::string& word)
            {
                const auto [known, isNew] = known_.try_emplace(word, 0);
                if (isNew)
                    if (auto row = store_.database().query("SELECT doc FROM temp.note_word WHERE term = ?", word); row.step())
                        known->second = row.number(0);
                return known->second;
            }
            [[nodiscard]] int notes() const { return notes_; }

        private:
            Store& store_;
            int notes_ = 0;
            std::unordered_map<std::string, int> known_;
        };

        /// The names of the notes of a tree, for finding them in texts.
        class Names
        {
        public:
            Names(Store& store, Id treeId) : frequency_(store)
            {
                auto rows = store.database().query("SELECT id, title FROM note WHERE tree_id = ?1 AND deleted_at IS NULL "
                                                   "UNION ALL SELECT n.id, a.name FROM note_alias a JOIN note n ON n.id = a.note_id WHERE n.tree_id = ?1 AND n.deleted_at IS NULL",
                                                   treeId);
                while (rows.step())
                    add(rows.integer(0), rows.text(1));
                for (auto& [word, names] : byWord_)
                    std::ranges::stable_sort(names, std::ranges::greater(), [](const Name& name) { return name.key.size(); });
            }

            struct Place
            {
                std::set<Id> notes; ///< that are called so
                std::size_t begin = 0, end = 0;
            };
            /// The places in a text, from its beginning to its end. The longest name counts where several fit.
            [[nodiscard]] std::vector<Place> placesIn(const std::string& markdown)
            {
                const Folded text = fold(plainOf(markdown));
                std::vector<Place> places;
                std::size_t behind = 0;
                for (const Word& word : wordsOf(text.key))
                {
                    const auto names = byWord_.find(text.key.substr(word.begin, word.end - word.begin));
                    if (names == byWord_.end())
                        continue;
                    Place place;
                    std::size_t length = 0;
                    for (const Name& name : names->second)
                    {
                        if (length > 0 && name.key.size() < length)
                            break;
                        if (word.begin < behind + name.wordAt)
                            continue;
                        const std::size_t begin = word.begin - name.wordAt, end = begin + name.key.size();
                        if (text.key.compare(begin, name.key.size(), name.key) != 0 || !isWhole(text.key, begin, end) || isCommon(name))
                            continue;
                        const std::string phrase = markdown.substr(text.at[begin], text.at[end] - text.at[begin]);
                        if (!name.exact.empty() && name.exact != phrase)
                            continue;
                        length = name.key.size();
                        place.begin = text.at[begin];
                        place.end = text.at[end];
                        place.notes.insert(name.note);
                        behind = std::max(behind, end);
                    }
                    if (length > 0)
                        places.push_back(std::move(place));
                }
                keepLinkable(places, markdown);
                return places;
            }

            /// Whether it is a word of so many notes that hardly any of them means the note that is called so.
            [[nodiscard]] bool isTooCommon(const std::string& name)
            {
                const auto made = nameOf(0, name);
                return made && isCommon(*made);
            }
            [[nodiscard]] static bool isLookedFor(const std::string& name) { return nameOf(0, name).has_value(); }

        private:
            struct Name
            {
                Id note = 0;
                std::string key;
                std::string exact;      ///< how it has to be written; empty if case does not count
                std::size_t wordAt = 0; ///< where its first word begins, by which it is found
                std::size_t wordEnd = 0;
                [[nodiscard]] bool isOneWord() const { return wordAt == 0 && wordEnd == key.size(); }
            };

            [[nodiscard]] static std::optional<Name> nameOf(Id note, const std::string& text)
            {
                Name name{note, nameKey(text), {}, 0, 0};
                const auto words = wordsOf(name.key);
                if (words.empty() || name.key.find_first_not_of("0123456789") == std::string::npos)
                    return std::nullopt;
                name.wordAt = words.front().begin;
                name.wordEnd = words.front().end;
                const std::string written = trim(text), rest = written.substr(static_cast<std::size_t>(utf8Length(written, 0)));
                if (name.isOneWord() && rest != foldCase(rest))
                    name.exact = written;
                const auto letters = countCharacters(name.key) - static_cast<int>(std::ranges::count(name.key, ' '));
                return letters >= (name.exact.empty() ? 3 : 2) ? std::optional(std::move(name)) : std::nullopt;
            }
            void add(Id note, const std::string& text)
            {
                if (auto name = nameOf(note, text))
                {
                    const std::string word = name->key.substr(name->wordAt, name->wordEnd - name->wordAt);
                    byWord_[word].push_back(std::move(*name));
                }
            }
            [[nodiscard]] bool isCommon(const Name& name)
            {
                constexpr int FEW = 20; // so many can be looked through, also if the vault is small
                return name.isOneWord() && name.exact.empty() && frequency_.of(name.key) > std::max(FEW, static_cast<int>(std::ceil(frequency_.notes() * 0.02)));
            }

            /// The text with MARKUP in place of code, links, addresses and tags of HTML. All bytes keep their places.
            [[nodiscard]] static std::string plainOf(const std::string& markdown)
            {
                std::string text = withoutMarkup(markdown);
                for (std::size_t i = 0; i < text.size(); ++i)
                    if (text[i] != markdown[i])
                        text[i] = MARKUP;
                const auto hide = [&text](std::size_t from, std::size_t to) { std::fill(text.begin() + static_cast<std::ptrdiff_t>(from), text.begin() + static_cast<std::ptrdiff_t>(to), MARKUP); };
                for (const auto& link : scanWikiLinks(markdown))
                    hide(link.begin, link.end);
                // What other links show: "[text](address)", "[text][name]" and "[name]: address".
                for (std::size_t close = markdown.find(']'); close != std::string::npos; close = markdown.find(']', close + 1))
                    if (close + 1 < markdown.size() && std::string_view("([:").find(markdown[close + 1]) != std::string_view::npos)
                        if (const auto open = markdown.rfind('[', close); open != std::string::npos && markdown.find('\n', open) > close)
                            hide(open, close + 1);
                for (std::size_t at = markdown.find("://"); at != std::string::npos; at = markdown.find("://", at + 1))
                {
                    std::size_t begin = at;
                    while (begin > 0 && isWordByte(markdown[begin - 1]))
                        --begin;
                    hide(begin, std::min(markdown.find_first_of(" \t\r\n", at), markdown.size()));
                }
                return text;
            }

            /// Whether what stands there is no part of a longer word or name.
            [[nodiscard]] static bool isWhole(const std::string& key, std::size_t begin, std::size_t end)
            {
                const auto at = [&key](std::size_t i) { return i < key.size() ? key[i] : ' '; };
                const char first = key[begin], last = key[end - 1], before = begin > 0 ? key[begin - 1] : ' ', after = at(end);
                constexpr std::string_view JOINS = "._@\\";
                if (isWordByte(first) && (isWordByte(before) || before == '\\' || (begin > 1 && ((before == ':' && key[begin - 2] == ':') || (JOINS.find(before) != std::string_view::npos && isWordByte(key[begin - 2]))))))
                    return false;
                if (isWordByte(last))
                    return !isWordByte(after) && !(after == ':' && at(end + 1) == ':') && !(JOINS.find(after) != std::string_view::npos && isWordByte(at(end + 1))) && after != '#' &&
                           !(after == '+' && !isWordByte(at(end + 1)) && at(end + 1) != ' ');
                return std::string_view("<>=+&|^%").find(after) == std::string_view::npos; // "operator<" in "operator<="
            }

            /// Only the parser of markdown knows for sure where a link can stand.
            static void keepLinkable(std::vector<Place>& places, const std::string& markdown)
            {
                if (places.empty())
                    return;
                std::string probe;
                std::vector<std::size_t> begins;
                std::size_t done = 0;
                for (const auto& place : places)
                {
                    probe.append(markdown, done, place.begin - done);
                    begins.push_back(probe.size());
                    probe += "[[x]]";
                    done = place.end;
                }
                probe.append(markdown, done);
                std::unordered_set<std::size_t> links;
                for (const auto& link : scanWikiLinks(probe))
                    if (!link.embed) // of a word behind a "!"
                        links.insert(link.begin);
                std::size_t i = 0;
                std::erase_if(places, [&](const Place&) { return !links.contains(begins[i++]); });
            }

            Frequency frequency_;
            std::unordered_map<std::string, std::vector<Name>> byWord_;
        };

        /// Fills in the words and what stands around them.
        void quote(Mention& mention, const std::string& text, const Names::Place& place)
        {
            constexpr std::size_t AROUND = 50;
            mention.phrase = text.substr(place.begin, place.end - place.begin);
            const auto lineBreak = place.begin == 0 ? std::string::npos : text.rfind('\n', place.begin - 1);
            std::size_t from = lineBreak == std::string::npos ? 0 : lineBreak + 1, to = std::min(text.find('\n', place.end), text.size());
            const bool isCutBefore = place.begin - from > AROUND, isCutAfter = to - place.end > AROUND;
            if (isCutBefore)
            {
                from = place.begin - AROUND;
                if (const auto blank = text.find(' ', from); blank < place.begin)
                    from = blank + 1;
                while (from < place.begin && isInside(text, from))
                    ++from;
            }
            if (isCutAfter)
            {
                to = place.end + AROUND;
                if (const auto blank = text.rfind(' ', to); blank != std::string::npos && blank > place.end)
                    to = blank;
                while (to > place.end && isInside(text, to))
                    --to;
            }
            mention.before = (isCutBefore ? "…" : "") + text.substr(from, place.begin - from);
            mention.after = text.substr(place.end, to - place.end) + (isCutAfter ? "…" : "");
        }

        std::set<Id> idsOf(const std::vector<NoteInfo>& notes)
        {
            std::set<Id> ids;
            for (const auto& note : notes)
                ids.insert(note.id);
            return ids;
        }

        std::vector<std::string> namesOf(Store& store, const NoteInfo& note)
        {
            std::vector<std::string> names = store.aliases(note.id);
            names.insert(names.begin(), note.title);
            return names;
        }

        /// The words of a name or a text for the index of the search.
        std::string phraseOf(const std::string& key)
        {
            std::string phrase;
            for (const Word& word : wordsOf(key))
                phrase += (phrase.empty() ? "" : " ") + key.substr(word.begin, word.end - word.begin);
            return "\"" + phrase + "\"";
        }

        /// Words that say nothing about what a note is about, without diacritics.
        const std::unordered_set<std::string>& emptyWords()
        {
            static const std::unordered_set<std::string> WORDS{
                "the", "and", "for", "are", "but", "not", "you", "your", "all", "any", "can", "had", "has", "have", "her", "his", "its", "our", "out", "was", "were", "who", "why", "how", "what", "when", "where", "which",
                "will", "with", "this", "that", "these", "those", "they", "them", "their", "there", "then", "than", "from", "into", "only", "also", "about", "after", "before", "because", "been", "being", "could", "would",
                "should", "does", "did", "each", "every", "both", "here", "just", "like", "more", "most", "some", "such", "same", "other", "over", "under", "very", "may", "must", "use", "used", "using", "one", "two", "new",
                "http", "https", "www", "com", "org", "html", "png", "jpg", "attachment",
                "aby", "ale", "ani", "ano", "asi", "bez", "bude", "budou", "byl", "byla", "bylo", "byly", "byt", "coz", "dal", "dale", "dalsi", "jak", "jako", "jake", "jaky", "jde", "jeho", "jej", "jeji", "jejich", "jen", "jenom",
                "jeste", "jestli", "jinak", "jine", "jiny", "jsem", "jsi", "jsme", "jsou", "jste", "kam", "kde", "kdo", "kdy", "kdyz", "ktera", "ktere", "kteri", "ktery", "kterou", "mezi", "mit", "muze", "muzete", "nad", "nebo", "neni",
                "nez", "nic", "nove", "novy", "pak", "pod", "podle", "pokud", "pouze", "prave", "pred", "pres", "pri", "pro", "proc", "proto", "protoze", "prvni", "sve", "svuj", "tak", "take", "takze", "tam", "tato", "tedy", "ten", "tento",
                "tim", "toho", "tom", "tomu", "toto", "tuto", "tyto", "uz", "vam", "vas", "vase", "vice", "vsak", "vse", "vsechny", "zda", "zde", "ze"};
            return WORDS;
        }
    }

    Mentions unlinkedMentions(Store& store, Id noteId, std::size_t most)
    {
        Mentions result;
        const auto note = store.note(noteId);
        if (!note || note->deleted)
            return result;
        Names names(store, note->treeId);

        if (!note->isEncrypted)
        {
            std::set<Id> done = idsOf(store.linkedNotes(noteId));
            done.insert(noteId);
            for (const auto& place : names.placesIn(note->content))
                for (const Id id : place.notes)
                {
                    if (!done.insert(id).second)
                        continue;
                    if (result.here.size() == most)
                    {
                        result.moreHere = true;
                        break;
                    }
                    auto other = store.info(id);
                    if (!other)
                        continue;
                    Mention mention{std::move(*other), {}, {}, {}, !note->isProtected};
                    quote(mention, note->content, place);
                    result.here.push_back(std::move(mention));
                }
        }

        std::string query;
        std::vector<std::string> keys;
        for (const std::string& name : namesOf(store, *note))
        {
            if (!Names::isLookedFor(name))
                continue;
            if (names.isTooCommon(name))
                result.tooCommon.push_back(name);
            else
            {
                keys.push_back(nameKey(name));
                query += (query.empty() ? "" : " OR ") + phraseOf(keys.back());
            }
        }
        if (query.empty())
            return result;
        const std::set<Id> linking = idsOf(store.backlinks(noteId));
        std::vector<Id> candidates;
        {
            auto rows = store.database().query("SELECT n.id FROM note_fts JOIN note n ON n.id = note_fts.rowid WHERE note_fts MATCH ? AND n.tree_id = ? AND n.deleted_at IS NULL AND n.secret IS NULL ORDER BY skey(n.title), n.id",
                                               "content : (" + query + ")", note->treeId);
            while (rows.step())
                candidates.push_back(rows.integer(0));
        }
        constexpr int MOST_TEXTS = 200; // that are looked at closely: a name may stand in very many, but only in code or as a part of others
        int looked = 0;
        for (const Id id : candidates)
        {
            if (id == noteId || linking.contains(id))
                continue;
            auto other = store.note(id);
            if (!other)
                continue;
            // The index knows only words, for which "operator<" is the same as "operator".
            const std::string text = fold(other->content).key;
            if (std::ranges::none_of(keys, [&text](const std::string& key) { return text.find(key) != std::string::npos; }))
                continue;
            if (++looked > MOST_TEXTS)
            {
                result.moreElsewhere = true;
                break;
            }
            const auto places = names.placesIn(other->content);
            const auto place = std::ranges::find_if(places, [noteId](const Names::Place& each) { return each.notes.contains(noteId); });
            if (place == places.end())
                continue;
            if (result.elsewhere.size() == most)
            {
                result.moreElsewhere = true;
                break;
            }
            Mention mention{*other, {}, {}, {}, !other->isProtected};
            quote(mention, other->content, *place);
            result.elsewhere.push_back(std::move(mention));
        }
        return result;
    }

    std::optional<std::string> linkMention(Store& store, Id source, Id target)
    {
        Transaction transaction(store.database());
        store.requireWritable(source);
        const auto note = store.note(source);
        const auto meant = store.info(target);
        if (!note || !meant || meant->deleted || meant->treeId != note->treeId)
            return std::nullopt;
        if (note->isEncrypted)
            throw ModelError("The text of '" + note->title + "' is encrypted. Write the link yourself.");
        const auto places = Names(store, note->treeId).placesIn(note->content);
        const auto place = std::ranges::find_if(places, [target](const Names::Place& each) { return each.notes.contains(target); });
        if (place == places.end())
            return std::nullopt;

        const std::string phrase = note->content.substr(place->begin, place->end - place->begin);
        const auto leadsThere = [&](const std::string& name) {
            const auto found = store.resolveLink(name, source);
            return found.size() == 1 && found.front().id == target;
        };
        std::string link;
        if (isLinkableTitle(phrase) && leadsThere(phrase) && store.readLink(phrase).heading.empty())
            link = formatWikiLink(phrase);
        else
            link = store.linkTo(target, phrase.find_first_of("[]|") == std::string::npos ? phrase : std::string());
        std::string inTable = link; // there the bar would end the cell
        if (const auto bar = inTable.find('|'); bar != std::string::npos && !isRawTarget(std::string_view(link).substr(2, link.size() - 4)))
            inTable.insert(bar, "\\");
        for (const std::string& each : {link, inTable})
        {
            std::string text = note->content;
            text.replace(place->begin, place->end - place->begin, each);
            const auto links = scanWikiLinks(text);
            const auto made = std::ranges::find(links, place->begin, &WikiLink::begin);
            if (made == links.end() || made->embed || made->end != place->begin + each.size() || !leadsThere(made->target))
                continue;
            store.keepVersion(source);
            store.setContent(source, text);
            transaction.commit();
            return phrase;
        }
        throw ModelError("No link can stand at this place of '" + note->title + "'.");
    }

    std::vector<SimilarNote> similarNotes(Store& store, Id noteId, std::size_t most)
    {
        const auto note = store.note(noteId);
        if (!note || note->deleted)
            return {};
        Frequency frequency(store);
        const double all = std::max(1, frequency.notes());

        // The words that tell this note from others: those it has often and few others have.
        struct Term
        {
            std::string word, written;
            double count = 0, weight = 0;
        };
        std::unordered_map<std::string, Term> counted;
        const auto count = [&counted](const std::string& text, double weight) {
            const Folded folded = fold(text);
            for (const Word& word : wordsOf(folded.key))
            {
                const std::string key = folded.key.substr(word.begin, word.end - word.begin);
                if (countCharacters(key) < 3 || key.find_first_not_of("0123456789") == std::string::npos || emptyWords().contains(key))
                    continue;
                Term& term = counted[key];
                if (term.word.empty())
                    term = {key, text.substr(folded.at[word.begin], folded.at[word.end] - folded.at[word.begin])};
                term.count += weight;
            }
        };
        for (const std::string& name : namesOf(store, *note))
            count(name, 3);
        if (!note->isEncrypted)
            count(note->content, 1);
        std::vector<Term> terms;
        for (auto& [key, term] : counted)
        {
            const int notes = frequency.of(key);
            if (notes < 2 || (all >= 50 && notes > all * 0.2))
                continue;
            term.weight = std::log(all / notes + 1);
            terms.push_back(std::move(term));
        }
        constexpr std::size_t MOST_TERMS = 16;
        std::ranges::sort(terms, [](const Term& a, const Term& b) {
            const double one = (1 + std::log(a.count)) * a.weight, two = (1 + std::log(b.count)) * b.weight;
            return one != two ? one > two : a.word < b.word;
        });
        if (terms.size() > MOST_TERMS)
            terms.resize(MOST_TERMS);

        // Which notes come into question: the index of the search tells for the words, and there are few aliases and tags.
        constexpr int MOST_CANDIDATES = 40;
        std::set<Id> candidates;
        std::map<Id, std::unordered_set<std::string>> namedSo; // the words of their aliases
        std::map<Id, double> byTags;
        std::map<Id, std::vector<std::string>> tags;
        if (!terms.empty())
        {
            std::string query;
            for (const auto& term : terms)
                query += (query.empty() ? "" : " OR ") + ("\"" + term.word + "\"");
            auto rows = store.database().query("SELECT n.id FROM note_fts JOIN note n ON n.id = note_fts.rowid WHERE note_fts MATCH ? AND n.tree_id = ? AND n.deleted_at IS NULL AND n.id <> ? "
                                               "ORDER BY bm25(note_fts, 4.0, 1.0), n.id LIMIT ?",
                                               query, note->treeId, noteId, MOST_CANDIDATES);
            while (rows.step())
                candidates.insert(rows.integer(0));
            auto aliases = store.database().query("SELECT a.note_id, a.name FROM note_alias a JOIN note n ON n.id = a.note_id WHERE n.tree_id = ? AND n.deleted_at IS NULL AND n.id <> ?", note->treeId, noteId);
            while (aliases.step())
            {
                const std::string key = nameKey(aliases.text(1));
                for (const Word& word : wordsOf(key))
                    if (const std::string each = key.substr(word.begin, word.end - word.begin); std::ranges::find(terms, each, &Term::word) != terms.end())
                    {
                        namedSo[aliases.integer(0)].insert(each);
                        candidates.insert(aliases.integer(0));
                    }
            }
        }
        {
            auto rows = store.database().query("SELECT other.note_id, t.name, (SELECT count(*) FROM note_tag c WHERE c.tag_id = t.id) FROM note_tag mine JOIN tag t ON t.id = mine.tag_id "
                                               "JOIN note_tag other ON other.tag_id = mine.tag_id JOIN note n ON n.id = other.note_id "
                                               "WHERE mine.note_id = ?1 AND other.note_id <> ?1 AND n.tree_id = ?2 AND n.deleted_at IS NULL ORDER BY t.name",
                                               noteId, note->treeId);
            while (rows.step())
            {
                const int notes = rows.number(2);
                if (all >= 50 && notes > all * 0.2)
                    continue;
                byTags[rows.integer(0)] += 2 * std::log(all / notes + 1);
                tags[rows.integer(0)].push_back(rows.text(1));
            }
        }
        std::vector<std::pair<double, Id>> tagged; // a tag may have many notes: those with the most telling ones
        for (const auto& [id, score] : byTags)
            tagged.emplace_back(-score, id);
        std::ranges::sort(tagged);
        for (std::size_t i = 0; i < std::min<std::size_t>(tagged.size(), MOST_CANDIDATES); ++i)
            candidates.insert(tagged[i].second);

        std::set<Id> linked = idsOf(store.linkedNotes(noteId));
        linked.merge(idsOf(store.backlinks(noteId)));
        struct Candidate
        {
            double score = 0;
            SimilarNote similar;
        };
        std::vector<Candidate> found;
        for (const Id id : candidates)
        {
            const auto other = linked.contains(id) ? std::nullopt : store.note(id);
            if (!other)
                continue;
            const auto addWords = [](std::unordered_set<std::string>& words, const std::string& text) {
                const std::string key = fold(text).key;
                for (const Word& word : wordsOf(key))
                    words.insert(key.substr(word.begin, word.end - word.begin));
            };
            std::unordered_set<std::string> names = namedSo[id], inText;
            addWords(names, other->title);
            if (!other->isEncrypted)
                addWords(inText, other->content);
            Candidate candidate{byTags[id], {*other, {}, tags[id]}};
            for (const auto& term : terms)
                if (const bool isNamed = names.contains(term.word); isNamed || inText.contains(term.word))
                {
                    candidate.score += (isNamed ? 2 : 1) * term.weight;
                    candidate.similar.words.push_back(term.written);
                }
            if (candidate.similar.words.size() + 2 * candidate.similar.tags.size() >= 2) // one word alone is chance
                found.push_back(std::move(candidate));
        }
        std::ranges::stable_sort(found, std::ranges::greater(), &Candidate::score);
        std::vector<SimilarNote> result;
        for (auto& each : found)
            if (result.size() < most && each.score >= found.front().score * 0.3)
                result.push_back(std::move(each.similar));
        return result;
    }
}
