#include "core/Settings.hpp"

#include <algorithm>
#include <charconv>

#include "core/Vault.hpp"

namespace treemd
{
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
    }

    Settings Settings::read(const AppConfig& config)
    {
        Settings settings;
        for (std::size_t i = 0; i < 6; ++i)
            if (const std::string color = config.get("heading." + std::to_string(i + 1) + ".color"); isColor(color))
                settings.headingColors[i] = color;
        settings.editorFontSize = number(config.get("editor.font.size"), settings.editorFontSize, 8, 40);
        settings.previewFontSize = number(config.get("preview.font.size"), settings.previewFontSize, 8, 40);
        return settings;
    }

    void Settings::write(AppConfig& config) const
    {
        for (std::size_t i = 0; i < 6; ++i)
            config.set("heading." + std::to_string(i + 1) + ".color", headingColors[i]);
        config.set("editor.font.size", std::to_string(editorFontSize));
        config.set("preview.font.size", std::to_string(previewFontSize));
    }
}
