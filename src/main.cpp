#include <clocale>
#include <iostream>
#include <string_view>

#include "core/Inbox.hpp"
#include "core/Util.hpp"
#include "ui/App.hpp"
#include "ui/CaptureApp.hpp"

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
    return cnaui::application::Application::launch<treemd::ui::App>(argc, argv);
}
