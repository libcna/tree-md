#include "treemd/core/ai/AiAgent.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <istream>
#include <iterator>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <thread>

#include <nlohmann/json.hpp>

#include "treemd/core/Platform.hpp"
#include "treemd/core/Process.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::ai
{
    using json = nlohmann::ordered_json;
    using namespace std::chrono_literals;
    using namespace treemd::core::utils;

    namespace
    {
        constexpr const char* SERVER = "notes"; ///< the tools are "mcp__notes__…" for Claude
        constexpr const char* CALL = "call-";
        constexpr const char* ANSWER = "answer-";

        std::string dump(const json& value) { return value.dump(-1, ' ', false, json::error_handler_t::replace); }

        std::optional<std::string> contentOf(const std::filesystem::path& file)
        {
            std::ifstream in(file, std::ios::binary);
            if (!in)
                return std::nullopt;
            return std::string(std::istreambuf_iterator<char>(in), {});
        }
        void write(const std::filesystem::path& file, const std::string& content)
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << content;
            out.close();
            if (!out)
                throw std::runtime_error("The file '" + file.string() + "' cannot be written.");
        }
        /// The other side finds the whole file or none.
        /// Tries it again for some seconds: on Windows a file that has just been written may be held for a moment, for example by a
        /// program that looks for viruses.
        bool patiently(const std::function<bool()>& action)
        {
            for (int i = 0; i < 250; ++i)
            {
                if (action())
                    return true;
                std::this_thread::sleep_for(20ms);
            }
            return false;
        }
        void writeAtOnce(const std::filesystem::path& file, const std::string& content)
        {
            auto part = file;
            part += ".part";
            write(part, content);
            std::error_code error;
            if (!patiently([&] { return std::filesystem::rename(part, file, error), !error; }))
                throw std::runtime_error("The file '" + file.string() + "' cannot be written.");
        }
        /// Reads what writeAtOnce() has written, which is never empty, and removes the file. Empty if it cannot be read.
        std::string take(const std::filesystem::path& file)
        {
            std::string content;
            (void)patiently([&] { return !(content = contentOf(file).value_or("")).empty(); });
            std::error_code error;
            (void)patiently([&] { return std::filesystem::remove(file, error), !error; });
            return content;
        }

        /// A directory that only this user can look into, for as long as the program runs.
        class Folder
        {
        public:
            Folder() : path_(std::filesystem::temp_directory_path() / ("tree-md-claude-" + newUuid()))
            {
                std::filesystem::create_directory(path_);
                std::filesystem::permissions(path_, std::filesystem::perms::owner_all);
            }
            ~Folder()
            {
                // On Windows a file may be held for a moment after the program has ended.
                std::error_code error;
                for (int i = 0; i < 20 && (std::filesystem::remove_all(path_, error), error); ++i)
                    std::this_thread::sleep_for(50ms);
            }
            Folder(const Folder&) = delete;
            Folder& operator=(const Folder&) = delete;
            [[nodiscard]] std::filesystem::path operator/(const std::string& name) const { return path_ / name; }
            [[nodiscard]] const std::filesystem::path& path() const { return path_; }

        private:
            std::filesystem::path path_;
        };

        std::string textOf(const json& object, const char* key)
        {
            const auto found = object.is_object() ? object.find(key) : object.end();
            return object.is_object() && found != object.end() && found->is_string() ? found->get<std::string>() : std::string();
        }

        /// What the program writes: a line of JSON for each thing that happens, among them the events of the API.
        class Reader
        {
        public:
            void feed(const std::string& piece)
            {
                line_ += piece;
                std::size_t begin = 0;
                for (std::size_t end = 0; (end = line_.find('\n', begin)) != std::string::npos; begin = end + 1)
                    take(line_.substr(begin, end - begin));
                line_.erase(0, begin);
            }
            [[nodiscard]] int turn() const { return turn_; }
            [[nodiscard]] std::string text() const { return kept_ + reader_.text(); }
            [[nodiscard]] bool hasResult() const { return !result_.is_null(); }

            [[nodiscard]] Result finish(bool conversation, const std::string& errors) const
            {
                Result result = outcome(conversation, errors);
                result.usage = usage();
                return result;
            }

        private:
            void take(const std::string& line)
            {
                const json message = json::parse(line, nullptr, false);
                if (!message.is_object())
                {
                    if (!trim(line).empty())
                        other_ = trim(line);
                    return;
                }
                const std::string type = textOf(message, "type");
                if (type == "system" && textOf(message, "subtype") == "init")
                    keySource_ = textOf(message, "apiKeySource");
                else if (type == "result")
                    result_ = message;
                else if (type == "stream_event" && message.contains("event") && message["event"].is_object())
                {
                    const json& event = message["event"];
                    if (textOf(event, "type") == "message_start")
                    {
                        // An answer that has become too long is written on in a next one.
                        kept_ = stopped_ == "max_tokens" ? text() : std::string();
                        stopped_.clear();
                        reader_ = EventReader(true);
                        ++turn_;
                    }
                    else if (event.contains("delta"))
                        if (const std::string reason = textOf(event["delta"], "stop_reason"); !reason.empty())
                            stopped_ = reason;
                    reader_.feed("data: " + dump(event) + "\n\n");
                }
            }

            [[nodiscard]] Usage usage() const
            {
                Usage usage;
                if (!result_.is_object() || !result_.contains("modelUsage") || !result_["modelUsage"].is_object())
                    return usage;
                for (const auto& [name, counts] : result_["modelUsage"].items())
                {
                    const auto count = [&counts](const char* key) { return counts.is_object() && counts.contains(key) && counts[key].is_number_integer() ? counts[key].get<std::int64_t>() : 0; };
                    Usage::Attempt attempt;
                    attempt.model = name.substr(0, name.find('[')); // "claude-…[1m]"
                    attempt.input = count("inputTokens");
                    attempt.output = count("outputTokens");
                    attempt.cacheWritten = count("cacheCreationInputTokens");
                    attempt.cacheRead = count("cacheReadInputTokens");
                    // Who has signed in with an account of the Console pays for each use, and is told so.
                    attempt.byPlan = keySource_.empty() || keySource_ == "none";
                    usage.attempts.push_back(attempt);
                }
                return usage;
            }

            [[nodiscard]] Result outcome(bool conversation, const std::string& errors) const
            {
                if (!hasResult())
                {
                    const std::string said = trim(errors).empty() ? other_ : trim(errors);
                    return {{}, "Claude Code has ended without an answer" + (said.empty() ? std::string(".") : ": " + said.substr(0, 500)) +
                                    (said.find("unknown option") != std::string::npos ? "\nThis version of it may be too old. 'claude update' in a terminal gets the newest one." : ""), {}};
                }
                if (textOf(result_, "subtype") == "error_max_turns")
                    return {{}, "Claude has looked at the notes many times without coming to an answer. Ask something narrower.", {}};
                std::string answer = textOf(result_, "result");
                if (result_.contains("is_error") && result_["is_error"] == true)
                {
                    if (answer.empty() && result_.contains("errors") && result_["errors"].is_array())
                        for (const auto& each : result_["errors"])
                            if (each.is_string())
                                answer += (answer.empty() ? "" : " ") + each.get<std::string>();
                    if (answer.find("/login") != std::string::npos)
                        return {{}, "Claude Code is not signed in. Start 'claude' in a terminal and sign in with your Claude plan, then try it again.\nIt says: " + answer, {}};
                    return {{}, "Claude Code says: " + (answer.empty() ? "an error without a name" : answer), {}};
                }
                if (textOf(result_, "stop_reason") == "refusal")
                    return {{}, "Claude has declined to do this.", {}};
                if (!trim(text()).empty())
                    answer = text();
                if (conversation)
                    return {answer, {}, {}, dump(json::array({{{"type", "text"}, {"text", answer}}})), false};
                const auto found = resultIn(answer);
                if (!found || trim(*found).empty())
                    return {{}, "Claude has not given a usable result. Try it again, or choose another model or a higher effort in the settings.", {}};
                return {*found, {}, {}};
            }

            std::string line_, other_, kept_, stopped_, keySource_;
            EventReader reader_{true};
            json result_;
            int turn_ = 0;
        };

        /// The tools as the protocol describes them. The program would put a long answer into a file, which Claude cannot read here.
        json protocolTools(const std::string& tools)
        {
            json list = json::array();
            const json given = json::parse(tools);
            for (const auto& tool : given)
                list.push_back({{"name", tool.at("name")}, {"description", tool.at("description")}, {"inputSchema", tool.at("input_schema")}, {"_meta", {{"anthropic/maxResultSizeChars", 400'000}}}});
            return list;
        }

        /// Answers the calls that are in the directory. False if there was none.
        bool answerCalls(const std::filesystem::path& directory, int turn, const ToolUse& useTool)
        {
            std::vector<std::filesystem::path> calls;
            for (const auto& entry : std::filesystem::directory_iterator(directory))
                if (const std::string name = entry.path().filename().string(); startsWith(name, CALL) && entry.path().extension() == ".json")
                    calls.push_back(entry.path());
            std::ranges::sort(calls);
            for (const auto& file : calls)
            {
                const json call = json::parse(take(file), nullptr, false);
                const ToolAnswer answer = call.is_object() ? useTool(turn, textOf(call, "name"), dump(call.value("arguments", json::object()))) : ToolAnswer{"The call could not be read.", true};
                writeAtOnce(directory / (ANSWER + file.filename().string().substr(std::string(CALL).size())), dump({{"text", answer.text}, {"isError", answer.isError}}));
            }
            return !calls.empty();
        }

        /// It becomes a part of a command line, and may be typed by the user.
        bool isPlain(const std::string& name)
        {
            return !name.empty() && name.front() != '-' && std::ranges::all_of(name, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || std::string("-._:/@[]").find(c) != std::string::npos; });
        }
    }

    std::string findAgent(const std::string& name)
    {
        const std::string wanted = trim(name).empty() ? AGENT : trim(name);
#if defined(_WIN32)
        const std::vector<std::string> endings{".exe", ".cmd", ""};
        constexpr char SEPARATOR = ';';
#else
        const std::vector<std::string> endings{""};
        constexpr char SEPARATOR = ':';
#endif
        const auto found = [&](const std::filesystem::path& path) -> std::string {
            for (const auto& ending : endings)
            {
                auto file = path;
                file += ending;
                std::error_code error;
                const auto status = std::filesystem::status(file, error);
                if (!error && std::filesystem::is_regular_file(status) && (status.permissions() & std::filesystem::perms::owner_exec) != std::filesystem::perms::none)
                    return file.string();
            }
            return {};
        };
        if (startsWith(wanted, "~/"))
            return found(platform::home() / wanted.substr(2));
        if (wanted.find('/') != std::string::npos || wanted.find('\\') != std::string::npos)
            return std::filesystem::path(wanted).is_absolute() ? found(wanted) : std::string();
        std::vector<std::filesystem::path> places;
        for (const auto& each : split(platform::environmentPath("PATH").string(), SEPARATOR))
            if (std::filesystem::path(each).is_absolute()) // not whatever lies in the present directory
                places.emplace_back(each);
        places.push_back(platform::home() / ".local" / "bin");
#if defined(_WIN32)
        if (const auto roaming = platform::environmentPath("APPDATA"); !roaming.empty())
            places.push_back(roaming / "npm");
#else
        for (const char* each : {"/usr/local/bin", "/usr/bin", "/opt/homebrew/bin"})
            places.emplace_back(each);
        places.push_back(platform::home() / ".npm-global" / "bin");
#endif
        for (const auto& place : places)
            if (std::string file = found(place / wanted); !file.empty())
                return file;
        return {};
    }

    Result runAgent(const Request& request, const ToolUse& useTool, const std::function<void(const std::string&)>& progress, const std::atomic<bool>& cancelled)
    {
        if (!isPlain(request.model) || !isPlain(request.effort))
            return {{}, "There is no model with the name '" + request.model + "'.", {}};
        const bool conversation = !request.tools.empty();
        try
        {
            const Folder folder;
            std::filesystem::create_directory(folder / "work"); // empty: nothing there can tell Claude Code what to do
            write(folder / "system.txt", request.system);
            // No tools of its own, no settings, rules, skills and servers of the user, and nothing of it is kept as a session.
            std::vector<std::string> arguments{request.program, "-p", "--output-format", "stream-json", "--verbose", "--include-partial-messages", "--system-prompt-file", (folder / "system.txt").string(),
                                               "--tools", "", "--strict-mcp-config", "--setting-sources", "", "--disable-slash-commands", "--no-session-persistence", "--permission-mode", "dontAsk",
                                               "--model", request.model, "--effort", request.effort};
            if (conversation)
            {
                const auto self = platform::programFile();
                if (!std::filesystem::exists(self))
                    return {{}, "Another version of Tree MD was installed while this one is running. Start it anew.", {}};
                write(folder / "tools.json", dump(protocolTools(request.tools)));
                write(folder / "server.json", dump({{"mcpServers", {{SERVER, {{"type", "stdio"}, {"command", self.string()}, {"args", {TOOLS_OPTION, folder.path().string()}}, {"alwaysLoad", true}}}}}}));
                arguments.insert(arguments.end(), {"--mcp-config", (folder / "server.json").string(), "--allowedTools", std::string("mcp__") + SERVER});
                if (request.mostTurns > 0)
                    arguments.insert(arguments.end(), {"--max-turns", std::to_string(request.mostTurns)});
            }
            Process::Quiet quiet;
            quiet.errors = folder / "errors.txt";
            // With a key in the environment the program would use that, and each request would be billed. The others make it think
            // that it was started by itself, or have it leave out the sign-in.
            quiet.without = {"ANTHROPIC_API_KEY", "ANTHROPIC_AUTH_TOKEN", "CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT", "CLAUDE_CODE_SIMPLE"};
            quiet.with = {{"ENABLE_CLAUDEAI_MCP_SERVERS", "false"}, {"CLAUDE_CODE_DISABLE_ARTIFACT", "1"}, {"ENABLE_TOOL_SEARCH", "false"}, {"MAX_MCP_OUTPUT_TOKENS", "200000"}};
            if (!request.documents.empty())
                arguments.insert(arguments.begin() + 2, {"--input-format", "stream-json"});
            Process process(arguments, folder / "work", quiet);
            if (request.documents.empty())
                process.write(request.message);
            else
            {
                json content = json::parse(request.documents);
                content.push_back({{"type", "text"}, {"text", request.message}});
                process.write(dump({{"type", "user"}, {"message", {{"role", "user"}, {"content", std::move(content)}}}, {"parent_tool_use_id", nullptr}}) + "\n");
            }
            process.closeInput();

            Reader reader;
            std::string told;
            std::optional<std::chrono::steady_clock::time_point> since;
            while (true)
            {
                if (cancelled)
                    return {{}, "Cancelled.", {}}; // the program ends with the object
                const std::string piece = process.read();
                reader.feed(piece);
                if (const std::string text = conversation ? reader.text() : partOfResult(reader.text()); progress && text != told)
                {
                    told = text;
                    progress(text);
                }
                const bool wasAsked = conversation && answerCalls(folder.path(), reader.turn(), useTool);
                if (!piece.empty() || wasAsked)
                    continue;
                if (process.exitCode())
                    break;
                if (reader.hasResult())
                {
                    // It is finished, whatever else it is waiting for.
                    if (!since)
                        since = std::chrono::steady_clock::now();
                    else if (std::chrono::steady_clock::now() - *since > 5s)
                        break;
                }
                std::this_thread::sleep_for(10ms);
            }
            reader.feed("\n");
            return reader.finish(conversation, contentOf(folder / "errors.txt").value_or(""));
        }
        catch (const std::exception& error)
        {
            return {{}, std::string("Claude Code cannot be used: ") + error.what(), {}};
        }
    }

    void serveTools(const std::filesystem::path& directory, std::istream& in, std::ostream& out)
    {
        int number = 0;
        const auto use = [&](const json& call) -> json {
            const auto refused = [](const std::string& text) { return json{{"content", {{{"type", "text"}, {"text", text}}}}, {"isError", true}}; };
            try
            {
                char digits[24];
                std::snprintf(digits, sizeof digits, "%06d.json", ++number); // in the order of the calls
                writeAtOnce(directory / (CALL + std::string(digits)), dump(call));
                const auto file = directory / (ANSWER + std::string(digits));
                while (!std::filesystem::exists(file))
                {
                    if (!std::filesystem::exists(directory / "tools.json"))
                        return refused("The conversation has ended.");
                    std::this_thread::sleep_for(10ms);
                }
                const json answer = json::parse(take(file));
                return {{"content", {{{"type", "text"}, {"text", answer.at("text")}}}}, {"isError", answer.at("isError")}};
            }
            catch (const std::exception& error)
            {
                return refused(std::string("Tree MD cannot be asked: ") + error.what());
            }
        };
        for (std::string line; std::getline(in, line);)
        {
            const json request = json::parse(line, nullptr, false);
            if (!request.is_object() || !request.contains("id"))
                continue; // a notice, which gets no answer
            const std::string method = textOf(request, "method");
            const json given = request.contains("params") && request["params"].is_object() ? request["params"] : json::object();
            json answer{{"jsonrpc", "2.0"}, {"id", request["id"]}};
            if (method == "initialize")
                answer["result"] = {{"protocolVersion", given.value("protocolVersion", "2025-06-18")}, {"capabilities", {{"tools", json::object()}}}, {"serverInfo", {{"name", "tree-md"}, {"version", appVersion()}}}};
            else if (method == "ping")
                answer["result"] = json::object();
            else if (method == "tools/list")
                answer["result"] = {{"tools", json::parse(contentOf(directory / "tools.json").value_or("[]"), nullptr, false)}};
            else if (method == "tools/call")
                answer["result"] = use({{"name", textOf(given, "name")}, {"arguments", given.value("arguments", json::object())}});
            else
                answer["error"] = {{"code", -32601}, {"message", "There is no such method."}};
            out << dump(answer) << '\n' << std::flush;
        }
    }
}
