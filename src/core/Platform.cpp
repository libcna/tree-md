#include "core/Platform.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <stdexcept>
#include <system_error>

#include "core/Util.hpp"

#if defined(_WIN32)
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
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

    std::filesystem::path programDirectory()
    {
        std::wstring name(32768, L'\0');
        name.resize(GetModuleFileNameW(nullptr, name.data(), static_cast<DWORD>(name.size())));
        return std::filesystem::path(name).parent_path();
    }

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

    std::filesystem::path programDirectory()
    {
        std::error_code error;
        return std::filesystem::read_symlink("/proc/self/exe", error).parent_path();
    }

    std::filesystem::path pathOfFileAddress(const std::string& decoded) { return decoded.substr(std::min<std::size_t>(7, decoded.size())); }
    bool isOnThisComputer(const std::filesystem::path&) { return true; }
    bool startsProgram(const std::filesystem::path&) { return false; }
    std::vector<std::filesystem::path> drives() { return {}; }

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
#endif
}
