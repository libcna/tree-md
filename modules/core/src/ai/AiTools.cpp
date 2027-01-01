#include "treemd/core/ai/AiTools.hpp"

#include <algorithm>

#include "treemd/core/Markdown.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::ai::tools
{
    using namespace treemd::core::utils;
    std::string quotedList(const std::vector<std::string>& names)
    {
        std::string text;
        for (std::size_t i = 0; i < names.size(); ++i)
            text += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + ("'" + names[i] + "'");
        return text;
    }

    std::string shortened(const std::string& text)
    {
        std::size_t end = std::min<std::size_t>(text.size(), 80);
        while (end < text.size() && end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
            --end; // not within a letter
        return text.substr(0, end) + (end < text.size() ? "…" : "");
    }

    std::string dump(const json& value) { return value.dump(-1, ' ', false, json::error_handler_t::replace); }

    json bodyOf(const api::Response& response)
    {
        json body = json::parse(response.body, nullptr, false);
        if (response.status >= 200 && response.status < 300)
            return body;
        std::string text = "The request failed (" + std::to_string(response.status) + ").";
        if (body.is_object() && body.contains("error") && body["error"].is_object())
            text = body["error"].value("message", text);
        throw Problem(text);
    }
    json get(const Ask& ask, const std::string& path, std::map<std::string, std::string> query)
    {
        api::Request request;
        request.path = path;
        request.query = std::move(query);
        return bodyOf(ask(request));
    }
    Seen getNote(const Ask& ask, const std::string& id)
    {
        if (!isUuid(id))
            throw Problem("'" + id + "' is no id of a note.");
        api::Request request;
        request.path = "/notes/" + id;
        const auto response = ask(request);
        return {bodyOf(response), response.revision};
    }
    /// Sends a change; the answer and the revision after it.
    Seen change(const Ask& ask, const std::string& method, const std::string& path, const json& body, const std::string& revision)
    {
        api::Request request;
        request.method = method;
        request.path = path;
        if (!body.is_null())
            request.body = dump(body);
        request.ifMatch = revision;
        const auto response = ask(request);
        return {bodyOf(response), response.revision};
    }

    Seen Sight::see(const std::string& id) const
    {
        Seen seen = getNote(ask, id);
        if (!has(seen.note))
            throw Problem("This note is in a tree that the user has not opened to you.");
        if (seen.note.at("trashed").get<bool>())
            throw Problem("This note is in the trash.");
        return seen;
    }
    json Sight::seeTree(const std::string& id) const
    {
        const json trees = get(ask, "/trees").at("trees");
        for (const auto& each : trees)
            if (each.at("id") == foldCase(id) && (tree.empty() || each.at("id") == tree))
                return each;
        throw Problem("There is no such tree, or the user has not opened it to you.");
    }
    std::map<std::string, std::string> Sight::only(std::map<std::string, std::string> query) const
    {
        if (!tree.empty())
            query["tree"] = tree;
        return query;
    }

    std::string contentOf(const json& note)
    {
        if (!note.at("content").is_string())
            throw Problem("The note '" + note.at("title").get<std::string>() + "' is encrypted, and its text is not shown to you.");
        return note.at("content").get<std::string>();
    }
    void requireChangeable(const json& note)
    {
        (void)contentOf(note);
        if (note.at("protected").get<bool>())
            throw Problem("The note '" + note.at("title").get<std::string>() + "' is protected. It cannot be changed.");
    }

    std::string textOf(const json& value, const char* key) { return value.at(key).get<std::string>(); }
    bool isThere(const json& input, const char* key) { return input.contains(key) && !input[key].is_null(); }
    std::string text(const json& input, const char* key)
    {
        if (!input.contains(key) || !input[key].is_string() || trim(input[key].get<std::string>()).empty())
            throw Problem(std::string("'") + key + "' has to be a text that is not empty.");
        return input[key].get<std::string>();
    }
    std::string textOr(const json& input, const char* key) { return isThere(input, key) ? text(input, key) : std::string(); }
    std::size_t numberOf(const json& input, const char* key, std::int64_t least)
    {
        if (!input.contains(key) || !input[key].is_number_integer() || input[key].get<std::int64_t>() < least)
            throw Problem(std::string("'") + key + "' has to be a number from " + std::to_string(least) + ".");
        return static_cast<std::size_t>(input[key].get<std::int64_t>());
    }
    std::vector<std::string> texts(const json& input, const char* key)
    {
        std::vector<std::string> result;
        if (!input.contains(key) || input[key].is_null())
            return result;
        if (!input[key].is_array())
            throw Problem(std::string("'") + key + "' has to be a list of texts.");
        for (const auto& each : input[key])
        {
            if (!each.is_string() || trim(each.get<std::string>()).empty())
                throw Problem(std::string("'") + key + "' has to be a list of texts that are not empty.");
            result.push_back(trim(each.get<std::string>()));
        }
        return result;
    }
    const json& list(const json& input, const char* key)
    {
        if (!input.contains(key) || !input[key].is_array() || input[key].empty())
            throw Problem(std::string("'") + key + "' has to be a list that is not empty.");
        for (const auto& each : input[key])
            if (!each.is_object())
                throw Problem(std::string("'") + key + "' has to be a list of objects.");
        return input[key];
    }

    std::vector<std::string> linesOf(const std::string& text) { return split(text, '\n'); }

    namespace
    {
        void collectPictures(const std::vector<md::Span>& spans, std::set<std::string>& found)
        {
            for (const auto& span : spans)
            {
                if (span.kind == md::SpanKind::Image && !startsWith(span.target, "attachment:") && (span.target.find(':') != std::string::npos || startsWith(span.target, "//")))
                    found.insert(span.target);
                collectPictures(span.children, found);
            }
        }
        void collectPictures(const md::Block& block, std::set<std::string>& found)
        {
            collectPictures(block.spans, found);
            for (const auto& child : block.children)
                collectPictures(child, found);
        }
    }
    /// The addresses of the pictures of a text that are not in the vault.
    std::set<std::string> outerPictures(const std::string& markdown)
    {
        std::set<std::string> found;
        collectPictures(md::parse(markdown), found);
        return found;
    }
    /// A new text must not load anything from the web that the one before did not.
    void requireNoNewPictures(const std::string& before, const std::string& after)
    {
        const auto known = outerPictures(before);
        for (const auto& each : outerPictures(after))
            if (!known.contains(each))
                throw Problem("A proposal must not bring in a new picture from the web (" + each + "). Write a link instead.");
    }

    static std::size_t onlyPlace(const std::string& content, const std::string& passage)
    {
        const auto at = content.find(passage);
        if (passage.empty() || at == std::string::npos)
            throw Problem("The passage '" + shortened(passage) + "' is not in the text of the note, or not exactly so.");
        if (content.find(passage, at + 1) != std::string::npos)
            throw Problem("The passage '" + shortened(passage) + "' is more than once in the text. Take more of what is around it.");
        return at;
    }

    /// The text with the passages replaced, @p afterOf telling by what. They must not overlap.
    std::string replaced(const std::string& content, const std::vector<Proposal::Passage>& passages, const std::function<std::string(std::size_t)>& afterOf)
    {
        std::vector<std::pair<std::size_t, std::size_t>> places; // where, and which one
        for (std::size_t i = 0; i < passages.size(); ++i)
            places.emplace_back(onlyPlace(content, passages[i].before), i);
        std::ranges::sort(places);
        std::string result;
        std::size_t from = 0;
        for (const auto& [at, which] : places)
        {
            if (at < from)
                throw Problem("Two of the passages overlap.");
            result += content.substr(from, at - from) + afterOf(which);
            from = at + passages[which].before.size();
        }
        return result + content.substr(from);
    }

    /// A passage that becomes a note: without a heading that says the same as the title, and without empty lines around.
    std::string asNote(const std::string& passage, const std::string& title)
    {
        std::string content = trim(passage);
        const auto end = std::min(content.find('\n'), content.size());
        const auto headings = md::outline(md::parse(content.substr(0, end)));
        if (headings.size() == 1 && foldCase(linkableHeading(headings[0].text)) == foldCase(linkableHeading(title)))
            content = trim(content.substr(end));
        return content.empty() ? content : content + "\n";
    }
    /// The empty lines at the end of a passage stay where it was.
    std::string linkLine(const std::string& passage, const std::string& link)
    {
        const auto end = passage.find_last_not_of(" \t\r\n");
        return link + (end == std::string::npos ? std::string() : passage.substr(end + 1));
    }

    std::string parentOf(const json& note) { return note.at("parent").is_string() ? note.at("parent").get<std::string>() : std::string(); }
    /// All notes that are below one, at any depth.
    std::vector<json> notesBelow(const Ask& ask, const json& note)
    {
        std::map<std::string, std::vector<json>> children;
        const json all = get(ask, "/trees/" + note.at("tree").get<std::string>() + "/notes").at("notes");
        for (const auto& each : all)
            children[parentOf(each)].push_back(each);
        std::vector<json> found = children[note.at("id").get<std::string>()];
        for (std::size_t i = 0; i < found.size(); ++i)
        {
            const auto more = children[found[i].at("id").get<std::string>()];
            found.insert(found.end(), more.begin(), more.end());
        }
        return found;
    }
    /// Which one it is among those beside it, from 0.
    std::size_t positionOf(const Ask& ask, const json& note)
    {
        std::size_t position = 0;
        const json all = get(ask, "/trees/" + note.at("tree").get<std::string>() + "/notes").at("notes");
        for (const auto& each : all)
        {
            if (each.at("id") == note.at("id"))
                break;
            position += each.at("parent") == note.at("parent") ? 1 : 0;
        }
        return position;
    }
    Pairs propertiesOf(const json& note)
    {
        Pairs found;
        for (const auto& [key, value] : note.at("properties").items())
            found.emplace_back(key, value.get<std::string>());
        return found;
    }
    json objectOf(const Pairs& properties)
    {
        json result = json::object();
        for (const auto& [key, value] : properties)
            result[key] = value;
        return result;
    }
    /// The properties of a note with those that are set and without those that are removed.
    Pairs changed(Pairs present, const Proposal& proposal)
    {
        for (const auto& key : proposal.remove)
            std::erase_if(present, [&](const auto& each) { return foldCase(each.first) == foldCase(key); });
        for (const auto& [key, value] : proposal.properties)
            if (const auto known = std::ranges::find_if(present, [&](const auto& each) { return foldCase(each.first) == foldCase(key); }); known != present.end())
                known->second = value;
            else
                present.emplace_back(key, value);
        return present;
    }

}
