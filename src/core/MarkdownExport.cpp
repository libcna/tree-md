#include "core/MarkdownExport.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <functional>
#include <map>
#include <set>

#include "core/Markdown.hpp"
#include "core/Platform.hpp"
#include "core/Sources.hpp"
#include "core/Util.hpp"
#include "core/WikiLink.hpp"

namespace treemd
{
    namespace
    {
        namespace fs = std::filesystem;

        /// A title as the name of a file that every system takes, without an extension.
        std::string fileStem(const std::string& title)
        {
            std::string name;
            for (const char c : title)
            {
                if (std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos)
                    name += c;
                else if (name.empty() || name.back() != '-')
                    name += '-';
            }
            name = sanitizeFileName(name);
            std::size_t length = 0;
            while (length < name.size() && length + static_cast<std::size_t>(utf8Length(name, length)) <= 120)
                length += static_cast<std::size_t>(utf8Length(name, length));
            name.resize(length);
            while (!name.empty() && (name.back() == '.' || name.back() == ' '))
                name.pop_back();
            static const std::set<std::string> devices{"con", "prn", "aux", "nul", "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
            if (devices.contains(foldCase(name)))
                name += '_';
            return name.empty() ? "note" : name;
        }

        /// A name of which neither a directory nor a markdown file is there yet, compared without regard to case.
        std::string freeStem(const std::string& wanted, std::set<std::string>& taken)
        {
            std::string name = wanted;
            for (int number = 2; taken.contains(foldCase(name)) || taken.contains(foldCase(name) + ".md"); ++number)
                name = wanted + " (" + std::to_string(number) + ")";
            taken.insert(foldCase(name));
            taken.insert(foldCase(name) + ".md");
            return name;
        }

        /// A string of YAML, in quotes unless it is a whole number. A date without them would become another kind of value, and
        /// 2026-02-31 an error.
        std::string scalar(const std::string& text)
        {
            if (!text.empty() && text.size() <= 15 && std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; }) && (text == "0" || text[0] != '0'))
                return text;
            std::string out = "\"";
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                const char c = text[i];
                // Letters of more bytes that YAML does not take, or takes for the end of a line.
                static constexpr std::pair<std::string_view, const char*> SPECIAL[] = {{"\xE2\x80\xA8", "\\u2028"}, {"\xE2\x80\xA9", "\\u2029"}, {"\xEF\xBB\xBF", "\\uFEFF"}, {"\xEF\xBF\xBE", "\\uFFFE"}, {"\xEF\xBF\xBF", "\\uFFFF"}};
                const auto special = std::ranges::find_if(SPECIAL, [&](const auto& each) { return std::string_view(text).substr(i).starts_with(each.first); });
                if (special != std::end(SPECIAL))
                {
                    out += special->second;
                    i += 2;
                }
                else if (c == '\xC2' && i + 1 < text.size() && static_cast<unsigned char>(text[i + 1]) < 0xA0)
                {
                    char code[8];
                    std::snprintf(code, sizeof code, "\\x%02X", static_cast<unsigned>(static_cast<unsigned char>(text[++i])));
                    out += code;
                }
                else if (c == '"' || c == '\\')
                    out += std::string("\\") + c;
                else if (c == '\n')
                    out += "\\n";
                else if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F)
                {
                    char code[8];
                    std::snprintf(code, sizeof code, "\\x%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    out += code;
                }
                else
                    out += c;
            }
            return out + "\"";
        }

        /// Whether the export writes something of its own under this key.
        bool isOwnKey(const std::string& name)
        {
            static const std::set<std::string> own{"title", "tags", "created", "modified", "order", "favorite", "id"};
            return own.contains(foldCase(name));
        }

        std::string key(const std::string& shown)
        {
            static const std::set<std::string> words{"y", "n", "yes", "no", "on", "off", "true", "false", "null"}; // YAML takes them for values
            const bool plain = !shown.empty() && std::ranges::all_of(shown, [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }) &&
                               !(shown[0] >= '0' && shown[0] <= '9') && shown[0] != '-' && !words.contains(foldCase(shown));
            std::string quoted = plain ? shown : scalar(shown);
            if (!plain && quoted.front() != '"')
                quoted = "\"" + quoted + "\"";
            return quoted;
        }

        std::string timeStamp(std::int64_t millis)
        {
            const std::time_t seconds = static_cast<std::time_t>(millis / 1000);
            const std::tm local = platform::localTime(seconds);
            char text[32];
            std::strftime(text, sizeof text, "%Y-%m-%dT%H:%M:%S", &local);
            return text;
        }

        /// A relative path as the address of a link.
        std::string address(const fs::path& path)
        {
            std::string out;
            for (const char c : path.generic_string())
            {
                if (static_cast<unsigned char>(c) <= 0x20 || std::string_view("%#?()<>\"\\|&*[]`").find(c) != std::string_view::npos)
                {
                    char code[4];
                    std::snprintf(code, sizeof code, "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    out += code;
                }
                else
                    out += c;
            }
            return out.find(':') < out.find('/') ? "./" + out : out; // else it would be read as "https:" is
        }

        /// Letters that shall be read as they are.
        std::string literal(const std::string& text)
        {
            std::string out;
            for (const char c : text)
            {
                if (std::string_view("\\[]*_`<|~&").find(c) != std::string_view::npos)
                    out += '\\';
                out += c;
            }
            return out;
        }

        constexpr std::string_view SCHEME = "attachment:";

        void targetsIn(const std::vector<md::Span>& spans, const std::function<bool(const md::Span&)>& meant, std::vector<std::string>& found)
        {
            for (const auto& span : spans)
            {
                if (meant(span))
                    found.push_back(span.target);
                targetsIn(span.children, meant, found);
            }
        }
        void targetsIn(const md::Block& block, const std::function<bool(const md::Span&)>& meant, std::vector<std::string>& found)
        {
            targetsIn(block.spans, meant, found);
            for (const auto& child : block.children)
                targetsIn(child, meant, found);
        }

        /// Replaces what begins with @p mark where the parser takes it for the beginning of the target of one of the spans that
        /// are @p meant, and not where it only looks like one, as in code. @p change makes the replacement at a place.
        /// The parser does not tell places. So each mark gets its number behind it, and those that come back in targets count:
        /// the text is parsed once, however many there are.
        void replaceMeant(std::string& text, std::string_view mark, std::string_view inTarget, const std::function<bool(const md::Span&)>& meant, const std::function<void(std::string&, std::size_t)>& change)
        {
            std::vector<std::size_t> places;
            for (auto at = text.find(mark); at != std::string::npos; at = text.find(mark, at + mark.size()))
                places.push_back(at);
            if (places.empty())
                return;
            std::string sign = "q";
            while (text.find(sign) != std::string::npos)
                sign += "zq";
            std::string numbered;
            std::size_t done = 0;
            for (std::size_t i = 0; i < places.size(); ++i)
            {
                const std::size_t end = places[i] + mark.size();
                numbered.append(text, done, end - done).append(sign).append(std::to_string(i)).append(sign);
                done = end;
            }
            numbered.append(text, done);

            std::vector<std::string> targets;
            targetsIn(md::parse(numbered), meant, targets);
            const std::string before = std::string(inTarget) + sign;
            std::set<std::size_t> right;
            for (const auto& target : targets)
                if (startsWith(target, before))
                    if (const auto end = target.find(sign, before.size()); end != std::string::npos)
                        right.insert(static_cast<std::size_t>(std::stoull(target.substr(before.size(), end - before.size()))));
            for (auto each = right.rbegin(); each != right.rend(); ++each)
                change(text, places[*each]);
        }

        bool isPicture(const std::string& name)
        {
            static const std::set<std::string> extensions{".png", ".jpg", ".jpeg", ".gif", ".bmp", ".svg", ".webp", ".avif"};
            return extensions.contains(foldCase(fs::path(name).extension().string()));
        }

        /// The attachment that a name in a note means: as in the window the one that is called exactly so, or so without "%20" and
        /// the like. If there is none, the only one whose name differs in capital letters.
        const Attachment* attachmentNamed(const std::vector<Attachment>& attachments, const std::string& name)
        {
            for (const std::string& exact : {name, percentDecoded(name)})
                if (const auto found = std::ranges::find(attachments, exact, &Attachment::fileName); found != attachments.end())
                    return &*found;
            const Attachment* like = nullptr;
            for (const auto& each : attachments)
                if (foldCase(each.fileName) == foldCase(name))
                {
                    if (like != nullptr)
                        return nullptr;
                    like = &each;
                }
            return like;
        }

        class Exporter
        {
        public:
            Exporter(Vault& vault, std::vector<Id> roots) : vault_(vault), store_(vault.store()), roots_(std::move(roots)) {}

            MarkdownExport run(const fs::path& parent)
            {
                std::vector<NoteInfo> roots;
                for (const Id id : roots_)
                    if (const auto note = store_.info(id); note && !note->deleted)
                        roots.push_back(*note);
                if (roots.empty() || roots.size() != roots_.size())
                    throw ModelError("The note does not exist.");
                if (!fs::is_directory(parent))
                    throw ModelError("'" + parent.string() + "' is not a folder.");
                std::set<std::string> taken;
                const fs::path common = roots.size() == 1 ? fs::path() : fs::path(fileStem(store_.tree(roots.front().treeId)->name));
                for (std::size_t i = 0; i < roots.size(); ++i)
                    collect(roots[i], common, taken, static_cast<int>(i) + 1);
                fs::path& file = places_.at(roots_.front()).file;
                const bool single = !file.has_parent_path();
                const std::string stem = single ? file.stem().string() : file.begin()->string(), extension = single ? ".md" : "";
                const auto freeTarget = [&] {
                    fs::path target = parent / (stem + extension);
                    for (int number = 2; fs::exists(fs::symlink_status(target)); ++number)
                        target = parent / (stem + " (" + std::to_string(number) + ")" + extension);
                    return target;
                };
                // Before anything is written: the note may have a link to itself.
                if (single)
                    file = freeTarget().filename();

                // Made elsewhere first, so that there is never half of an export under the right name.
                const fs::path making = parent / (".tree-md-export-" + newUuid());
                try
                {
                    directory_ = making;
                    fs::create_directories(making);
                    for (const Id id : order_)
                        writeNote(id);

                    const fs::path target = freeTarget();
                    fs::rename(making / (single ? file : *file.begin()), target);
                    result_.path = target;
                    result_.note = single ? target : target / file.lexically_relative(*file.begin());
                    std::error_code ignored;
                    fs::remove_all(making, ignored);
                }
                catch (...)
                {
                    std::error_code error;
                    fs::remove_all(making, error);
                    throw;
                }
                result_.notes = static_cast<int>(order_.size());
                return result_;
            }

        private:
            struct Place
            {
                fs::path file; ///< from the directory of the export
                int order = 1;
                std::vector<Attachment> attachments;
            };

            void collect(const NoteInfo& note, const fs::path& directory, std::set<std::string>& taken, int order)
            {
                Place place;
                place.order = order;
                place.attachments = store_.attachments(note.id);
                const auto below = store_.children(note.treeId, note.id);
                const std::string stem = freeStem(fileStem(note.title), taken);
                order_.push_back(note.id);
                if (below.empty() && place.attachments.empty())
                {
                    place.file = directory / (stem + ".md");
                    places_.emplace(note.id, std::move(place));
                    return;
                }
                // The attachments keep their names, as the text has them; the notes go out of their way.
                std::set<std::string> inside;
                for (const auto& attachment : place.attachments)
                    inside.insert(foldCase(attachment.fileName));
                const fs::path own = directory / stem;
                place.file = own / (freeStem(stem, inside) + ".md");
                places_.emplace(note.id, std::move(place));
                for (std::size_t i = 0; i < below.size(); ++i)
                    collect(below[i], own, inside, static_cast<int>(i) + 1);
            }

            void writeNote(Id id)
            {
                const Place& place = places_.at(id);
                auto note = store_.note(id);
                if (!note)
                    throw ModelError("A note has gone while it was exported.");
                if (note->isEncrypted)
                    note->content = NOT_EXPORTED;
                const fs::path directory = directory_ / place.file.parent_path();
                fs::create_directories(directory);
                for (const auto& attachment : place.attachments)
                {
                    std::error_code error;
                    if (const auto file = vault_.attachmentFile(attachment); fs::is_regular_file(file, error))
                    {
                        fs::copy_file(file, directory / attachment.fileName);
                        ++result_.files;
                    }
                    else
                        ++result_.missing;
                }
                std::ofstream out(directory_ / place.file, std::ios::binary);
                out << head(*note, place.order) << body(*note, place);
                out.close();
                if (!out)
                    throw ModelError("'" + place.file.string() + "' could not be written.");
            }

            std::string head(const Note& note, int order)
            {
                std::string text = "---\ntitle: " + quoted(note.title) + "\n";
                if (const auto tags = store_.tags(note.id); !tags.empty())
                {
                    text += "tags:\n";
                    for (const auto& tag : tags)
                        text += "  - " + quoted(tag) + "\n";
                }
                const auto aliases = store_.aliases(note.id);
                if (!aliases.empty())
                {
                    text += "aliases:\n";
                    for (const auto& alias : aliases)
                        text += "  - " + quoted(alias) + "\n";
                }
                const auto sources = Sources(store_).of(note.id);
                if (!sources.empty())
                {
                    text += "sources:\n";
                    for (const auto& citation : sources)
                        text += "  - " + quoted(citation.text() + (citation.source.url.empty() ? "" : ", " + citation.source.url) + (citation.remark.empty() ? "" : "; " + citation.remark)) + "\n";
                }
                // No key may come twice: "title" gives way to ours, and to a property that is called "property-title" already.
                const auto properties = store_.properties(note.id);
                std::set<std::string> used;
                for (const auto& property : properties)
                    used.insert(property.key);
                for (const auto& property : properties)
                {
                    std::string name = property.key;
                    if (isOwnKey(name) || (!aliases.empty() && foldCase(name) == "aliases") || (!sources.empty() && foldCase(name) == "sources"))
                        do
                            name = "property-" + name;
                        while (!used.insert(name).second);
                    text += key(name) + ": " + scalar(property.value) + "\n";
                }
                text += "created: " + timeStamp(note.createdAt) + "\nmodified: " + timeStamp(note.updatedAt) + "\n";
                if (roots_.size() > 1 || note.id != roots_.front())
                    text += "order: " + std::to_string(order) + "\n";
                if (note.favorite)
                    text += "favorite: true\n";
                return text + "id: " + quoted(note.uuid) + "\n---\n\n";
            }

            /// As scalar(), but always a string: a title may look like a number.
            static std::string quoted(const std::string& text)
            {
                const std::string value = scalar(text);
                return value.front() == '"' ? value : "\"" + value + "\"";
            }

            /// "#two-words" for a heading of a note, as GitHub and others name it; empty if the exported text has no such heading.
            std::string anchorOf(Id id, const std::string& heading)
            {
                auto known = headings_.find(id);
                if (known == headings_.end())
                {
                    const auto note = store_.note(id);
                    Headings of;
                    if (!note->isEncrypted)
                    {
                        // Found as in the window, but named as it stands in the file, where a link in it has another form.
                        of.inNote = md::outline(md::parse(note->content));
                        of.anchors = md::headingAnchors(md::outline(md::parse(body(*note, places_.at(id), false))));
                    }
                    known = headings_.emplace(id, std::move(of)).first;
                }
                const auto found = md::findHeading(known->second.inNote, heading);
                return found && known->second.anchors.size() == known->second.inNote.size() ? "#" + known->second.anchors[*found] : std::string();
            }

            /// The text as it is written. Without @p whole the links have no anchors, which those of the headings are made of.
            std::string body(const Note& note, const Place& place, bool whole = true)
            {
                std::string text = note.content;
                const auto links = scanWikiLinks(text);
                for (auto each = links.rbegin(); each != links.rend(); ++each)
                {
                    std::vector<Id> here;
                    for (const auto& target : store_.resolveLink(each->target, note.id))
                        if (places_.contains(target.id))
                            here.push_back(target.id);
                    if (here.size() != 1)
                    {
                        result_.outside += whole ? 1 : 0;
                        continue;
                    }
                    const auto [name, heading] = store_.readLink(each->target);
                    std::string label = each->label;
                    if (label.empty() || label == each->target)
                        label = shownTarget(isUuid(name) ? store_.info(here.front())->title : name, heading);
                    const std::string anchor = heading.empty() || !whole ? std::string() : anchorOf(here.front(), heading);
                    const std::string file = here.front() == note.id && !anchor.empty() ? std::string() : address(places_.at(here.front()).file.lexically_relative(place.file.parent_path()));
                    text.replace(each->begin, each->end - each->begin, "[" + literal(label) + "](" + file + anchor + ")");
                }
                replaceMeant(text, "![[", "", [](const md::Span& span) { return span.kind == md::SpanKind::WikiLink && span.embed; }, [&](std::string& changed, std::size_t at) {
                    const auto close = changed.find("]]", at);
                    if (close == std::string::npos)
                        return;
                    const std::string content = changed.substr(at + 3, close - at - 3);
                    const auto bar = content.find('|');
                    std::string name = content.substr(0, bar);
                    if (bar != std::string::npos && !name.empty() && name.back() == '\\')
                        name.pop_back(); // so it is written in a table
                    name = trim(name);
                    const Attachment* const found = attachmentNamed(place.attachments, name);
                    if (found == nullptr)
                        return;
                    std::string label = bar == std::string::npos ? name : trim(content.substr(bar + 1));
                    if (!label.empty() && label.find_first_not_of("0123456789x") == std::string::npos && label.front() != 'x')
                        label = name + "|" + label; // the width alone, as it is written between double brackets
                    changed.replace(at, close + 2 - at, std::string(isPicture(found->fileName) ? "!" : "") + "[" + literal(label) + "](" + address(found->fileName) + ")");
                });
                replaceMeant(text, SCHEME, SCHEME, [](const md::Span& span) { return span.kind == md::SpanKind::Link || span.kind == md::SpanKind::Image; }, [](std::string& changed, std::size_t at) { changed.replace(at, SCHEME.size(), "./"); });
                if (!text.empty() && text.back() != '\n')
                    text += '\n';
                return text;
            }

            Vault& vault_;
            Store& store_;
            std::vector<Id> roots_;
            fs::path directory_;
            std::vector<Id> order_; ///< parents before their children
            std::map<Id, Place> places_;
            struct Headings
            {
                std::vector<md::Heading> inNote;
                std::vector<std::string> anchors; ///< of the same in the file
            };
            std::map<Id, Headings> headings_; ///< of the notes that a link to a heading leads to
            MarkdownExport result_;
        };
    }

    MarkdownExport exportMarkdown(Vault& vault, const std::vector<Id>& notes, const std::filesystem::path& parent) { return Exporter(vault, notes).run(parent); }
}
