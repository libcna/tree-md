#include <clocale>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#ifdef TREEMD_HAS_SDL3
#include <SDL3/SDL_messagebox.h>
#endif
#endif

#include "core/AiAgent.hpp"
#include "core/Inbox.hpp"
#include "core/Util.hpp"
#include "ui/App.hpp"
#include "ui/CaptureApp.hpp"
#ifdef __EMSCRIPTEN__
#include "browser/Browser.hpp"
#endif

int main(int argc, char** argv)
{
#ifndef _WIN32
    // X11 gets the title of the window through the locale of the program. In the "C" locale, where every program begins,
    // a title with other letters than those of ASCII is refused.
    if (std::setlocale(LC_CTYPE, "") == nullptr || std::string_view(std::setlocale(LC_CTYPE, nullptr)) == "C")
        std::setlocale(LC_CTYPE, "C.UTF-8");
#endif
    if (argc > 1 && std::string_view(argv[1]).starts_with('-'))
    {
        const std::string_view option = argv[1];
        if (option == "--version")
        {
            std::cout << "tree-md " << treemd::appVersion() << '\n';
            return 0;
        }
        if (option == treemd::ai::TOOLS_OPTION && argc == 3)
        {
            // Claude Code has started this, for a conversation in the Tree MD that runs already.
#ifdef _WIN32
            _setmode(_fileno(stdin), _O_BINARY);
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            treemd::ai::serveTools(argv[2], std::cin, std::cout);
            return 0;
        }
        if (option == "--capture")
        {
            if (argc == 2)
                return cnaui::application::Application::launch<treemd::ui::CaptureApp>(1, argv);
            // The words of the command line, or all that comes in.
            std::string text;
            if (argc == 3 && std::string_view(argv[2]) == "-")
                // One letter more than a note may have is enough to be told so.
                for (char part[65536]; text.size() <= treemd::MOST_INBOX_BYTES && (std::cin.read(part, sizeof part), std::cin.gcount() > 0);)
                    text.append(part, static_cast<std::size_t>(std::cin.gcount()));
            else
                for (int i = 2; i < argc; ++i)
                    text += (i == 2 ? "" : " ") + std::string(argv[i]);
            try
            {
                treemd::leaveForInbox(treemd::ui::CaptureApp::vaultDirectory(), text);
                return 0;
            }
            catch (const std::exception& error)
            {
                std::cerr << "tree-md: " << error.what() << '\n';
                return 1;
            }
        }
        const bool help = option == "--help" || option == "-h";
        (help ? std::cout : std::cerr) << "usage: tree-md [directory of a vault]\n       tree-md --capture [text | -]   a quick note for the Inbox\n"
                                           "       tree-md --version\n";
        return help ? 0 : 2; // not a vault with the name of a mistyped option
    }
    try
    {
        const int code = cnaui::application::Application::launch<treemd::ui::App>(argc, argv);
#ifdef __EMSCRIPTEN__
        treemd::browser::ended();
#endif
        return code;
    }
    catch (const std::exception& error)
    {
        std::cerr << "tree-md: " << error.what() << '\n';
#if defined(_WIN32) && defined(TREEMD_HAS_SDL3)
        // Nobody sees the line above there: a program with a window has no console.
        std::string text = std::string("Tree MD cannot go on.\n\n") + error.what();
        if (text.contains("graphics device"))
            text += "\n\nTree MD draws with OpenGL 3.3. A newer driver of the graphics card may help; in a virtual machine or over a remote desktop there may be none.";
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Tree MD", text.c_str(), nullptr);
#endif
        return 1;
    }
}
