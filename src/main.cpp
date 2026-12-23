#include <iostream>
#include <string_view>

#include "core/Util.hpp"
#include "ui/App.hpp"

int main(int argc, char** argv)
{
    if (argc > 1 && std::string_view(argv[1]).starts_with('-'))
    {
        const std::string_view option = argv[1];
        if (option == "--version")
        {
            std::cout << "tree-md " << treemd::appVersion() << '\n';
            return 0;
        }
        const bool help = option == "--help" || option == "-h";
        (help ? std::cout : std::cerr) << "usage: tree-md [directory of a vault]\n       tree-md --version\n";
        return help ? 0 : 2; // not a vault with the name of a mistyped option
    }
    return cnaui::application::Application::launch<treemd::ui::App>(argc, argv);
}
