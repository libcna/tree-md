#include "treemd/core/ApiScript.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <optional>
#include <ranges>
#include <set>
#include <stdexcept>

#include <nlohmann/json.hpp>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::api
{
    using json = nlohmann::ordered_json;
    using namespace treemd::core::utils;

    namespace
    {
        const std::set<std::string, std::less<>> METHODS{"GET", "POST", "PATCH", "DELETE"};

        std::string decoded(std::string_view text)
        {
            std::string result;
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                unsigned value = 0;
                if (text[i] == '%' && i + 2 < text.size() && std::isxdigit(static_cast<unsigned char>(text[i + 1])) != 0 && std::isxdigit(static_cast<unsigned char>(text[i + 2])) != 0)
                {
                    std::sscanf(std::string(text.substr(i + 1, 2)).c_str(), "%2x", &value);
                    result += static_cast<char>(value);
                    i += 2;
                }
                else
                    result += text[i] == '+' ? ' ' : text[i];
            }
            return result;
        }
        /// "{{" and "}}" stay as they are, because an answer may still have to be put there.
        std::string encoded(const std::string& text)
        {
            std::string result;
            for (const char c : text)
                if (std::isalnum(static_cast<unsigned char>(c)) != 0 || std::string_view("-_.~:/{}").contains(c) || static_cast<unsigned char>(c) >= 0x80)
                    result += c;
                else
                {
                    char code[4];
                    std::snprintf(code, sizeof code, "%%%02X", static_cast<unsigned>(static_cast<unsigned char>(c)));
                    result += code;
                }
            return result;
        }

        /// The part of an answer that "id" or "notes.0.id" means.
        std::optional<json> partOf(const Response& response, const std::string& way)
        {
            if (way == "etag")
                return response.revision.empty() ? std::nullopt : std::optional(json(response.revision));
            json at = json::parse(response.body, nullptr, false);
            for (const auto& step : split(way, '.'))
            {
                if (at.is_array() && !step.empty() && step.size() < 7 && std::ranges::all_of(step, [](unsigned char c) { return std::isdigit(c) != 0; }) && static_cast<std::size_t>(std::stoi(step)) < at.size())
                    at = json(at[static_cast<std::size_t>(std::stoi(step))]);
                else if (at.is_object() && at.contains(step))
                    at = json(at[step]);
                else
                    return std::nullopt;
            }
            return at;
        }

        /// Puts the answers of others into a text. In JSON a text is written as it has to be between quotation marks.
        std::string filled(const std::string& text, const std::map<std::string, Response>& answers, bool isJson)
        {
            std::string result;
            std::size_t from = 0;
            for (std::size_t begin = text.find("{{"); begin != std::string::npos; begin = text.find("{{", begin + 2))
            {
                const std::size_t end = text.find("}}", begin), point = text.find('.', begin);
                if (end == std::string::npos || point > end)
                    continue; // such as {{date}}, which is for templates
                const auto known = answers.find(trim(text.substr(begin + 2, point - begin - 2)));
                if (known == answers.end())
                    continue;
                const std::string way = trim(text.substr(point + 1, end - point - 1));
                const auto part = partOf(known->second, way);
                if (!part)
                    throw std::runtime_error("The answer of '" + known->first + "' has no '" + way + "'.");
                std::string value = part->is_string() && !isJson ? part->get<std::string>() : part->dump(-1, ' ', false, json::error_handler_t::replace);
                if (part->is_string() && isJson)
                    value = value.substr(1, value.size() - 2);
                result += text.substr(from, begin - from) + value;
                from = end + 2;
            }
            return result + text.substr(from);
        }
        Request filled(Request request, const std::map<std::string, Response>& answers)
        {
            request.path = filled(request.path, answers, false);
            for (auto& [name, value] : request.query)
                value = filled(value, answers, false);
            // Without a revision nothing would be compared, though it was asked for.
            const bool isAsked = !trim(request.ifMatch).empty();
            request.ifMatch = filled(request.ifMatch, answers, false);
            if (isAsked && (trim(request.ifMatch).empty() || trim(request.ifMatch) == "\"\""))
                throw std::runtime_error("There is no revision for 'If-Match'.");
            request.body = filled(request.body, answers, true);
            return request;
        }
    }

    void setAddress(Request& request, const std::string& address)
    {
        const std::string text = trim(address);
        const auto question = text.find('?');
        request.path = decoded(text.substr(0, question));
        if (!startsWith(request.path, "/"))
            request.path.insert(0, "/");
        request.query.clear();
        if (question != std::string::npos)
            for (const auto& part : split(text.substr(question + 1), '&'))
                if (const auto sign = part.find('='); !part.empty())
                    request.query[decoded(part.substr(0, sign))] = sign == std::string::npos ? std::string() : decoded(part.substr(sign + 1));
    }

    std::string addressOf(const Request& request)
    {
        std::string result = encoded(request.path);
        char sign = '?';
        for (const auto& [name, value] : request.query)
        {
            result += sign + encoded(name) + "=" + encoded(value);
            sign = '&';
        }
        return result;
    }

    std::vector<Step> readRequests(const std::string& text)
    {
        std::vector<Step> steps;
        enum class At
        {
            Start,  ///< the line with the method and the address is to come
            Header, ///< behind it
            Body
        } at = At::Start;
        std::string name;
        int number = 0;
        const auto finish = [&] {
            if (at != At::Start)
                steps.back().request.body = trim(steps.back().request.body);
            at = At::Start;
        };
        for (std::string line : split(text, '\n'))
        {
            ++number;
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const std::string shown = trim(line);
            if (startsWith(line, "###"))
            {
                finish();
                name = trim(line.substr(3));
                continue;
            }
            if (at == At::Start)
            {
                if (shown.empty() || shown.front() == '#' || startsWith(shown, "//"))
                    continue;
                const auto space = shown.find(' ');
                std::string method = shown.substr(0, space), address = space == std::string::npos ? std::string() : trim(shown.substr(space));
                std::ranges::transform(method, method.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                if (const auto version = address.rfind(" HTTP/"); version != std::string::npos)
                    address = trim(address.substr(0, version));
                if (!METHODS.contains(method) || address.empty())
                    throw std::runtime_error("Line " + std::to_string(number) + ": a request begins with GET, POST, PATCH or DELETE and an address, such as 'GET /trees'.");
                Step step{name, {}};
                step.request.method = method;
                setAddress(step.request, address);
                steps.push_back(std::move(step));
                name.clear();
                at = At::Header;
                continue;
            }
            if (at == At::Header)
            {
                const auto colon = shown.find(':');
                if (shown.empty())
                {
                    at = At::Body;
                    continue;
                }
                if (shown.front() != '{' && shown.front() != '[' && colon != std::string::npos)
                {
                    // Others say nothing here: it is known that the body is JSON.
                    if (foldCase(shown.substr(0, colon)) == "if-match")
                    {
                        steps.back().request.ifMatch = trim(shown.substr(colon + 1));
                        if (steps.back().request.ifMatch.empty())
                            throw std::runtime_error("Line " + std::to_string(number) + ": 'If-Match' needs the revision of a note, or '*'.");
                    }
                    continue;
                }
                if (shown.front() != '{' && shown.front() != '[')
                    throw std::runtime_error("Line " + std::to_string(number) + ": here a header such as 'If-Match: *', an empty line or the JSON is expected.");
                at = At::Body;
            }
            steps.back().request.body += line + "\n";
        }
        finish();
        return steps;
    }

    std::string written(const Request& request)
    {
        std::string result = request.method + " " + addressOf(request) + "\n";
        if (!trim(request.ifMatch).empty())
            result += "If-Match: " + trim(request.ifMatch) + "\n";
        if (!trim(request.body).empty())
            result += "\n" + trim(request.body) + "\n";
        return result;
    }

    std::vector<Outcome> run(const std::vector<Step>& steps, const std::function<Response(const Request&)>& answer)
    {
        std::map<std::string, Response> answers;
        std::vector<Outcome> outcomes;
        for (const auto& step : steps)
        {
            Outcome outcome{step.request, {}};
            try
            {
                outcome.request = filled(step.request, answers);
                outcome.response = answer(outcome.request);
            }
            catch (const std::runtime_error& error)
            {
                outcome.response = failure(400, "bad_request", error.what());
            }
            if (!step.name.empty())
                answers[step.name] = outcome.response;
            outcomes.push_back(std::move(outcome));
            if (outcomes.back().response.status >= 400)
                break;
        }
        return outcomes;
    }

    std::string described(const Response& response)
    {
        static const std::map<int, std::string> NAMES{{200, "OK"}, {201, "Created"}, {204, "Done, nothing to tell"}, {400, "Bad request"}, {403, "Forbidden"}, {404, "Not found"}, {405, "Method not allowed"},
                                                      {409, "Conflict"}, {412, "Changed meanwhile"}, {413, "Too large"}, {500, "Failed"}, {503, "Busy"}};
        const auto name = NAMES.find(response.status);
        std::string result = std::to_string(response.status) + (name == NAMES.end() ? "" : " " + name->second) + "\n";
        if (!response.revision.empty())
            result += "ETag: \"" + response.revision + "\"\n";
        if (!response.location.empty())
            result += "Location: " + response.location + "\n";
        if (!response.allow.empty())
            result += "Allow: " + response.allow + "\n";
        if (!response.fileName.empty())
            return result + "\nThe file '" + response.fileName + "': " + response.file.string() + "\n";
        if (response.body.empty())
            return result;
        const json body = json::parse(response.body, nullptr, false);
        return result + "\n" + (body.is_discarded() ? response.body : body.dump(2, ' ', false, json::error_handler_t::replace)) + "\n";
    }
}
