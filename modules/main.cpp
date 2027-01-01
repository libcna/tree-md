#include <clocale>
#include <exception>
#include <iostream>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

#include <QApplication>

#include "treemd/core/ai/AiAgent.hpp"
#include "treemd/core/Inbox.hpp"
#include "treemd/core/utils/Utils.hpp"
#include "treemd/ui/App.hpp"
#include "treemd/ui/CaptureWindow.hpp"

namespace
{
    /// Runs the program with a window that @p open makes and shows.
    template <typename Open>
    int run(int argc, char** argv, Open open)
    {
        QApplication application(argc, argv);
        QApplication::setApplicationName("tree-md");
        QApplication::setApplicationVersion(QString::fromStdString(treemd::core::utils::appVersion()));
        QApplication::setDesktopFileName("tree-md");
        // Qt takes over the locale of the system, but numbers are written with a point here.
        std::setlocale(LC_NUMERIC, "C");
        return open();
    }
}

int main(int argc, char** argv)
{
    if (argc > 1 && std::string_view(argv[1]).starts_with('-'))
    {
        const std::string_view option = argv[1];
        if (option == "--version")
        {
            std::cout << "tree-md " << treemd::core::utils::appVersion() << '\n';
            return 0;
        }
        if (option == treemd::core::ai::TOOLS_OPTION && argc == 3)
        {
            // Claude Code has started this, for a conversation in the Tree MD that runs already.
#ifdef _WIN32
            _setmode(_fileno(stdin), _O_BINARY);
            _setmode(_fileno(stdout), _O_BINARY);
#endif
            treemd::core::ai::serveTools(argv[2], std::cin, std::cout);
            return 0;
        }
        if (option == "--capture")
        {
            if (argc == 2)
                return run(argc, argv, [] {
                    treemd::ui::applyTheme(treemd::core::Settings::read(treemd::core::AppConfig()));
                    treemd::ui::CaptureWindow window;
                    window.show();
                    return QApplication::exec();
                });
            // The words of the command line, or all that comes in.
            std::string text;
            if (argc == 3 && std::string_view(argv[2]) == "-")
                // One letter more than a note may have is enough to be told so.
                for (char part[65536]; text.size() <= treemd::core::MOST_INBOX_BYTES && (std::cin.read(part, sizeof part), std::cin.gcount() > 0);)
                    text.append(part, static_cast<std::size_t>(std::cin.gcount()));
            else
                for (int i = 2; i < argc; ++i)
                    text += (i == 2 ? "" : " ") + std::string(argv[i]);
            try
            {
                treemd::core::leaveForInbox(treemd::ui::CaptureWindow::vaultDirectory(), text);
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
    // As it was given: its name need not be UTF-8, and QApplication::arguments() would make another one of it.
    const auto directory = argc > 1 ? std::optional(std::filesystem::path(argv[1])) : std::nullopt;
    try
    {
        const int code = run(argc, argv, [&] {
            QApplication::setQuitOnLastWindowClosed(false); // the window says when it is over
            treemd::ui::App window;
            window.start(directory);
            const int ended = QApplication::exec();
            window.stop();
            return ended;
        });
        return code;
    }
    catch (const std::exception& error)
    {
        std::cerr << "tree-md: " << error.what() << '\n';
#ifdef _WIN32
        // Nobody sees the line above there: a program with a window has no console.
        const std::wstring text = L"Tree MD cannot go on.\n\n" + QString::fromStdString(error.what()).toStdWString();
        MessageBoxW(nullptr, text.c_str(), L"Tree MD", MB_OK | MB_ICONERROR);
#endif
        return 1;
    }
}
