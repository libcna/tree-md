#include "treemd/core/Settings.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>

#include "treemd/core/ai/Ai.hpp"
#include "treemd/core/ai/AiAgent.hpp"
#include "treemd/core/Graph.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    
    namespace
    {
        bool isColor(const std::string& text)
        {
            return text.size() == 7 && text[0] == '#' && std::all_of(text.begin() + 1, text.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); });
        }

        int number(const std::string& text, int fallback, int least, int most)
        {
            int value = 0;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            return result.ec == std::errc() && result.ptr == text.data() + text.size() ? std::clamp(value, least, most) : fallback;
        }

        /// A value of several lines on one: the file has a line for each value.
        std::string escaped(const std::string& text)
        {
            std::string out;
            for (const char c : text)
                out += c == '\\' ? "\\\\" : c == '\n' ? "\\n" : std::string(1, c);
            return out;
        }
        std::string unescaped(const std::string& text)
        {
            std::string out;
            for (std::size_t i = 0; i < text.size(); ++i)
            {
                if (text[i] == '\\' && i + 1 < text.size())
                    out += text[++i] == 'n' ? '\n' : text[i];
                else
                    out += text[i];
            }
            return out;
        }
    }

    std::string Settings::effectiveAiKey() const
    {
        if (!aiKey.empty())
            return aiKey;
        const char* key = std::getenv("ANTHROPIC_API_KEY");
        return key != nullptr ? key : std::string();
    }

    bool Settings::hasClaude() const { return aiByProgram ? !ai::findAgent(aiProgram).empty() : !effectiveAiKey().empty(); }

    void Settings::address(ai::Request& request) const
    {
        if (aiByProgram)
            request.program = ai::findAgent(aiProgram);
        else
            request.apiKey = effectiveAiKey();
    }

    void Settings::remember(std::vector<std::string>& list, const std::string& instruction)
    {
        std::erase(list, instruction);
        list.insert(list.begin(), instruction);
        if (list.size() > 10)
            list.resize(10);
    }

    Settings Settings::read(const AppConfig& config)
    {
        Settings settings;
        for (std::size_t i = 0; i < 6; ++i)
            if (const std::string color = config.get("heading." + std::to_string(i + 1) + ".color"); isColor(color))
                settings.headingColors[i] = color;
        for (std::size_t i = 0; i < 6; ++i)
            if (const std::string color = config.get("heading." + std::to_string(i + 1) + ".color.dark"); isColor(color))
                settings.darkHeadingColors[i] = color;
        settings.dark = config.get("look") == "dark";
        settings.sound = config.get("sound") != "off";
        settings.notifications = config.get("notifications") != "off";
        settings.scale = number(config.get("scale"), settings.scale, 70, 300);
        settings.editorFontSize = number(config.get("editor.font.size"), settings.editorFontSize, 8, 40);
        settings.previewFontSize = number(config.get("preview.font.size"), settings.previewFontSize, 8, 40);
        settings.historyMinutes = number(config.get("history.minutes"), settings.historyMinutes, 0, 24 * 60);
        settings.historyCount = number(config.get("history.count"), settings.historyCount, 0, 1000);
        settings.backupDays = number(config.get("backup.days"), settings.backupDays, 0, 365);
        settings.backupKeep = number(config.get("backup.keep"), settings.backupKeep, 1, 1000);
        settings.backupFolder = config.get("backup.folder");
        settings.webPictures = config.get("web.pictures") != "off";
        settings.updates = config.get("updates") == "on";
        settings.updatesChecked = number(config.get("updates.checked"), 0, 0, 1'000'000);
        settings.lockMinutes = number(config.get("lock.minutes"), settings.lockMinutes, 0, 1440);
        // Only another list than the usual one is kept, so that later versions can improve that.
        if (const std::string runners = config.get("runners"); !runners.empty())
            settings.runners = code::readRunners(unescaped(runners));
        if (const std::string languages = config.get("spelling", "?"); languages != "?")
        {
            settings.spelling.clear();
            for (const auto& language : split(languages, ','))
                if (!trim(language).empty())
                    settings.spelling.push_back(trim(language));
        }
        settings.graphParents = config.get("graph.parents") == "on";
        settings.graphScope = config.get("graph.scope") == "all" ? 1 : config.get("graph.scope") == "around" ? 2 : 0;
        settings.graphDepth = number(config.get("graph.depth"), GraphWish::USUAL_DEPTH, 1, GraphWish::MOST_DEPTH);
        settings.aiByProgram = config.get("ai.by") == "program";
        settings.aiProgram = config.get("ai.program");
        settings.aiKey = config.get("ai.key");
        if (const std::string model = config.get("ai.model"); !model.empty())
            settings.aiModel = model;
        if (const std::string effort = config.get("ai.effort"); std::ranges::find(ai::EFFORTS, effort) != std::end(ai::EFFORTS))
            settings.aiEffort = effort;
        settings.aiCorrectionPrompt = unescaped(config.get("ai.correction"));
        for (int i = 1; i <= 10; ++i)
        {
            if (const std::string instruction = unescaped(config.get("ai.instruction." + std::to_string(i))); !instruction.empty())
                settings.aiInstructions.push_back(instruction);
            if (const std::string instruction = unescaped(config.get("ai.new." + std::to_string(i))); !instruction.empty())
                settings.aiNewTexts.push_back(instruction);
        }
        settings.aiReadsNote = config.get("ai.reads.note") == "on";
        return settings;
    }

    void Settings::write(AppConfig& config) const
    {
        for (std::size_t i = 0; i < 6; ++i)
            config.set("heading." + std::to_string(i + 1) + ".color", headingColors[i]);
        for (std::size_t i = 0; i < 6; ++i)
            config.set("heading." + std::to_string(i + 1) + ".color.dark", darkHeadingColors[i]);
        config.set("look", dark ? "dark" : "light");
        config.set("sound", sound ? "on" : "off");
        config.set("notifications", notifications ? "on" : "off");
        config.set("scale", std::to_string(scale));
        config.set("editor.font.size", std::to_string(editorFontSize));
        config.set("preview.font.size", std::to_string(previewFontSize));
        config.set("history.minutes", std::to_string(historyMinutes));
        config.set("history.count", std::to_string(historyCount));
        config.set("backup.days", std::to_string(backupDays));
        config.set("backup.keep", std::to_string(backupKeep));
        config.set("backup.folder", backupFolder);
        config.set("web.pictures", webPictures ? "on" : "off");
        config.set("updates", updates ? "on" : "off");
        config.set("updates.checked", std::to_string(updatesChecked));
        config.set("lock.minutes", std::to_string(lockMinutes));
        config.set("runners", runners == code::defaultRunners() ? std::string() : runners.empty() ? "-" : escaped(code::writeRunners(runners)));
        config.set("spelling", join(spelling, ","));
        config.set("graph.parents", graphParents ? "on" : "off");
        config.set("graph.scope", graphScope == 1 ? "all" : graphScope == 2 ? "around" : "tree");
        config.set("graph.depth", std::to_string(graphDepth));
        config.set("ai.by", aiByProgram ? "program" : "api");
        config.set("ai.program", aiProgram);
        config.set("ai.key", aiKey);
        config.set("ai.model", aiModel);
        config.set("ai.effort", aiEffort);
        config.set("ai.correction", escaped(aiCorrectionPrompt));
        for (std::size_t i = 0; i < 10; ++i)
        {
            config.set("ai.instruction." + std::to_string(i + 1), i < aiInstructions.size() ? escaped(aiInstructions[i]) : std::string());
            config.set("ai.new." + std::to_string(i + 1), i < aiNewTexts.size() ? escaped(aiNewTexts[i]) : std::string());
        }
        config.set("ai.reads.note", aiReadsNote ? "on" : "off");
    }

    void Settings::forgetServer(AppConfig& config)
    {
        config.remove("api");
        config.remove("api.port");
        for (int i = 1; i <= 20; ++i)
            config.remove("api.token." + std::to_string(i));
    }
}
