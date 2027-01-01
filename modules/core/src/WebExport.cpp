#include "treemd/core/WebExport.hpp"

#include <algorithm>
#include <fstream>
#include <functional>
#include <map>
#include <set>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/NoteEmbed.hpp"
#include "treemd/core/NoteTable.hpp"
#include "treemd/core/Sources.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    namespace
    {
        std::string escaped(std::string_view text)
        {
            std::string out;
            for (const char c : text)
            {
                switch (c)
                {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                case '\'': out += "&#39;"; break;
                default: out += c; break;
                }
            }
            return out;
        }

        /// A name of a file as a part of an address.
        std::string addressPart(std::string_view text)
        {
            static constexpr char digits[] = "0123456789ABCDEF";
            std::string out;
            for (const char c : text)
            {
                const auto byte = static_cast<unsigned char>(c);
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
                    out += c;
                else
                {
                    out += '%';
                    out += digits[byte >> 4];
                    out += digits[byte & 15];
                }
            }
            return out;
        }

        /// A title as a short name of small letters, digits and hyphens.
        std::string slug(std::string_view title)
        {
            std::string out;
            for (const char c : searchKey(title))
            {
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                    out += c;
                else if (!out.empty() && out.back() != '-')
                    out += '-';
                if (out.size() >= 60)
                    break;
            }
            while (!out.empty() && out.back() == '-')
                out.pop_back();
            return out.empty() ? "note" : out;
        }

        /// @p wanted, or with a number behind it if it is taken.
        std::string unique(const std::string& wanted, std::set<std::string>& taken)
        {
            std::string name = wanted;
            for (int number = 2; !taken.insert(name).second; ++number)
                name = wanted + "-" + std::to_string(number);
            return name;
        }

        bool isPicture(const std::string& name)
        {
            const std::string extension = foldCase(std::filesystem::path(name).extension().string());
            return std::set<std::string>{".png", ".jpg", ".jpeg", ".gif", ".bmp", ".svg", ".webp", ".avif"}.contains(extension);
        }

        constexpr const char* STYLE = R"css(* { box-sizing: border-box; }
body { margin: 0; font: 16px/1.6 system-ui, "Segoe UI", "Noto Sans", "DejaVu Sans", sans-serif; color: #1f2328; background: #fff; }
a { color: #1c5fb0; text-decoration: none; }
a:hover { text-decoration: underline; }
.page { display: flex; min-height: 100vh; }
nav.tree { flex: 0 0 280px; padding: 20px 16px; background: #f6f7f9; border-right: 1px solid #dcdfe4; font-size: 14px; }
nav.tree ul, .contents ul { list-style: none; margin: 0; padding-left: 16px; }
nav.tree > ul { padding-left: 0; }
nav.tree li { margin: 3px 0; overflow-wrap: anywhere; }
nav.tree .here { font-weight: 600; color: inherit; }
nav.tree .links { margin: 0 0 14px; }
main { flex: 1 1 auto; min-width: 0; max-width: 860px; padding: 24px 36px 60px; overflow-wrap: break-word; }
.path { font-size: 14px; color: #6b7280; }
h1.title { margin: 6px 0 12px; font-size: 2em; line-height: 1.25; }
.tag { display: inline-block; padding: 1px 10px; margin: 0 4px 4px 0; border-radius: 10px; background: #dfe9f9; font-size: 13px; }
table { border-collapse: collapse; margin: 12px 0; display: block; overflow-x: auto; }
th, td { border: 1px solid #cdd2d9; padding: 5px 10px; text-align: left; vertical-align: top; }
th { background: #eceef2; }
table.properties { font-size: 14px; }
.text h1, .text h2 { border-bottom: 1px solid #dfe2e7; padding-bottom: 4px; }
pre { background: #f3f4f6; border: 1px solid #e0e3e8; border-radius: 4px; padding: 10px 12px; overflow-x: auto; }
code { font-family: ui-monospace, "DejaVu Sans Mono", Consolas, monospace; font-size: 0.93em; }
:not(pre) > code { color: #8a2c52; }
blockquote { margin: 12px 0; padding: 1px 0 1px 14px; border-left: 3px solid #c3cad3; }
img { max-width: 100%; height: auto; }
.task { list-style: none; margin-left: -22px; }
.outside { color: #6b7280; border-bottom: 1px dotted #9aa1ab; }
section.more { margin-top: 32px; padding-top: 4px; border-top: 1px solid #dcdfe4; font-size: 15px; }
section.more h2 { font-size: 1em; margin: 14px 0 4px; }
section.more ul { margin: 0; padding-left: 20px; }
footer { margin-top: 32px; font-size: 13px; color: #6b7280; }
@media (max-width: 760px) { .page { display: block; } nav.tree { border-right: 0; border-bottom: 1px solid #dcdfe4; } main { padding: 18px; } }
@media print { nav.tree { display: none; } }
)css";

        class Exporter
        {
        public:
            Exporter(Vault& vault, std::vector<Id> roots, const std::array<std::string, 6>& colors) : vault_(vault), store_(vault.store()), roots_(std::move(roots)), colors_(colors) {}

            WebExport run(const std::filesystem::path& parent)
            {
                std::vector<NoteInfo> roots;
                for (const Id id : roots_)
                    if (const auto note = store_.info(id); note && !note->deleted)
                        roots.push_back(*note);
                if (roots.empty() || roots.size() != roots_.size())
                    throw ModelError("The note does not exist.");
                if (!std::filesystem::is_directory(parent))
                    throw ModelError("'" + parent.string() + "' is not a folder.");
                std::set<std::string> names;
                for (const auto& note : roots)
                    collect(note, std::nullopt, names);

                // Made under another name first, so that there is never half of an export under the right one.
                const std::filesystem::path making = parent / (".tree-md-export-" + newUuid());
                try
                {
                    directory_ = making;
                    std::filesystem::create_directories(making / "pages");
                    std::string style = STYLE;
                    for (std::size_t i = 0; i < colors_.size(); ++i)
                        style += ".text h" + std::to_string(i + 1) + " { color: " + colors_[i] + "; }\n";
                    write("style.css", style);
                    // The files first: a text shows its own, and those of texts that are embedded in it.
                    for (const Id id : order_)
                        copyFiles(id);
                    for (const Id id : order_)
                        writeNote(id);
                    writeContents();
                    if (!byTag_.empty())
                        writeTags();

                    const std::string name = slug(isSingle() ? roots.front().title : store_.tree(roots.front().treeId)->name);
                    std::filesystem::path target = parent / name;
                    for (int number = 2; std::filesystem::exists(std::filesystem::symlink_status(target)); ++number)
                        target = parent / (name + "-" + std::to_string(number));
                    std::filesystem::rename(making, target);
                    result_.directory = target;
                    result_.index = target / "index.html";
                }
                catch (...)
                {
                    std::error_code error;
                    std::filesystem::remove_all(making, error);
                    throw;
                }
                result_.notes = static_cast<int>(order_.size());
                return result_;
            }

        private:
            /// One note with all below it, which is the first page then.
            [[nodiscard]] bool isSingle() const { return roots_.size() == 1; }

            struct Page
            {
                NoteInfo note;
                std::optional<Id> parent; ///< within the export
                std::vector<Id> children;
                std::string address; ///< from the directory of the export
                std::vector<std::string> tags;
                std::map<std::string, std::string> files; ///< of the attachments: the name and its address
            };

            void collect(const NoteInfo& note, std::optional<Id> parent, std::set<std::string>& names)
            {
                Page page;
                page.note = note;
                page.parent = parent;
                page.address = parent || !isSingle() ? "pages/" + unique(slug(note.title), names) + ".html" : "index.html";
                page.tags = store_.tags(note.id);
                order_.push_back(note.id);
                const auto below = store_.children(note.treeId, note.id);
                for (const auto& child : below)
                    page.children.push_back(child.id);
                for (const auto& tag : page.tags)
                    byTag_[tag].push_back(note.id);
                pages_.emplace(note.id, std::move(page));
                for (const auto& child : below)
                    collect(child, note.id, names);
            }

            void write(const std::filesystem::path& name, const std::string& text)
            {
                std::ofstream out(directory_ / name, std::ios::binary);
                out << text;
                out.close();
                if (!out)
                    throw ModelError("'" + name.string() + "' could not be written.");
            }

            /// @p up leads from the page that is being written to the directory of the export.
            std::string link(Id id, const std::string& up, const std::string& styleClass = {}) const
            {
                const Page& page = pages_.at(id);
                return "<a" + (styleClass.empty() ? std::string() : " class=\"" + styleClass + "\"") + " href=\"" + up + page.address + "\">" + escaped(page.note.title) + "</a>";
            }

            std::string head(const std::string& title, const std::string& up) const
            {
                return "<!DOCTYPE html>\n<html>\n<head>\n<meta charset=\"utf-8\">\n<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n<meta name=\"generator\" content=\"Tree MD\">\n<title>" +
                       escaped(title) + "</title>\n<link rel=\"stylesheet\" href=\"" + up + "style.css\">\n</head>\n<body>\n<div class=\"page\">\n";
            }

            /// The tree, open along the way to the note @p here only: a page would have all notes on it otherwise.
            std::string tree(std::optional<Id> here, const std::string& up) const
            {
                std::set<Id> open;
                for (auto at = here; at; at = pages_.at(*at).parent)
                    open.insert(*at);
                const std::function<std::string(Id)> item = [&](Id id) {
                    const Page& page = pages_.at(id);
                    std::string text = "<li>" + link(id, up, here == id ? "here" : "");
                    if (!page.children.empty() && (open.contains(id) || (isSingle() && id == roots_.front())))
                    {
                        text += "\n<ul>\n";
                        for (const Id child : page.children)
                            text += item(child);
                        text += "</ul>\n";
                    }
                    else if (!page.children.empty())
                        text += " ›";
                    return text + "</li>\n";
                };
                std::string text = "<nav class=\"tree\">\n<p class=\"links\"><a href=\"" + up + "contents.html\">Contents</a>";
                if (!byTag_.empty())
                    text += " · <a href=\"" + up + "tags.html\">Tags</a>";
                text += "</p>\n<ul>\n";
                for (const Id root : roots_)
                    text += item(root);
                return text + "</ul>\n</nav>\n";
            }

            void copyFiles(Id id)
            {
                Page& page = pages_.at(id);
                const std::string& uuid = page.note.uuid;
                for (const auto& attachment : store_.attachments(id))
                {
                    const auto file = vault_.attachmentFile(attachment);
                    std::error_code error;
                    if (!isUuid(uuid) || std::filesystem::symlink_status(file, error).type() != std::filesystem::file_type::regular)
                    {
                        ++result_.missing;
                        continue;
                    }
                    const std::filesystem::path place = std::filesystem::path("files") / uuid;
                    std::filesystem::create_directories(directory_ / place);
                    std::filesystem::copy_file(file, directory_ / place / file.filename());
                    std::filesystem::permissions(directory_ / place / file.filename(), std::filesystem::perms::owner_write, std::filesystem::perm_options::add, error);
                    page.files[attachment.fileName] = "files/" + uuid + "/" + addressPart(file.filename().string());
                    ++result_.files;
                }
            }

            void writeNote(Id id)
            {
                const Page& page = pages_.at(id);
                const std::string up = page.address.starts_with("pages/") ? "../" : "";
                auto note = store_.note(id);
                if (note->isEncrypted)
                    note->content = NOT_EXPORTED;

                std::string text = head(note->title, up) + tree(id, up) + "<main>\n";
                std::vector<Id> above;
                for (auto at = page.parent; at; at = pages_.at(*at).parent)
                    above.insert(above.begin(), *at);
                if (!above.empty())
                {
                    text += "<p class=\"path\">";
                    for (const Id each : above)
                        text += link(each, up) + " › ";
                    text += escaped(note->title) + "</p>\n";
                }
                text += "<h1 class=\"title\">" + escaped(note->title) + "</h1>\n";
                if (!page.tags.empty())
                {
                    text += "<p>";
                    for (const auto& tag : page.tags)
                        text += "<a class=\"tag\" href=\"" + up + "tags.html#" + tagPlace(tag) + "\">" + escaped(tag) + "</a>";
                    text += "</p>\n";
                }
                if (const auto properties = store_.properties(id); !properties.empty())
                {
                    text += "<table class=\"properties\">\n";
                    for (const auto& property : properties)
                        text += "<tr><th>" + escaped(property.key) + "</th><td>" + escaped(property.value) + "</td></tr>\n";
                    text += "</table>\n";
                }
                here_ = &page;
                up_ = up;
                headingNumber_ = 0;
                text += "<div class=\"text\">\n" + blocks(md::parse(note->content).children, false) + "</div>\n";

                std::string more;
                const auto list = [&more](const std::string& heading, const std::vector<std::string>& entries) {
                    if (entries.empty())
                        return;
                    more += "<h2>" + heading + "</h2>\n<ul>\n";
                    for (const auto& entry : entries)
                        more += "<li>" + entry + "</li>\n";
                    more += "</ul>\n";
                };
                std::vector<std::string> below, files, from, sources;
                for (const auto& citation : Sources(store_).of(id))
                {
                    const std::string name = escaped(citation.source.text()), place = citation.place();
                    sources.push_back((citation.source.url.empty() ? name : "<a href=\"" + escaped(citation.source.url) + "\">" + name + "</a>") + (place.empty() ? "" : ", " + escaped(place)) +
                                      (citation.remark.empty() ? "" : "; " + escaped(citation.remark)));
                }
                for (const Id child : page.children)
                    below.push_back(link(child, up));
                for (const auto& [name, address] : page.files)
                    files.push_back("<a href=\"" + up + address + "\">" + escaped(name) + "</a>");
                for (const auto& source : store_.backlinks(id))
                    if (pages_.contains(source.id))
                        from.push_back(link(source.id, up));
                list("Sources", sources);
                list("Notes below", below);
                list("Attachments", files);
                list("Linked from", from);
                if (!more.empty())
                    text += "<section class=\"more\">\n" + more + "</section>\n";
                text += "<footer>Created " + formatTime(note->createdAt) + " · Changed " + formatTime(note->updatedAt) + "</footer>\n</main>\n</div>\n</body>\n</html>\n";
                write(page.address, text);
            }

            void writeContents()
            {
                const std::function<std::string(Id)> item = [&](Id id) {
                    std::string text = "<li>" + link(id, "");
                    for (const auto& tag : pages_.at(id).tags)
                        text += " <a class=\"tag\" href=\"tags.html#" + tagPlace(tag) + "\">" + escaped(tag) + "</a>";
                    if (!pages_.at(id).children.empty())
                    {
                        text += "\n<ul>\n";
                        for (const Id child : pages_.at(id).children)
                            text += item(child);
                        text += "</ul>\n";
                    }
                    return text + "</li>\n";
                };
                std::string all;
                for (const Id root : roots_)
                    all += item(root);
                const std::string page = head("Contents", "") + tree(std::nullopt, "") + "<main>\n<h1 class=\"title\">Contents</h1>\n<div class=\"contents\"><ul>\n" + all + "</ul></div>\n</main>\n</div>\n</body>\n</html>\n";
                write("contents.html", page);
                if (!isSingle())
                    write("index.html", page);
            }

            void writeTags()
            {
                std::string text = head("Tags", "") + tree(std::nullopt, "") + "<main>\n<h1 class=\"title\">Tags</h1>\n";
                for (const auto& [tag, notes] : byTag_)
                {
                    text += "<h2 id=\"" + tagPlace(tag) + "\">" + escaped(tag) + "</h2>\n<ul>\n";
                    for (const Id id : notes)
                        text += "<li>" + link(id, "") + "</li>\n";
                    text += "</ul>\n";
                }
                write("tags.html", text + "</main>\n</div>\n</body>\n</html>\n");
            }

            std::string tagPlace(const std::string& tag) const { return "tag-" + std::to_string(std::distance(byTag_.begin(), byTag_.find(tag)) + 1); }

            // --- the text of a note ---------------------------------------------------------------------------------

            /// The headings of a note that is exported, and their places in its page. None of an encrypted one, whose text is not.
            const std::pair<std::vector<md::Heading>, std::vector<std::string>>& anchorsOf(Id id)
            {
                auto known = anchors_.find(id);
                if (known == anchors_.end())
                {
                    const auto note = store_.note(id);
                    auto headings = note->isEncrypted ? std::vector<md::Heading>() : md::outline(md::parse(note->content));
                    auto names = md::headingAnchors(headings);
                    known = anchors_.emplace(id, std::pair(std::move(headings), std::move(names))).first;
                }
                return known->second;
            }

            std::string blocks(const std::vector<md::Block>& all, bool tight)
            {
                std::string text;
                for (const auto& each : all)
                    text += block(each, tight);
                return text;
            }

            std::string block(const md::Block& block, bool tight)
            {
                using Kind = md::BlockKind;
                switch (block.kind)
                {
                case Kind::Paragraph:
                    // The text of a note that is not exported is not given away.
                    if (const auto other = noteembed::expand(store_, block, here_->note.id, [this](Id id) { return pages_.contains(id); }))
                    {
                        ++embedded_;
                        const std::string text = blocks(other->children, tight);
                        --embedded_;
                        return text;
                    }
                    return tight ? spans(block.spans) + "\n" : "<p>" + spans(block.spans) + "</p>\n";
                case Kind::Heading:
                {
                    const std::string tag = "h" + std::to_string(std::clamp(block.level, 1, 6));
                    if (embedded_ > 0)
                        return "<" + tag + ">" + spans(block.spans) + "</" + tag + ">\n"; // links lead to the one in its own page
                    const auto& anchors = anchorsOf(here_->note.id).second;
                    const std::string place = headingNumber_ < anchors.size() ? " id=\"" + escaped(anchors[headingNumber_]) + "\"" : std::string();
                    ++headingNumber_;
                    return "<" + tag + place + ">" + spans(block.spans) + "</" + tag + ">\n";
                }
                case Kind::Quote: return "<blockquote>\n" + blocks(block.children, false) + "</blockquote>\n";
                case Kind::BulletList:
                case Kind::OrderedList:
                {
                    const bool ordered = block.kind == Kind::OrderedList;
                    std::string text = ordered ? "<ol" + (block.start != 1 ? " start=\"" + std::to_string(block.start) + "\"" : std::string()) + ">\n" : "<ul>\n";
                    for (const auto& item : block.children)
                        text += (item.task ? std::string("<li class=\"task\"><input type=\"checkbox\" disabled") + (item.checked ? " checked" : "") + "> " : std::string("<li>")) + blocks(item.children, block.tight) + "</li>\n";
                    return text + (ordered ? "</ol>\n" : "</ul>\n");
                }
                case Kind::CodeBlock:
                    // The notes that are not exported are not given away.
                    if (notetable::isTable(block.info))
                        return blocks(notetable::make(store_, block.text, here_->note.id, [this](Id id) { return pages_.contains(id); }).children, false);
                    return "<pre><code" + (block.info.empty() ? std::string() : " class=\"language-" + escaped(block.info) + "\"") + ">" + escaped(block.text) + "</code></pre>\n";
                case Kind::Rule: return "<hr>\n";
                case Kind::Table:
                {
                    std::string text = "<table>\n";
                    for (const auto& row : block.children)
                    {
                        text += "<tr>";
                        for (const auto& cell : row.children)
                        {
                            const std::string tag = cell.header ? "th" : "td";
                            text += "<" + tag + (cell.align == md::Align::Right ? " style=\"text-align: right\"" : cell.align == md::Align::Center ? " style=\"text-align: center\"" : "") + ">" + spans(cell.spans) + "</" + tag + ">";
                        }
                        text += "</tr>\n";
                    }
                    return text + "</table>\n";
                }
                default: return blocks(block.children, false);
                }
            }

            std::string spans(const std::vector<md::Span>& all)
            {
                std::string text;
                for (const auto& each : all)
                    text += span(each);
                return text;
            }

            /// The address of an attachment of the note, by its name as it is or with "%20" and the like in it.
            [[nodiscard]] std::optional<std::string> fileAddress(const std::string& name) const
            {
                if (const auto other = readFileOfNote(name)) // in a text that is embedded
                    if (const auto note = store_.infoByUuid(other->first); note && pages_.contains(note->id))
                        for (const std::string& each : {other->second, percentDecoded(other->second)})
                            if (const auto& files = pages_.at(note->id).files; files.contains(each))
                                return up_ + files.at(each);
                for (const std::string& each : {name, percentDecoded(name)})
                    if (const auto found = here_->files.find(each); found != here_->files.end())
                        return up_ + found->second;
                return std::nullopt;
            }

            /// An address that a page may lead to; nothing for scripts and for files of this computer.
            [[nodiscard]] std::optional<std::string> address(const std::string& target) const
            {
                const std::string lower = foldCase(target);
                for (const char* scheme : {"http://", "https://", "mailto:"})
                    if (startsWith(lower, scheme))
                        return target;
                if (startsWith(target, "#"))
                    return target;
                return fileAddress(startsWith(target, "attachment:") ? target.substr(11) : target);
            }

            std::string span(const md::Span& span)
            {
                using Kind = md::SpanKind;
                switch (span.kind)
                {
                case Kind::Text: return escaped(span.text);
                case Kind::Code: return "<code>" + escaped(span.text) + "</code>";
                case Kind::Emphasis: return "<em>" + spans(span.children) + "</em>";
                case Kind::Strong: return "<strong>" + spans(span.children) + "</strong>";
                case Kind::Strikethrough: return "<del>" + spans(span.children) + "</del>";
                case Kind::LineBreak: return "<br>\n";
                case Kind::SoftBreak: return "\n";
                case Kind::Link:
                {
                    const std::string shown = span.children.empty() ? escaped(span.target) : spans(span.children);
                    const auto to = address(span.target);
                    return to ? "<a href=\"" + escaped(*to) + "\"" + (span.title.empty() ? std::string() : " title=\"" + escaped(span.title) + "\"") + ">" + shown + "</a>" : "<span class=\"outside\">" + shown + "</span>";
                }
                case Kind::Image: return picture(span.target, md::plainText(span.children), span.width);
                case Kind::WikiLink:
                {
                    if (span.embed && store_.meansFile(here_->note.id, span.target))
                        return picture("attachment:" + span.target, md::plainText(span.children), span.width);
                    const std::string label = md::plainText(span.children);
                    const auto source = span.from.empty() ? std::nullopt : store_.infoByUuid(span.from);
                    const auto notes = store_.resolveLink(span.target, source ? source->id : here_->note.id);
                    std::vector<Id> here;
                    for (const auto& note : notes)
                        if (pages_.contains(note.id))
                            here.push_back(note.id);
                    // The identifier of a note says nothing to a reader, and the title of one outside is not given away.
                    const bool bare = label.empty() || label == span.target;
                    const auto [name, heading] = store_.readLink(span.target);
                    const std::string shown = !bare ? label : shownTarget(!isUuid(name) ? name : here.size() == 1 ? pages_.at(here.front()).note.title : std::string("…"), heading);
                    if (here.size() == 1)
                    {
                        std::string place;
                        if (!heading.empty())
                            if (const auto& [headings, anchors] = anchorsOf(here.front()); const auto found = md::findHeading(headings, heading))
                                place = "#" + anchors[*found];
                        return "<a href=\"" + (here.front() == here_->note.id && !place.empty() ? std::string() : up_ + pages_.at(here.front()).address) + escaped(place) + "\">" + escaped(shown) + "</a>";
                    }
                    return "<span class=\"outside\">" + escaped(shown) + "</span>";
                }
                }
                return {};
            }

            std::string picture(const std::string& source, const std::string& label, int width)
            {
                const auto from = address(source);
                const std::string name = startsWith(source, "attachment:") ? source.substr(11) : source;
                const std::string shown = escaped(label.empty() ? name : label);
                if (!from)
                    return "<span class=\"outside\">" + shown + "</span>";
                if (startsWith(foldCase(source), "http") || isPicture(name))
                    return "<img src=\"" + escaped(*from) + "\" alt=\"" + shown + "\"" + (width > 0 ? " width=\"" + std::to_string(width) + "\"" : std::string()) + ">";
                return "<a href=\"" + escaped(*from) + "\">" + shown + "</a>";
            }

            Vault& vault_;
            Store& store_;
            std::vector<Id> roots_;
            std::array<std::string, 6> colors_;
            std::filesystem::path directory_;
            std::vector<Id> order_; ///< as in the tree, parents before their children
            std::map<Id, Page> pages_;
            std::map<std::string, std::vector<Id>> byTag_;
            WebExport result_;
            std::map<Id, std::pair<std::vector<md::Heading>, std::vector<std::string>>> anchors_;
            const Page* here_ = nullptr; ///< whose text is being written
            std::size_t headingNumber_ = 0; ///< of the next heading in it
            int embedded_ = 0; ///< how many texts of other notes are around what is being written
            std::string up_;
        };
    }

    WebExport exportWeb(Vault& vault, const std::vector<Id>& notes, const std::filesystem::path& parent, const std::array<std::string, 6>& headingColors) { return Exporter(vault, notes, headingColors).run(parent); }
}
