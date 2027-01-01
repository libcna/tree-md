#include "treemd/core/HtmlToMarkdown.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/TableText.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::html
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr int DEEPEST = 200; ///< elements in each other; what is deeper belongs to the last of them
        constexpr std::size_t LONGEST = 8 * 1024 * 1024;

        struct Node
        {
            std::string name; ///< empty for a text
            std::string text;
            std::string_view source; ///< the tag as it stands in the page
            std::map<std::string, std::string> attributes;
            std::vector<std::unique_ptr<Node>> children;
            Node* parent = nullptr;
            int depth = 0;
            [[nodiscard]] std::string attribute(const std::string& key) const
            {
                const auto found = attributes.find(key);
                return found == attributes.end() ? std::string() : found->second;
            }
        };

        bool isBlank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
        bool isLetter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        bool in(const std::string& name, std::initializer_list<const char*> names)
        {
            return std::ranges::any_of(names, [&name](const char* each) { return name == each; });
        }

        bool isBlock(const std::string& name)
        {
            static const std::set<std::string> blocks{"p",     "div",    "ul",     "ol",    "li",   "table", "h1",     "h2",   "h3",   "h4",         "h5",      "h6",      "blockquote", "pre",    "hr",  "dl",
                                                      "dt",    "dd",     "section", "article", "main", "header", "footer", "nav", "aside", "figure", "figcaption", "address", "details", "summary",    "center", "form", "fieldset",
                                                      "tbody", "thead",  "tfoot",  "tr",    "td",   "th",    "caption", "body", "html", "head",       "#root"};
            return blocks.contains(name);
        }

        /// The letters that "&amp;" and the like stand for. The parser of markdown knows all of their names.
        std::string withoutEntities(std::string_view text)
        {
            std::string out;
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                const auto end = text[i] == '&' ? text.substr(i, 34).find(';') : std::string_view::npos;
                if (end == std::string_view::npos)
                {
                    out += text[i];
                    continue;
                }
                const std::string_view entity = text.substr(i, end + 1);
                const auto parsed = entity.find_first_of(" <\n\r") == std::string_view::npos ? md::parse(std::string("x") + std::string(entity)) : md::Block{};
                const std::string letters = parsed.children.empty() ? std::string() : md::plainText(parsed.children.front().spans);
                if (letters.size() > 1 && letters.front() == 'x')
                {
                    out += letters.substr(1);
                    i += end;
                }
                else
                    out += text[i];
            }
            return out;
        }

        class Reader
        {
        public:
            explicit Reader(std::string_view page) : page_(page) {}
            std::unique_ptr<Node> read()
            {
                auto root = begun();
                while (readOne())
                    ;
                return root;
            }

            /// The tags that have to stand before the part of the page from @p begin on, so that it means the same alone. These
            /// are the elements that end in it, and if it has items or rows, the list or the table that they are of. Of what is
            /// around all of it, a link, code and the styles of letters hold for each letter, so they stay. The blocks say
            /// nothing: a word of a heading is a word.
            std::string tagsBefore(std::size_t begin)
            {
                const std::string_view whole = page_;
                const auto root = begun();
                page_ = whole.substr(0, begin);
                while (readOne())
                    ;
                std::vector<const Node*> around; // from the outside; the depth of each is its place and 1
                for (const Node* node = open_; node->parent != nullptr; node = node->parent)
                    around.insert(around.begin(), node);
                const Node* outside = open_; // the innermost one that is not left
                page_ = whole;
                at_ = begin;
                while (readOne())
                {
                    const Node* node = open_;
                    while (node->depth > outside->depth)
                        node = node->parent;
                    while (node != outside)
                    {
                        if (node->depth == outside->depth)
                            node = node->parent;
                        outside = outside->parent;
                    }
                }
                auto first = static_cast<std::size_t>(outside->depth);
                if (in(outside->name, {"ul", "ol", "dl"}))
                    --first;
                else if (in(outside->name, {"table", "tbody", "thead", "tfoot", "tr"}))
                    for (std::size_t i = first; i > 0; --i)
                        if (around[i - 1]->name == "table")
                        {
                            first = i - 1;
                            break;
                        }
                std::string tags;
                for (std::size_t i = 0; i < around.size(); ++i)
                    if (i >= first || !isBlock(around[i]->name) || around[i]->name == "pre") // whose blanks and line ends count
                        tags += around[i]->source;
                return tags;
            }

        private:
            std::unique_ptr<Node> begun()
            {
                auto root = std::make_unique<Node>();
                root->name = "#root";
                open_ = root.get();
                at_ = 0;
                return root;
            }

            /// Reads a text or a tag. False at the end.
            bool readOne()
            {
                if (at_ >= page_.size())
                    return false;
                if (const auto next = page_.find('<', at_); next != at_)
                    addText(page_.substr(at_, next == std::string_view::npos ? next : next - at_));
                else
                    readTag();
                return true;
            }

            void addText(std::string_view text)
            {
                auto node = std::make_unique<Node>();
                node->text = withoutEntities(text);
                open_->children.push_back(std::move(node));
                at_ += text.size();
            }

            void skipPast(std::string_view mark, std::size_t otherwise)
            {
                const auto end = page_.find(mark, at_);
                at_ = end == std::string_view::npos ? otherwise : end + mark.size();
            }

            void readTag()
            {
                const std::string_view rest = page_.substr(at_);
                if (startsWith(rest, "<!--"))
                    return skipPast("-->", page_.size());
                if (startsWith(rest, "<!") || startsWith(rest, "<?"))
                    return skipPast(">", page_.size());
                const bool closes = startsWith(rest, "</");
                std::size_t i = closes ? 2 : 1;
                if (i >= rest.size() || !isLetter(rest[i]))
                    return addText(rest.substr(0, 1)); // a "<" that is meant as such
                auto node = std::make_unique<Node>();
                while (i < rest.size() && !isBlank(rest[i]) && rest[i] != '>' && rest[i] != '/')
                    node->name += static_cast<char>(rest[i] >= 'A' && rest[i] <= 'Z' ? rest[i] + 32 : rest[i]), ++i;
                bool ended = false;
                while (i < rest.size() && rest[i] != '>')
                {
                    if (isBlank(rest[i]) || rest[i] == '/')
                    {
                        ended = rest[i] == '/';
                        ++i;
                        continue;
                    }
                    std::string key, value;
                    while (i < rest.size() && !isBlank(rest[i]) && rest[i] != '=' && rest[i] != '>' && rest[i] != '/')
                        key += static_cast<char>(rest[i] >= 'A' && rest[i] <= 'Z' ? rest[i] + 32 : rest[i]), ++i;
                    while (i < rest.size() && isBlank(rest[i]))
                        ++i;
                    if (i < rest.size() && rest[i] == '=')
                    {
                        ++i;
                        while (i < rest.size() && isBlank(rest[i]))
                            ++i;
                        const char quote = i < rest.size() && (rest[i] == '"' || rest[i] == '\'') ? rest[i++] : '\0';
                        const auto begin = i;
                        while (i < rest.size() && (quote != '\0' ? rest[i] != quote : !isBlank(rest[i]) && rest[i] != '>'))
                            ++i;
                        value = withoutEntities(rest.substr(begin, i - begin));
                        if (quote != '\0' && i < rest.size())
                            ++i;
                    }
                    else if (key.empty())
                        ++i;
                    ended = false;
                    if (!key.empty())
                        node->attributes.emplace(std::move(key), std::move(value));
                }
                node->source = rest.substr(0, i + 1);
                at_ += std::min(i + 1, rest.size());
                if (closes)
                    return close(node->name);
                if (in(node->name, {"script", "style", "title", "noscript", "template", "svg", "math", "textarea", "select", "iframe", "object"}))
                {
                    if (!ended)
                        skipElement(node->name);
                    return;
                }
                endBefore(node->name);
                const bool empty = in(node->name, {"br", "hr", "img", "input", "meta", "link", "col", "wbr", "source", "area", "base", "embed"}) || ended;
                node->parent = open_;
                node->depth = open_->depth + 1;
                Node* const made = node.get();
                open_->children.push_back(std::move(node));
                if (!empty && made->depth < DEEPEST)
                    open_ = made;
            }

            void skipElement(const std::string& name)
            {
                const std::string end = "</" + name;
                while (at_ < page_.size())
                {
                    const auto next = page_.find("</", at_);
                    if (next == std::string_view::npos)
                    {
                        at_ = page_.size();
                        return;
                    }
                    at_ = next + 2;
                    if (foldCase(page_.substr(next, end.size())) == end)
                        return skipPast(">", page_.size());
                }
            }

            void close(const std::string& name)
            {
                for (Node* node = open_; node->parent != nullptr; node = node->parent)
                {
                    if (node->name == name)
                    {
                        open_ = node->parent;
                        return;
                    }
                    if (in(node->name, {"td", "th", "table"}) && !in(name, {"tr", "table", "tbody", "thead", "tfoot", "body", "html"}))
                        return; // a cell is not left by the end of something outside of it
                }
            }

            /// Elements whose end may be left out end when another one begins.
            void endBefore(const std::string& name)
            {
                static const std::set<std::string> endsParagraph{"p", "div", "ul", "ol", "li", "table", "h1", "h2", "h3", "h4", "h5", "h6", "blockquote", "pre", "hr", "dl", "dt", "dd", "section", "article", "tr", "td", "th"};
                if (open_->name == "p" && endsParagraph.contains(name))
                    open_ = open_->parent;
                const auto endUpTo = [this](std::initializer_list<const char*> ending, std::initializer_list<const char*> within) {
                    for (Node* node = open_; node->parent != nullptr && !in(node->name, within); node = node->parent)
                        if (in(node->name, ending))
                        {
                            open_ = node->parent;
                            return;
                        }
                };
                if (name == "li")
                    endUpTo({"li"}, {"ul", "ol", "table"});
                else if (name == "dt" || name == "dd")
                    endUpTo({"dt", "dd"}, {"dl", "table"});
                else if (name == "td" || name == "th")
                    endUpTo({"td", "th"}, {"tr", "table"});
                else if (name == "tr" || name == "tbody" || name == "tfoot")
                    endUpTo({"tr"}, {"table"});
            }

            std::string_view page_;
            std::size_t at_ = 0;
            Node* open_ = nullptr;
        };

        /// The value of one property of a "style", in small letters.
        std::string styleOf(const Node& node, std::string_view property)
        {
            for (const auto& each : split(node.attribute("style"), ';'))
                if (const auto colon = each.find(':'); colon != std::string::npos && foldCase(trim(each.substr(0, colon))) == property)
                    return foldCase(trim(each.substr(colon + 1)));
            return {};
        }
        bool isHidden(const Node& node) { return styleOf(node, "display") == "none" || styleOf(node, "mso-hide") == "all"; }

        bool hasBlock(const Node& node)
        {
            return std::ranges::any_of(node.children, [](const auto& child) { return isBlock(child->name) || hasBlock(*child); });
        }

        std::string rawText(const Node& node)
        {
            if (node.name == "br")
                return "\n";
            std::string out = node.text;
            for (const auto& child : node.children)
            {
                if (isBlock(child->name) && !out.empty() && out.back() != '\n')
                    out += '\n';
                out += rawText(*child);
            }
            return out;
        }

        std::string withoutLineEnds(std::string text)
        {
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                text.pop_back();
            return text;
        }

        /// As many "`" as are needed around a code that has some itself.
        std::string fence(std::string_view code, std::size_t least)
        {
            std::size_t longest = 0, now = 0;
            for (const char c : code)
                longest = std::max(longest, now = c == '`' ? now + 1 : 0);
            return std::string(std::max(least, longest + 1), '`');
        }

        std::string indented(const std::string& text, const std::string& first, const std::string& rest)
        {
            std::string out;
            bool begin = true;
            for (const auto& line : split(text, '\n'))
            {
                if (!begin)
                    out += '\n';
                if (begin)
                    out += first + line;
                else if (!line.empty())
                    out += rest + line;
                else if (!trim(rest).empty()) // of a quotation
                    out += trim(rest);
                begin = false;
            }
            return out;
        }

        struct Letters
        {
            bool bold = false, italic = false, strike = false, link = false, table = false, heading = false;
        };

        class Writer
        {
        public:
            /// The blocks of a node, with a blank line between them.
            std::string blocks(const Node& parent)
            {
                std::vector<std::string> parts;
                std::string line;
                const auto endLine = [&] {
                    if (const std::string done = finished(line); !done.empty())
                        parts.push_back(done);
                    line.clear();
                };
                for (const auto& child : parent.children)
                {
                    if (isHidden(*child))
                        continue;
                    if (!isBlock(child->name) && !hasBlock(*child))
                    {
                        inlineNode(*child, {}, line);
                        continue;
                    }
                    endLine();
                    if (std::string made = isBlock(child->name) ? block(*child) : blocks(*child); !made.empty())
                        parts.push_back(std::move(made));
                }
                endLine();
                structure_ |= codeBlocks_ > 0 && parts.size() > 1;
                return join(parts, "\n\n");
            }
            /// Whether something would be lost in a plain text. A block of code alone would not: it is wanted as it is, often
            /// for a block that is there already.
            [[nodiscard]] bool hasStructure() const { return structure_ || codeBlocks_ > 1; }

        private:
            /// The inside of a node on one line of the source, but for line breaks that are asked for.
            std::string inside(const Node& node, const Letters& letters)
            {
                std::string out;
                for (const auto& child : node.children)
                    inlineNode(*child, letters, out);
                return out;
            }

            /// Without blanks around it and with a backslash before what would begin a block.
            static std::string finished(const std::string& line)
            {
                std::vector<std::string> lines = split(line, '\n');
                for (auto& each : lines)
                {
                    const bool breaks = each.size() >= 2 && each.ends_with("  ");
                    each = trim(each);
                    if (breaks && !each.empty())
                        each += "  ";
                }
                while (!lines.empty() && trim(lines.back()).empty())
                    lines.pop_back();
                while (!lines.empty() && lines.front().empty())
                    lines.erase(lines.begin());
                std::string out = join(lines, "\n");
                while (!out.empty() && out.back() == ' ')
                    out.pop_back();
                return out;
            }

            void inlineNode(const Node& node, Letters letters, std::string& out)
            {
                if (isHidden(node))
                    return;
                if (node.name.empty())
                {
                    std::string text;
                    for (const char c : node.text)
                        if (!isBlank(c))
                            text += c;
                        else if (text.empty() ? out.empty() || (out.back() != ' ' && out.back() != '\n') : text.back() != ' ')
                            text += ' ';
                    const std::string before = trim(out.substr(out.rfind('\n') == std::string::npos ? 0 : out.rfind('\n') + 1));
                    out += literal(text, before.empty() && !letters.table && !letters.heading, letters.table);
                    return;
                }
                if (node.name == "br")
                {
                    out += letters.table ? "<br>" : letters.heading ? " " : "  \n";
                    return;
                }
                if (node.name == "img")
                    return picture(node, letters, out);
                if (node.name == "input")
                {
                    if (foldCase(node.attribute("type")) == "checkbox" && !letters.table)
                        out += node.attributes.contains("checked") ? "[x] " : "[ ] ";
                    return;
                }
                if (in(node.name, {"code", "kbd", "tt", "samp"}))
                {
                    std::string code = rawText(node);
                    std::ranges::replace(code, '\n', ' ');
                    if (trim(code).empty())
                        return;
                    structure_ = true;
                    const std::string mark = fence(code, 1);
                    const std::string pad = code.front() == '`' || code.back() == '`' ? " " : "";
                    if (letters.table)
                        code = replaced(code, "|", "\\|");
                    out += mark + pad + code + pad + mark;
                    return;
                }
                if (node.name == "a" && !letters.link)
                    if (const std::string address = trim(node.attribute("href")); startsWith(foldCase(address), "http://") || startsWith(foldCase(address), "https://") || startsWith(foldCase(address), "mailto:"))
                    {
                        letters.link = true;
                        const std::string shown = inside(node, letters);
                        if (trim(shown).empty())
                            return;
                        structure_ = true;
                        std::string to = replaced(replaced(replaced(address, " ", "%20"), "(", "%28"), ")", "%29");
                        to = replaced(replaced(to, "<", "%3C"), "\n", "");
                        out += around(shown, "[", "](" + (letters.table ? replaced(to, "|", "%7C") : to) + ")");
                        return;
                    }
                const std::string weight = styleOf(node, "font-weight"), slant = styleOf(node, "font-style"), line = styleOf(node, "text-decoration") + styleOf(node, "text-decoration-line");
                const bool heavy = weight == "bold" || weight == "bolder" || (weight.size() == 3 && weight >= "600" && isDigit(weight[0]));
                const bool light = weight == "normal" || (weight.size() == 3 && weight < "600" && isDigit(weight[0]));
                const bool bold = !letters.bold && !letters.heading && !light && (in(node.name, {"b", "strong"}) || heavy);
                const bool italic = !letters.italic && slant != "normal" && (in(node.name, {"i", "em", "cite", "dfn", "var"}) || slant == "italic");
                const bool strike = !letters.strike && (in(node.name, {"s", "del", "strike"}) || line.find("line-through") != std::string::npos);
                letters.bold |= bold;
                letters.italic |= italic;
                letters.strike |= strike;
                std::string text = inside(node, letters);
                if (strike)
                    text = styled(text, "~~");
                if (italic)
                    text = styled(text, "*");
                if (bold)
                    text = styled(text, "**");
                if (isBlock(node.name) && !out.empty() && !trim(text).empty() && out.back() != ' ' && out.back() != '\n') // a paragraph in a cell
                    out += letters.table ? "<br>" : " ";
                if (!text.empty() && text.front() == ' ' && !out.empty() && (out.back() == ' ' || out.back() == '\n'))
                    text.erase(0, 1);
                out += text;
            }

            static std::string replaced(std::string text, std::string_view from, std::string_view to)
            {
                for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
                    text.replace(at, from.size(), to);
                return text;
            }

            /// Marks around the text, but not around the blanks at its ends, where they would mean nothing.
            static std::string around(const std::string& text, const std::string& begin, const std::string& end)
            {
                const auto first = text.find_first_not_of(" \n"), last = text.find_last_not_of(" \n");
                if (first == std::string::npos)
                    return text;
                return text.substr(0, first) + begin + text.substr(first, last + 1 - first) + end + text.substr(last + 1);
            }
            std::string styled(const std::string& text, const std::string& mark)
            {
                if (trim(text).empty())
                    return text;
                structure_ = true;
                return around(text, mark, mark);
            }

            void picture(const Node& node, const Letters& letters, std::string& out)
            {
                const std::string source = trim(node.attribute("src"));
                std::string name = trim(node.attribute("alt"));
                std::ranges::replace(name, '\n', ' ');
                if (!startsWith(foldCase(source), "http://") && !startsWith(foldCase(source), "https://"))
                    return; // in the page itself, or a file that is not here
                structure_ = true;
                std::string to = replaced(replaced(replaced(replaced(source, " ", "%20"), "(", "%28"), ")", "%29"), "<", "%3C");
                out += "![" + literal(name, false, letters.table) + "](" + (letters.table ? replaced(to, "|", "%7C") : to) + ")";
            }

            std::string block(const Node& node)
            {
                const std::string& name = node.name;
                if (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6')
                {
                    Letters letters;
                    letters.heading = true;
                    const std::string text = trim(inside(node, letters));
                    if (text.empty())
                        return {};
                    structure_ = true;
                    return std::string(static_cast<std::size_t>(name[1] - '0'), '#') + " " + text;
                }
                if (name == "hr")
                {
                    structure_ = true;
                    return "---";
                }
                if (name == "pre")
                    return codeBlock(node);
                if (name == "blockquote")
                {
                    const std::string text = blocks(node);
                    if (text.empty())
                        return {};
                    structure_ = true;
                    return indented(text, "> ", "> ");
                }
                if (name == "ul" || name == "ol")
                    return list(node);
                if (name == "table" || name == "tr" || name == "tbody" || name == "thead")
                    return tableOf(node);
                if (name == "dt")
                {
                    const std::string text = trim(inside(node, {}));
                    return text.empty() ? std::string() : styled(text, "**");
                }
                return blocks(node);
            }

            std::string codeBlock(const Node& node)
            {
                const std::string code = withoutLineEnds(rawText(node));
                if (trim(code).empty())
                    return {};
                ++codeBlocks_;
                // "language-cpp", "lang-cpp", "highlight-source-cpp": on the block, inside of it, or around it.
                std::string language;
                std::vector<const Node*> places{&node};
                if (node.parent != nullptr)
                    places.push_back(node.parent);
                for (const auto& child : node.children)
                    places.push_back(child.get());
                for (const Node* place : places)
                    for (const auto& word : split(place->attribute("class"), ' '))
                        for (const char* mark : {"language-", "lang-", "highlight-source-"})
                            if (language.empty() && startsWith(word, mark) && word.find('`') == std::string::npos)
                                language = word.substr(std::string_view(mark).size());
                const std::string mark = fence(code, 3);
                return mark + language + "\n" + (code.front() == '\n' ? code.substr(1) : code) + "\n" + mark;
            }

            std::string list(const Node& node)
            {
                const bool ordered = node.name == "ol";
                int number = 1;
                if (const std::string start = node.attribute("start"); !start.empty() && start.size() < 8 && std::ranges::all_of(start, isDigit))
                    number = std::stoi(start);
                std::vector<std::string> items;
                bool loose = false;
                const std::string deeper(4, ' ');
                for (const auto& child : node.children)
                {
                    if (child->name.empty() && trim(child->text).empty())
                        continue;
                    if (child->name == "ul" || child->name == "ol") // not in an item, as some programs write it
                    {
                        if (const std::string text = list(*child); !text.empty())
                        {
                            const std::string below = indented(text, deeper, deeper);
                            if (items.empty())
                                items.push_back(text);
                            else
                                items.back() += "\n" + below;
                        }
                        continue;
                    }
                    if (isHidden(*child))
                        continue;
                    const std::string mark = ordered ? std::to_string(number++) + ". " : "- ";
                    const std::string text = item(*child, loose);
                    items.push_back(indented(text, mark, std::string(std::max<std::size_t>(4, mark.size()), ' ')));
                }
                if (items.empty())
                    return {};
                structure_ = true;
                return join(items, loose ? "\n\n" : "\n");
            }

            /// The contents of an item. A list in it follows without a blank line.
            std::string item(const Node& node, bool& loose)
            {
                std::string out, line;
                int paragraphs = 0;
                const auto add = [&](const std::string& text, bool isList) {
                    if (text.empty())
                        return;
                    if (!out.empty())
                        out += isList ? "\n" : "\n\n";
                    out += text;
                    paragraphs += isList ? 0 : 1;
                };
                const std::function<void(const Node&)> walk = [&](const Node& parent) {
                    for (const auto& child : parent.children)
                    {
                        if (isHidden(*child))
                            continue;
                        if (!isBlock(child->name) && !hasBlock(*child))
                        {
                            inlineNode(*child, {}, line);
                            continue;
                        }
                        add(finished(line), false);
                        line.clear();
                        if (child->name == "ul" || child->name == "ol")
                            add(list(*child), true);
                        else if (in(child->name, {"p", "div", "span", "label"}))
                            walk(*child);
                        else
                            add(isBlock(child->name) ? block(*child) : blocks(*child), false);
                    }
                    add(finished(line), false);
                    line.clear();
                };
                walk(node);
                loose |= paragraphs > 1;
                return out;
            }

            static void collectRows(const Node& node, std::vector<const Node*>& rows)
            {
                for (const auto& child : node.children)
                    if (child->name == "tr" && !isHidden(*child))
                        rows.push_back(child.get());
                    else if (in(child->name, {"tbody", "thead", "tfoot"}))
                        collectRows(*child, rows);
            }

            std::string tableOf(const Node& node)
            {
                std::vector<const Node*> rows;
                if (node.name == "tr")
                    rows.push_back(&node);
                else
                    collectRows(node, rows);
                std::size_t columns = 0;
                bool layout = false;
                for (const Node* row : rows)
                {
                    std::size_t cells = 0;
                    for (const auto& cell : row->children)
                        if (cell->name == "td" || cell->name == "th")
                        {
                            ++cells;
                            layout |= contains(*cell, "table") || contains(*cell, "h1") || contains(*cell, "h2") || contains(*cell, "pre");
                        }
                    columns = std::max(columns, cells);
                }
                if (layout || columns < 2) // it only puts things beside each other
                {
                    std::vector<std::string> parts;
                    for (const Node* row : rows)
                        for (const auto& cell : row->children)
                            if (std::string text = cell->name.empty() ? std::string() : blocks(*cell); !text.empty())
                                parts.push_back(std::move(text));
                    if (rows.empty())
                        for (const auto& child : node.children)
                            if (std::string text = child->name.empty() ? std::string() : blocks(*child); !text.empty())
                                parts.push_back(std::move(text));
                    return join(parts, "\n\n");
                }
                table::Rows cells;
                std::vector<std::pair<std::size_t, int>> below; // cells of rows above that go on: the column and how many rows
                for (const Node* row : rows)
                {
                    auto& out = cells.emplace_back();
                    std::vector<std::pair<std::size_t, int>> next;
                    const auto fill = [&] {
                        for (bool again = true; again;)
                        {
                            again = false;
                            for (const auto& [column, left] : below)
                                if (column == out.size())
                                {
                                    out.emplace_back();
                                    if (left > 1)
                                        next.emplace_back(column, left - 1);
                                    again = true;
                                }
                        }
                    };
                    for (const auto& cell : row->children)
                    {
                        if (cell->name != "td" && cell->name != "th")
                            continue;
                        fill();
                        Letters letters;
                        letters.table = true;
                        const auto span = [&cell](const char* key, int most) {
                            const std::string value = cell->attribute(key);
                            return !value.empty() && value.size() < 6 && std::ranges::all_of(value, isDigit) ? std::clamp(std::stoi(value), 1, most) : 1;
                        };
                        const int down = span("rowspan", 1000), across = span("colspan", 100);
                        std::string text = trim(inside(*cell, letters));
                        while (text.ends_with("<br>"))
                            text = trim(text.substr(0, text.size() - 4));
                        for (int i = 0; i < across; ++i)
                        {
                            if (down > 1)
                                next.emplace_back(out.size(), down - 1);
                            out.push_back(i == 0 ? text : std::string());
                        }
                    }
                    fill();
                    below = std::move(next);
                }
                structure_ = true;
                std::string text = table::toMarkdown(cells);
                return withoutLineEnds(text);
            }

            static bool contains(const Node& node, const std::string& name)
            {
                return std::ranges::any_of(node.children, [&name](const auto& child) { return child->name == name || contains(*child, name); });
            }

            bool structure_ = false;
            int codeBlocks_ = 0;
        };

        /// Coloured program code: nothing but lines and styled words, in a fixed font and with its blanks kept.
        bool isFromCodeEditor(const Node& node, bool& fixed)
        {
            if (!node.name.empty() && !in(node.name, {"#root", "html", "head", "body", "meta", "div", "span", "br", "font"}))
                return false;
            const std::string font = styleOf(node, "font-family"), blanks = styleOf(node, "white-space");
            fixed |= blanks == "pre" && (font.find("mono") != std::string::npos || font.find("consolas") != std::string::npos || font.find("courier") != std::string::npos);
            return std::ranges::all_of(node.children, [&fixed](const auto& child) { return isFromCodeEditor(*child, fixed); });
        }
    }

    std::string pageOfWindows(std::string_view data)
    {
        const std::string_view head = data.substr(0, data.find('<'));
        const auto number = [head](std::string_view key) -> std::optional<std::size_t> {
            const auto at = head.find(key);
            if (at == std::string_view::npos)
                return std::nullopt;
            std::size_t value = 0;
            bool found = false;
            for (std::size_t i = at + key.size(); i < head.size() && i < at + key.size() + 12 && isDigit(head[i]); ++i, found = true)
                value = value * 10 + static_cast<std::size_t>(head[i] - '0');
            return found ? std::optional(value) : std::nullopt; // "-1" if there is only a fragment
        };
        const auto part = [&](std::string_view from, std::string_view to) -> std::optional<std::pair<std::size_t, std::size_t>> {
            const auto begin = number(from), end = number(to);
            return begin && end && *begin <= *end && *begin < data.size() ? std::optional(std::pair(*begin, std::min(*end, data.size()))) : std::nullopt;
        };
        const auto page = part("StartHTML:", "EndHTML:"), selected = part("StartFragment:", "EndFragment:");
        // The page may have more than what was selected.
        if (selected)
        {
            const std::string_view fragment = data.substr(selected->first, selected->second - selected->first);
            if (fragment.empty() || fragment.size() > LONGEST || !page || page->first > selected->first || selected->first - page->first > LONGEST)
                return std::string(fragment);
            return Reader(data.substr(page->first, selected->second - page->first)).tagsBefore(selected->first - page->first) + std::string(fragment);
        }
        return page ? std::string(data.substr(page->first, page->second - page->first)) : std::string();
    }

    std::string literal(std::string_view text, bool lineStart, bool inTable)
    {
        std::string out;
        for (std::size_t i = 0; i < text.size(); ++i)
        {
            const char c = text[i], before = i > 0 ? text[i - 1] : ' ', after = i + 1 < text.size() ? text[i + 1] : ' ';
            if (c == '\r')
                continue;
            if (inTable && c == '\n')
            {
                out += "<br>";
                continue;
            }
            const bool word = (isLetter(before) || isDigit(before) || static_cast<unsigned char>(before) >= 0x80) && (isLetter(after) || isDigit(after) || static_cast<unsigned char>(after) >= 0x80);
            bool special = c == '\\' || c == '*' || c == '`' || c == '[' || c == ']' || (c == '_' && !word) || (c == '~' && (before == '~' || after == '~')) || (c == '|' && inTable) ||
                           (c == '<' && (isLetter(after) || after == '/' || after == '!' || after == '?')) || (c == '&' && (isLetter(after) || after == '#'));
            const auto first = text.substr(0, i).find_first_not_of(' ') == std::string_view::npos;
            if (lineStart && first)
                special |= c == '#' || c == '>' || ((c == '-' || c == '+') && (after == ' ' || after == c)) || (c == '=' && after == '=');
            if (lineStart && (c == '.' || c == ')') && after == ' ' && i > 0 && i < 10)
            {
                const auto begin = text.find_first_not_of(' ');
                special |= begin < i && std::ranges::all_of(text.substr(begin, i - begin), isDigit);
            }
            if (special)
                out += '\\';
            out += c;
        }
        return out;
    }

    std::optional<std::string> toMarkdown(std::string_view page)
    {
        if (page.empty() || page.size() > LONGEST)
            return std::nullopt;
        const std::string text = table::decoded(page);
        const auto root = Reader(text).read();
        if (bool fixed = false; isFromCodeEditor(*root, fixed) && fixed)
            return std::nullopt;
        Writer writer;
        std::string markdown = writer.blocks(*root);
        if (!writer.hasStructure() || markdown.empty())
            return std::nullopt;
        return markdown;
    }
}
