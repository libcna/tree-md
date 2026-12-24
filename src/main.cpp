#include <atomic>
#include <clocale>
#include <csignal>
#include <iostream>
#include <string_view>

#include "core/ApiServer.hpp"
#include "core/Inbox.hpp"
#include "core/Settings.hpp"
#include "core/Util.hpp"
#include "ui/App.hpp"
#include "ui/CaptureApp.hpp"

namespace
{
    std::atomic<bool> stopped = false;

    /// tree-md --serve <directory> [port]
    int serve(int argc, char** argv)
    {
        const treemd::Settings settings = treemd::Settings::read(treemd::AppConfig());
        int port = settings.apiPort;
        if (argc == 4)
        {
            const std::string text = argv[3];
            port = text.size() <= 5 && text.find_first_not_of("0123456789") == std::string::npos && !text.empty() ? std::stoi(text) : 0;
            if (port < 1024 || port > 65535)
                throw std::runtime_error("The port has to be a number from 1024 to 65535.");
        }
        for (const int signal : {SIGINT, SIGTERM})
            std::signal(signal, [](int) { stopped = true; });
        treemd::api::serve(argv[2], port, settings.apiTokens, stopped, std::cout);
        return 0;
    }

    /// tree-md --new-token <name> [write]
    int newToken(int argc, char** argv)
    {
        treemd::AppConfig config;
        treemd::Settings settings = treemd::Settings::read(config);
        settings.write(config);
        config.takeAsKnown(); // only the token is a change
        if (settings.apiTokens.size() >= static_cast<std::size_t>(treemd::Settings::MOST_TOKENS))
            throw std::runtime_error("There are too many tokens. Remove one in the settings of Tree MD.");
        const auto [token, secret] = treemd::api::newToken(argv[2], argc == 4 ? treemd::api::Access::Write : treemd::api::Access::Read);
        settings.apiTokens.push_back(token);
        settings.write(config);
        if (!config.save())
            throw std::runtime_error("The settings could not be written.");
        std::cerr << "The token is shown only this once. A Tree MD that is running knows it after its next start.\n";
        std::cout << secret << '\n';
        return 0;
    }
}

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
        const bool serves = option == "--serve" && (argc == 3 || argc == 4);
        if (serves || (option == "--new-token" && (argc == 3 || (argc == 4 && std::string_view(argv[3]) == "write"))))
            try
            {
                return serves ? serve(argc, argv) : newToken(argc, argv);
            }
            catch (const std::exception& error)
            {
                std::cerr << "tree-md: " << error.what() << '\n';
                return 1;
            }
        const bool help = option == "--help" || option == "-h";
        (help ? std::cout : std::cerr) << "usage: tree-md [directory of a vault]\n       tree-md --capture [text | -]   a quick note for the Inbox\n"
                                           "       tree-md --serve <directory of a vault> [port]   the notes for other programs (REST), without a window\n"
                                           "       tree-md --new-token <name> [write]   a token for such a program\n       tree-md --version\n";
        return help ? 0 : 2; // not a vault with the name of a mistyped option
    }
    return cnaui::application::Application::launch<treemd::ui::App>(argc, argv);
}
