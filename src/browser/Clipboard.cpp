// The clipboard of the system, which a page is only told of when the user pastes. See packaging/browser/page.html.
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#include <SDL3/SDL_clipboard.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_stdinc.h>
#include <emscripten.h>

#include "browser/Browser.hpp"
#include "browser/Clipboard.hpp"
#include "core/Util.hpp"

namespace
{
    std::map<std::string, std::string> parts, coming; ///< by their types
    std::vector<std::filesystem::path> pasted;        ///< folders with copies of files
    bool isOurs = false;                             ///< the change comes from the system and does not go back there

    const void* provide(void*, const char* type, std::size_t* size)
    {
        const auto found = type != nullptr ? parts.find(type) : parts.end();
        *size = found != parts.end() ? found->second.size() : 0;
        return found != parts.end() ? found->second.data() : nullptr;
    }

    void removePasted()
    {
        std::error_code error;
        for (const auto& folder : pasted)
            std::filesystem::remove_all(folder, error);
        pasted.clear();
    }

    bool SDLCALL watch(void*, SDL_Event* event)
    {
        if (event->type == SDL_EVENT_CLIPBOARD_UPDATE && !isOurs)
            removePasted(); // something else was copied
        if (event->type != SDL_EVENT_CLIPBOARD_UPDATE || isOurs || !SDL_HasClipboardText())
            return true;
        char* const text = SDL_GetClipboardText();
        treemd::browser::copy(text);
        SDL_free(text);
        return true;
    }
}

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void treemd_paste_begin()
    {
        coming.clear();
        removePasted();
    }
    EMSCRIPTEN_KEEPALIVE void treemd_paste_part(const char* type, const char* name, const char* bytes, int size)
    {
        const std::string content(bytes, static_cast<std::size_t>(size));
        const bool isPicture = treemd::startsWith(type, "image/");
        if (*name == 0 || isPicture)
        {
            coming.emplace(type, content);
            return;
        }
        // Another file is attached, so it needs a place.
        const auto folder = std::filesystem::path("/tmp/upload") / treemd::newUuid();
        std::filesystem::create_directories(folder);
        pasted.push_back(folder);
        const auto file = folder / treemd::sanitizeFileName(name);
        std::ofstream(file, std::ios::binary) << content;
        std::string address = "file://";
        for (const unsigned char c : file.string())
        {
            static constexpr char digits[] = "0123456789ABCDEF";
            if (c < 128 && (std::isalnum(c) != 0 || c == '/' || c == '.' || c == '-' || c == '_'))
                address += static_cast<char>(c);
            else
                address += {'%', digits[c >> 4], digits[c & 15]};
        }
        coming["text/uri-list"] += address + "\r\n";
    }
    EMSCRIPTEN_KEEPALIVE void treemd_paste_end()
    {
        if (coming.empty())
            return;
        std::vector<const char*> types;
        isOurs = true;
        SDL_ClearClipboardData();
        parts = std::move(coming);
        for (const auto& part : parts)
            types.push_back(part.first.c_str());
        SDL_SetClipboardData(provide, nullptr, nullptr, types.data(), types.size());
        isOurs = false;
    }
}

namespace treemd::browser
{
    void shareClipboard() { SDL_AddEventWatch(watch, nullptr); }
    void forgetPasted()
    {
        if (pasted.empty())
            return;
        isOurs = true;
        SDL_ClearClipboardData();
        parts.clear();
        isOurs = false;
        pasted.clear();
    }
}
