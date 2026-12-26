#pragma once

#include <cstdint>
#include <ctime>
#include <filesystem>
#include <string>
#include <vector>

// What Linux and Windows do in different ways. Texts are UTF-8 on both, also those of paths: path::string() of GCC gives
// UTF-8 on Windows, too.
namespace treemd::platform
{
#if defined(__EMSCRIPTEN__)
    inline constexpr bool IN_BROWSER = true; ///< Tree MD is a page: no programs, no threads, and files that only it sees
#else
    inline constexpr bool IN_BROWSER = false;
#endif

    /// A variable of the environment; empty if it is not set.
    [[nodiscard]] std::filesystem::path environmentPath(const char* name);
    [[nodiscard]] std::filesystem::path home();
    /// Where the configuration is: $XDG_CONFIG_HOME/tree-md or ~/.config/tree-md; %APPDATA%\tree-md.
    [[nodiscard]] std::filesystem::path configDirectory();
    /// Where the first vault is made: $XDG_DATA_HOME/tree-md or ~/.local/share/tree-md; %LOCALAPPDATA%\tree-md.
    [[nodiscard]] std::filesystem::path dataDirectory();
    /// The file of the running program. It may be gone, if another version was installed meanwhile.
    [[nodiscard]] std::filesystem::path programFile();
    /// The directory of the running program.
    [[nodiscard]] std::filesystem::path programDirectory();

    /// The path that a "file://" address means, after its %-codes were decoded.
    [[nodiscard]] std::filesystem::path pathOfFileAddress(const std::string& decoded);
    /// False for a file on another computer (\\server\share). Windows sends the name and a proof of the password of the
    /// user there as soon as such a file is looked for, so a text must not be able to cause it.
    [[nodiscard]] bool isOnThisComputer(const std::filesystem::path& path);
    /// True if opening the file would start a program instead of showing something. On Linux nothing is started so.
    [[nodiscard]] bool startsProgram(const std::filesystem::path& file);
    /// The drives, "C:\" and so on; none on Linux, where all is below "/".
    [[nodiscard]] std::vector<std::filesystem::path> drives();

    /// The name of this computer; empty if it is not known.
    [[nodiscard]] std::string computerName();
    [[nodiscard]] std::tm localTime(std::time_t seconds);
    /// Waits until the content of a file is on the disk. False if that is not possible.
    [[nodiscard]] bool flushToDisk(const std::filesystem::path& file);
    /// Gives a file another name on the same disk. False if there is something of this name already, which stays as it is;
    /// throws std::filesystem::filesystem_error if it is not possible for another reason, also if the file system cannot make
    /// sure that nothing is replaced.
    [[nodiscard]] bool renameToNew(const std::filesystem::path& from, const std::filesystem::path& to);
    /// Gives a folder another name on the same disk, where nothing is or an empty folder. False if there is anything else,
    /// which stays as it is; throws std::filesystem::filesystem_error if it is not possible for another reason.
    [[nodiscard]] bool moveFolder(const std::filesystem::path& from, const std::filesystem::path& to);
    /// Whether a program has the file open for writing. False also if the system does not tell, as for one on another computer.
    [[nodiscard]] bool isBeingWritten(const std::filesystem::path& file);

    /// The page that a browser or a text processor has put on the clipboard of Windows. Empty elsewhere, where SDL gives it.
    [[nodiscard]] std::string clipboardPage();

    /// Fills a buffer with bytes that nobody can guess. Throws std::runtime_error if the system has none.
    void randomBytes(std::uint8_t* to, std::size_t count);
    /// Starts a program and does not wait for it. False if it cannot be started.
    bool startDetached(const std::vector<std::string>& arguments);
    /// A message of the system beside the windows of all programs: notify-send on Linux, the message centre on Windows.
    /// Nothing happens where there is no such thing.
    void notify(const std::string& title, const std::string& text);

    /// Keeps other programs from locking the same file as long as it exists. The system gives the lock back when the
    /// program ends, also after a crash, so the file itself may stay.
    class FileLock
    {
    public:
        /// Throws std::runtime_error if the file cannot be opened or locked.
        explicit FileLock(const std::filesystem::path& file);
        ~FileLock();
        FileLock(const FileLock&) = delete;
        FileLock& operator=(const FileLock&) = delete;
        /// False if another program has the lock.
        [[nodiscard]] bool held() const { return held_; }

    private:
#if defined(_WIN32)
        void* handle_ = nullptr;
#else
        int descriptor_ = -1;
#endif
        bool held_ = false;
    };
}
