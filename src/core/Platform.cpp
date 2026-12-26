#include "core/Platform.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>

#include "core/Util.hpp"

#if defined(_WIN32)
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#else
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <fcntl.h>
#include <spawn.h>
#include <sys/file.h>
#if defined(__linux__)
#include <sys/vfs.h>
#endif
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

extern char** environ;
#endif

namespace treemd::platform
{
    namespace
    {
        std::runtime_error failure(const std::filesystem::path& file, const char* what, int error)
        {
            return std::runtime_error("The file " + file.string() + " cannot be " + what + ": " + std::system_category().message(error));
        }
    }

#if defined(_WIN32)
    std::filesystem::path environmentPath(const char* name)
    {
        const wchar_t* value = _wgetenv(std::filesystem::path(name).c_str());
        return value != nullptr ? std::filesystem::path(value) : std::filesystem::path();
    }

    std::filesystem::path home()
    {
        const auto profile = environmentPath("USERPROFILE");
        return profile.empty() ? std::filesystem::current_path() : profile;
    }

    std::filesystem::path configDirectory()
    {
        const auto roaming = environmentPath("APPDATA");
        return (roaming.empty() ? home() : roaming) / "tree-md";
    }

    std::filesystem::path dataDirectory()
    {
        const auto local = environmentPath("LOCALAPPDATA");
        return (local.empty() ? home() : local) / "tree-md";
    }

    std::filesystem::path programFile()
    {
        std::wstring name(32768, L'\0');
        name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
        return name;
    }
    std::filesystem::path programDirectory() { return programFile().parent_path(); }

    std::filesystem::path pathOfFileAddress(const std::string& decoded)
    {
        // file:///C:/a.txt
        const std::string path = decoded.substr(std::min<std::size_t>(7, decoded.size()));
        const bool drive = path.size() > 2 && path[0] == '/' && path[2] == ':';
        return std::filesystem::path(drive ? path.substr(1) : path).make_preferred();
    }

    bool isOnThisComputer(const std::filesystem::path& path)
    {
        const std::string root = path.root_name().string();
        return root.size() == 2 && root[1] == ':' && path.string().find("\\\\") == std::string::npos;
    }

    bool startsProgram(const std::filesystem::path& file)
    {
        static const std::set<std::string> kinds{".exe", ".com",  ".bat", ".cmd", ".scr", ".pif", ".msi", ".msp", ".msc", ".cpl", ".hta", ".jar", ".js", ".jse", ".vbs", ".vbe",
                                                 ".ws",  ".wsf",  ".wsh", ".ps1", ".psm1", ".reg", ".lnk", ".url", ".inf", ".appref-ms", ".application", ".gadget", ".chm", ".scf", ".settingcontent-ms"};
        return kinds.contains(foldCase(file.extension().string()));
    }

    std::vector<std::filesystem::path> drives()
    {
        std::vector<std::filesystem::path> result;
        const DWORD present = GetLogicalDrives();
        for (int i = 0; i < 26; ++i)
            if ((present >> i & 1U) != 0)
                result.emplace_back(std::string(1, static_cast<char>('A' + i)) + ":\\");
        return result;
    }

    std::string computerName()
    {
        wchar_t name[MAX_COMPUTERNAME_LENGTH + 1];
        DWORD size = MAX_COMPUTERNAME_LENGTH + 1;
        return GetComputerNameW(name, &size) != 0 ? std::filesystem::path(std::wstring(name, size)).string() : std::string();
    }

    std::tm localTime(std::time_t seconds)
    {
        std::tm local{};
        localtime_s(&local, &seconds);
        return local;
    }

    bool flushToDisk(const std::filesystem::path& file)
    {
        const HANDLE handle = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return false;
        const bool done = FlushFileBuffers(handle) != 0;
        CloseHandle(handle);
        return done;
    }

    bool renameToNew(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_WRITE_THROUGH)) // replaces nothing without a flag for it
            return true;
        const DWORD error = GetLastError();
        if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
            return false;
        throw std::filesystem::filesystem_error("rename", from, to, std::error_code(static_cast<int>(error), std::system_category()));
    }

    bool moveFolder(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        if (renameToNew(from, to))
            return true;
        // A folder is not put in the place of an empty one here. Only an empty folder is removed by this, and never a file.
        const DWORD attributes = GetFileAttributesW(to.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) // it leads elsewhere
            return false;
        return RemoveDirectoryW(to.c_str()) && renameToNew(from, to);
    }

    bool isBeingWritten(const std::filesystem::path& file)
    {
        // It cannot be opened without a leave for others to write if somebody does.
        const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return GetLastError() == ERROR_SHARING_VIOLATION;
        CloseHandle(handle);
        return false;
    }

    FileLock::FileLock(const std::filesystem::path& file)
    {
        // Nobody else can open the file while it is open here.
        const HANDLE handle = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle != INVALID_HANDLE_VALUE)
        {
            handle_ = handle;
            held_ = true;
        }
        else if (const DWORD error = GetLastError(); error != ERROR_SHARING_VIOLATION)
            throw failure(file, "opened", static_cast<int>(error));
    }
    FileLock::~FileLock()
    {
        if (handle_ != nullptr)
            CloseHandle(handle_);
    }
    void randomBytes(std::uint8_t* to, std::size_t count)
    {
        if (BCryptGenRandom(nullptr, to, static_cast<ULONG>(count), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
            throw std::runtime_error("The system gives no random numbers.");
    }

    bool startDetached(const std::vector<std::string>& arguments)
    {
        if (arguments.empty())
            return false;
        std::wstring rest;
        for (std::size_t i = 1; i < arguments.size(); ++i)
            rest += L"\"" + std::filesystem::path(arguments[i]).wstring() + L"\" ";
        const std::filesystem::path program(arguments[0]);
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", program.c_str(), rest.c_str(), nullptr, SW_SHOWNORMAL)) > 32;
    }

    void notify(const std::string& title, const std::string& text)
    {
        // A message needs a sign beside the clock, and a sign needs a window. Both stay until the program ends: the message
        // would go with the sign.
        static const HWND window = CreateWindowExW(0, L"STATIC", L"Tree MD", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
        static bool shown = false;
        NOTIFYICONDATAW data{};
        data.cbSize = sizeof data;
        data.hWnd = window;
        data.uID = 1;
        data.uFlags = NIF_ICON | NIF_TIP | NIF_INFO;
        data.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
        if (data.hIcon == nullptr)
            data.hIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512)); // that of any program
        data.dwInfoFlags = NIIF_USER | NIIF_NOSOUND;
        const auto put = [](wchar_t* to, std::size_t room, const std::string& from) {
            std::wstring wide = std::filesystem::path(from).wstring();
            if (wide.size() >= room)
                wide = wide.substr(0, room - 2) + L"\u2026";
            std::copy(wide.begin(), wide.end(), to);
        };
        put(data.szTip, std::size(data.szTip), "Tree MD");
        put(data.szInfoTitle, std::size(data.szInfoTitle), title);
        put(data.szInfo, std::size(data.szInfo), text);
        if (Shell_NotifyIconW(shown ? NIM_MODIFY : NIM_ADD, &data) && !std::exchange(shown, true))
            std::atexit([] {
                NOTIFYICONDATAW old{};
                old.cbSize = sizeof old;
                old.hWnd = window;
                old.uID = 1;
                Shell_NotifyIconW(NIM_DELETE, &old);
            });
    }
    std::string clipboardPage()
    {
        static const UINT format = RegisterClipboardFormatW(L"HTML Format");
        if (!IsClipboardFormatAvailable(format) || !OpenClipboard(nullptr))
            return {};
        std::string result;
        if (const HANDLE handle = GetClipboardData(format); handle != nullptr)
            if (const auto* const text = static_cast<const char*>(GlobalLock(handle)); text != nullptr)
            {
                const std::size_t size = GlobalSize(handle);
                result.assign(text, size <= 64 * 1024 * 1024 ? size : 0);
                GlobalUnlock(handle);
                result.resize(std::min(result.size(), result.find('\0'))); // the memory may be larger than the text
            }
        CloseClipboard();
        return result;
    }

#else
    std::filesystem::path environmentPath(const char* name)
    {
        const char* value = std::getenv(name);
        return value != nullptr ? std::filesystem::path(value) : std::filesystem::path();
    }

    std::filesystem::path home()
    {
        const auto value = environmentPath("HOME");
        return value.empty() ? std::filesystem::current_path() : value;
    }

    std::filesystem::path configDirectory()
    {
        const auto value = environmentPath("XDG_CONFIG_HOME");
        return (value.is_absolute() ? value : home() / ".config") / "tree-md";
    }

    std::filesystem::path dataDirectory()
    {
        const auto value = environmentPath("XDG_DATA_HOME");
        return (value.is_absolute() ? value : home() / ".local/share") / "tree-md";
    }

    std::filesystem::path programFile()
    {
#if defined(__EMSCRIPTEN__)
        return "/tree-md/tree-md"; // the folder where CMakeLists.txt puts the fonts and dictionaries
#else
        std::error_code error;
        return std::filesystem::read_symlink("/proc/self/exe", error);
#endif
    }
    std::filesystem::path programDirectory() { return programFile().parent_path(); }

    std::filesystem::path pathOfFileAddress(const std::string& decoded) { return decoded.substr(std::min<std::size_t>(7, decoded.size())); }
    bool isOnThisComputer(const std::filesystem::path&) { return true; }
    bool startsProgram(const std::filesystem::path&) { return false; }
    std::vector<std::filesystem::path> drives() { return {}; }

    std::string computerName()
    {
        char name[256] = {};
        return ::gethostname(name, sizeof name - 1) == 0 ? name : std::string();
    }

    std::tm localTime(std::time_t seconds)
    {
        std::tm local{};
        localtime_r(&seconds, &local);
        return local;
    }

    bool flushToDisk(const std::filesystem::path& file)
    {
        const int descriptor = ::open(file.c_str(), O_RDONLY | O_CLOEXEC);
        if (descriptor < 0)
            return false;
        const bool done = ::fsync(descriptor) == 0;
        ::close(descriptor);
        return done;
    }

    bool renameToNew(const std::filesystem::path& from, const std::filesystem::path& to)
    {
#if defined(__linux__)
        if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0)
            return true;
        if (errno == EEXIST)
            return false;
        // Not every file system knows this.
        if (errno != EINVAL && errno != ENOSYS && errno != ENOTSUP)
            throw std::filesystem::filesystem_error("rename", from, to, std::error_code(errno, std::generic_category()));
#endif
#if defined(__EMSCRIPTEN__)
        // The files of a page are its own, and nothing else runs between the look and the renaming.
        if (std::filesystem::exists(std::filesystem::symlink_status(to)))
            return false;
        std::filesystem::rename(from, to);
        return true;
#else
        // A second name is not given if there is something of it.
        if (::link(from.c_str(), to.c_str()) == 0)
        {
            ::unlink(from.c_str());
            return true;
        }
        if (errno == EEXIST)
            return false;
        // To look first and then rename would leave a moment in which something could come there and be replaced.
        throw std::filesystem::filesystem_error("rename", from, to, std::error_code(errno, std::generic_category()));
#endif
    }

    bool moveFolder(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        // The system itself puts a folder only where nothing is, or in the place of an empty folder.
        if (::rename(from.c_str(), to.c_str()) == 0)
            return true;
        if (errno == EEXIST || errno == ENOTEMPTY || errno == ENOTDIR)
            return false;
        throw std::filesystem::filesystem_error("rename", from, to, std::error_code(errno, std::generic_category()));
    }

    bool isBeingWritten(const std::filesystem::path& file)
    {
#if defined(__linux__)
        const int descriptor = ::open(file.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
        if (descriptor < 0)
            return false;
        // These refuse a lease for reasons of their own.
        struct statfs place{};
        const bool isKnown = ::fstatfs(descriptor, &place) == 0;
        const auto type = static_cast<std::uint32_t>(place.f_type);
        const bool isRemote = type == 0x6969U /* NFS */ || type == 0xFF534D42U /* CIFS */ || type == 0xFE534D42U /* SMB2 */;
        bool isWritten = false;
        // A lease for reading is not given while the file is open for writing. Who opens it so in the moment in which it is
        // held here makes the kernel send a signal, which would end this program: SIGURG is one that does nothing.
        if (isKnown && !isRemote && ::fcntl(descriptor, F_SETSIG, SIGURG) == 0)
        {
            if (::fcntl(descriptor, F_SETLEASE, F_RDLCK) == 0)
                ::fcntl(descriptor, F_SETLEASE, F_UNLCK);
            else
                isWritten = errno == EAGAIN;
        }
        ::close(descriptor);
        return isWritten;
#else
        (void)file;
        return false;
#endif
    }

    FileLock::FileLock(const std::filesystem::path& file)
    {
        descriptor_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0644);
        if (descriptor_ < 0)
            throw failure(file, "opened", errno);
        held_ = ::flock(descriptor_, LOCK_EX | LOCK_NB) == 0;
        if (held_)
            return;
        const int error = errno;
        ::close(descriptor_);
        descriptor_ = -1;
        if (error != EWOULDBLOCK)
            throw failure(file, "locked", error);
    }
    FileLock::~FileLock()
    {
        if (descriptor_ >= 0)
            ::close(descriptor_);
    }
    void randomBytes(std::uint8_t* to, std::size_t count)
    {
        for (std::size_t done = 0; done < count; done += std::min<std::size_t>(256, count - done))
            if (getentropy(to + done, std::min<std::size_t>(256, count - done)) != 0)
                throw std::runtime_error("The system gives no random numbers.");
    }

#if defined(__EMSCRIPTEN__)
    bool startDetached(const std::vector<std::string>&) { return false; }
#else
    bool startDetached(const std::vector<std::string>& arguments)
    {
        if (arguments.empty())
            return false;
        std::vector<char*> list;
        for (const auto& each : arguments)
            list.push_back(const_cast<char*>(each.c_str()));
        list.push_back(nullptr);
        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        for (int stream = 0; stream < 3; ++stream)
            posix_spawn_file_actions_addopen(&files, stream, "/dev/null", O_RDWR, 0);
        pid_t child = 0;
        const int failed = posix_spawnp(&child, list[0], &files, nullptr, list.data(), environ);
        posix_spawn_file_actions_destroy(&files);
        if (failed != 0)
            return false;
        std::thread([child] {
            while (waitpid(child, nullptr, 0) < 0 && errno == EINTR)
            {
            }
        }).detach();
        return true;
    }
#endif

    std::string clipboardPage() { return {}; }

    void notify(const std::string& title, const std::string& text)
    {
        // The text may have marks of HTML for the system; ours is plain.
        std::string plain;
        for (const char c : text)
            plain += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : std::string(1, c);
        (void)startDetached({"notify-send", "--app-name=Tree MD", "--icon=tree-md", "--", title, plain});
    }
#endif
}
