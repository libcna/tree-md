#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// What Tree MD needs of the browser when it is a page. The files of the vault are in the memory of the page, and
// packaging/browser/page.html keeps a copy of them in the storage of the browser.
namespace treemd::browser
{
    /// Asks the user for files of their computer and waits. They are put into a folder of their own, which is empty if none was
    /// chosen. Who asks removes it: all files of the page are in its memory.
    [[nodiscard]] std::filesystem::path upload();
    /// The folders that hold nothing but the copies of these files, for those that were dropped or pasted. The clipboard forgets
    /// the ones that were pasted.
    [[nodiscard]] std::vector<std::filesystem::path> copiesOf(const std::vector<std::filesystem::path>& files);
    /// Lets the user save a file, or a folder as an archive. The page needs neither of them afterwards.
    void download(const std::filesystem::path& path);
    /// An empty folder for something that is downloaded afterwards. Who asks removes it.
    [[nodiscard]] std::filesystem::path folderToDownload();
    /// Tells the page that the program has ended.
    void ended();
    /// Opens a page of the web beside this one.
    void open(const std::string& address);
    /// How much room the page has for the window, in its pixels.
    [[nodiscard]] std::pair<double, double> pageSize();
    /// Writes a text to the clipboard of the system.
    void copy(const std::string& text);

    struct Request
    {
        std::string method = "GET", address;
        std::vector<std::string> headers; ///< "name: value"
        std::string body;
    };
    /// Asks a server without waiting. @p piece gets what comes, as it comes, and the status; false ends the request.
    /// @p done gets the status and, if there is no answer, why; it is always called.
    void fetch(const Request& request, std::function<bool(long status, std::string_view piece)> piece, std::function<void(long status, const std::string& error, double retryAfter)> done);
    /// Calls it after some time.
    void after(int milliseconds, std::function<void()> action);
}
