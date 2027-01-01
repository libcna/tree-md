#include "treemd/core/Process.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

#if defined(_WIN32)
#include <cwchar>
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

extern char** environ;
#endif

namespace treemd::core
{
    namespace
    {
        constexpr std::size_t MOST_WAITING = 1 << 20; ///< bytes of output that nobody has read yet
    }

#if !defined(_WIN32)
    struct Process::State
    {
        int terminal = -1; ///< what the program writes, and what it reads if there is no pipe for that
        int pipe = -1;     ///< what it reads, if it has pipes
        bool quiet = false;
        pid_t child = 0;
        std::thread worker;
        mutable std::mutex mutex;
        // Under the mutex:
        std::string output, input;
        std::size_t sent = 0; ///< how much of the input the pipe has taken; to cut that off each time would be slow
        std::optional<int> code;
        bool stopping = false;
        bool lineBegun = false; ///< the last input was no whole line
        bool closing = false;   ///< the pipe is closed after the last input

        /// Gives the program some of the input through its pipe.
        void writeToPipe()
        {
            const std::lock_guard lock(mutex);
            while (pipe >= 0 && !input.empty())
            {
                const ssize_t written = ::write(pipe, input.data() + sent, input.size() - sent);
                if (written < 0 && errno == EINTR)
                    continue;
                if (written < 0 && errno == EAGAIN)
                    return;
                sent += written < 0 ? 0 : static_cast<std::size_t>(written);
                if (written < 0 || sent == input.size()) // it does not read any more, or it has all
                {
                    input.clear();
                    sent = 0;
                }
            }
            if (pipe >= 0 && closing)
                ::close(std::exchange(pipe, -1));
        }

        void work()
        {
            if (quiet)
            {
                // Writing to a program that has ended is an error here and not the end of this program.
                sigset_t broken;
                sigemptyset(&broken);
                sigaddset(&broken, SIGPIPE);
                pthread_sigmask(SIG_BLOCK, &broken, nullptr);
            }
            char buffer[8192];
            bool ended = false;
            while (true)
            {
                bool full = false, writing = false, piping = false;
                {
                    const std::lock_guard lock(mutex);
                    full = output.size() >= MOST_WAITING;
                    if (stopping)
                        kill(-child, SIGKILL);
                    writing = !input.empty() && !ended && !quiet;
                }
                if (quiet)
                {
                    writeToPipe();
                    const std::lock_guard lock(mutex);
                    piping = pipe >= 0 && !input.empty();
                }
                if (!ended)
                {
                    // It is not taken away yet, so its number cannot belong to another program meanwhile.
                    siginfo_t info{};
                    ended = waitid(P_PID, static_cast<id_t>(child), &info, WEXITED | WNOHANG | WNOWAIT) == 0 && info.si_pid == child;
                    if (ended)
                        kill(-child, SIGKILL); // what it has left behind
                }
                pollfd waited[2]{{terminal, static_cast<short>((full ? 0 : POLLIN) | (writing ? POLLOUT : 0)), 0}, {pipe, POLLOUT, 0}};
                const pollfd& ready = waited[0];
                if (full && !writing)
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                const int count = poll(waited, piping ? 2 : 1, full ? 0 : 25);
                bool nothing = count == 0;
                if (count > 0 && (ready.revents & POLLOUT) != 0)
                {
                    const std::lock_guard lock(mutex);
                    const ssize_t written = ::write(terminal, input.data(), std::min<std::size_t>(input.size(), 1024));
                    if (written > 0)
                        input.erase(0, static_cast<std::size_t>(written));
                }
                if (!full && count > 0 && (ready.revents & (POLLIN | POLLHUP | POLLERR)) != 0)
                {
                    const ssize_t got = ::read(terminal, buffer, sizeof buffer);
                    if (got > 0)
                    {
                        const std::lock_guard lock(mutex);
                        output.append(buffer, static_cast<std::size_t>(got));
                    }
                    else
                    {
                        nothing = got == 0 || errno != EINTR;
                        if (!ended) // nobody holds the terminal any more, but the program goes on
                            std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    }
                }
                if (ended && nothing && !full)
                    break;
            }
            int status = 0;
            const std::lock_guard lock(mutex);
            while (waitpid(child, &status, 0) < 0 && errno == EINTR)
            {
            }
            code = WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
        }
    };

    bool Process::echoes() { return true; }

    Process::Process(const std::vector<std::string>& arguments, const std::filesystem::path& directory, const Quiet* quiet) : state_(std::make_unique<State>())
    {
        if (arguments.empty() || arguments.front().empty())
            throw std::runtime_error("No program is given.");
        struct Handle
        {
            int value;
            ~Handle()
            {
                if (value >= 0)
                    ::close(value);
            }
        } terminal{quiet != nullptr ? -1 : posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC)}, theirInput{-1}, theirOutput{-1}, ourInput{-1};
        char name[128];
        if (quiet != nullptr)
        {
            int in[2] = {-1, -1}, out[2] = {-1, -1};
            const bool made = pipe2(in, O_CLOEXEC) == 0 && pipe2(out, O_CLOEXEC) == 0;
            theirInput.value = in[0];
            ourInput.value = in[1];
            terminal.value = out[0];
            theirOutput.value = out[1];
            if (!made)
                throw std::runtime_error("The system gives no pipes.");
            fcntl(ourInput.value, F_SETFL, fcntl(ourInput.value, F_GETFL) | O_NONBLOCK);
        }
        else if (terminal.value < 0 || grantpt(terminal.value) != 0 || unlockpt(terminal.value) != 0 || ptsname_r(terminal.value, name, sizeof name) != 0)
            throw std::runtime_error("The system gives no terminal.");
        termios mode{};
        if (quiet == nullptr && tcgetattr(terminal.value, &mode) == 0)
        {
            mode.c_oflag &= ~static_cast<tcflag_t>(ONLCR); // lines end as they are written
            mode.c_lflag &= ~static_cast<tcflag_t>(ECHOCTL);
            mode.c_iflag |= IUTF8;
            tcsetattr(terminal.value, TCSANOW, &mode);
        }
        const winsize size{40, 120, 0, 0};
        if (quiet == nullptr)
            ioctl(terminal.value, TIOCSWINSZ, &size);
        fcntl(terminal.value, F_SETFL, fcntl(terminal.value, F_GETFL) | O_NONBLOCK);

        std::vector<char*> list;
        for (const auto& each : arguments)
            list.push_back(const_cast<char*>(each.c_str()));
        list.push_back(nullptr);
        // The output is shown as plain text, so programs should leave colours and the like.
        std::vector<std::string> own{"TERM=dumb", "NO_COLOR=1"}, names{"TERM", "NO_COLOR"};
        if (quiet != nullptr)
        {
            names.insert(names.end(), quiet->without.begin(), quiet->without.end());
            for (const auto& [variable, value] : quiet->with)
            {
                own.push_back(variable + "=" + value);
                names.push_back(variable);
            }
        }
        std::vector<char*> environment;
        for (auto& each : own)
            environment.push_back(each.data());
        for (char** each = environ; *each != nullptr; ++each)
            if (std::ranges::find(names, std::string_view(*each).substr(0, std::string_view(*each).find('='))) == names.end())
                environment.push_back(*each);
        environment.push_back(nullptr);

        posix_spawn_file_actions_t files;
        posix_spawn_file_actions_init(&files);
        // The first terminal that the leader of a new session opens becomes the terminal of the session.
        if (quiet != nullptr)
        {
            posix_spawn_file_actions_adddup2(&files, theirInput.value, 0);
            posix_spawn_file_actions_adddup2(&files, theirOutput.value, 1);
            posix_spawn_file_actions_addopen(&files, 2, quiet->errors.empty() ? "/dev/null" : quiet->errors.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0600);
        }
        else
        {
            posix_spawn_file_actions_addopen(&files, 0, name, O_RDWR, 0);
            posix_spawn_file_actions_adddup2(&files, 0, 1);
            posix_spawn_file_actions_adddup2(&files, 0, 2);
        }
        posix_spawn_file_actions_addclosefrom_np(&files, 3);
        posix_spawn_file_actions_addchdir_np(&files, directory.c_str());
        posix_spawnattr_t attributes;
        posix_spawnattr_init(&attributes);
        sigset_t none, all;
        sigemptyset(&none);
        sigfillset(&all);
        posix_spawnattr_setsigmask(&attributes, &none);
        posix_spawnattr_setsigdefault(&attributes, &all);
        posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSID | POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
        const int failed = posix_spawnp(&state_->child, list[0], &files, &attributes, list.data(), environment.data());
        posix_spawnattr_destroy(&attributes);
        posix_spawn_file_actions_destroy(&files);
        if (failed == ENOENT)
            throw std::runtime_error("The program '" + arguments.front() + "' was not found.");
        if (failed != 0)
            throw std::runtime_error("The program '" + arguments.front() + "' cannot be started: " + std::strerror(failed));
        state_->terminal = std::exchange(terminal.value, -1);
        state_->pipe = std::exchange(ourInput.value, -1);
        state_->quiet = quiet != nullptr;
        state_->worker = std::thread([state = state_.get()] { state->work(); });
    }

    Process::~Process()
    {
        stop();
        while (true)
        {
            {
                const std::lock_guard lock(state_->mutex);
                state_->output.clear(); // or the worker would wait for a reader
                if (state_->code)
                    break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        state_->worker.join();
        ::close(state_->terminal);
        if (state_->pipe >= 0)
            ::close(state_->pipe);
    }

    void Process::closeInput()
    {
        const std::lock_guard lock(state_->mutex);
        if (state_->quiet)
        {
            state_->closing = true;
            return;
        }
        // At the beginning of a line the sign means the end of the input; within a line the first one only gives it away.
        state_->input += state_->lineBegun ? "\x04\x04" : "\x04";
        state_->lineBegun = false;
    }

    void Process::write(const std::string& text)
    {
        const std::lock_guard lock(state_->mutex);
        if (text.empty() || state_->closing)
            return;
        state_->input += text;
        state_->lineBegun = text.back() != '\n';
    }

    void Process::stop()
    {
        const std::lock_guard lock(state_->mutex);
        state_->stopping = true;
    }

    std::string Process::read()
    {
        const std::lock_guard lock(state_->mutex);
        return std::exchange(state_->output, {});
    }

    std::optional<int> Process::exitCode() const
    {
        const std::lock_guard lock(state_->mutex);
        return state_->output.empty() ? state_->code : std::nullopt;
    }
#else
    struct Process::State
    {
        HANDLE process = nullptr, job = nullptr, output = nullptr, input = nullptr;
        std::thread worker;
        mutable std::mutex mutex;
        // Under the mutex:
        std::string text, waiting;
        std::size_t sent = 0; ///< how much of what is waiting the pipe has taken
        std::optional<int> code;
        bool stopping = false, closing = false;

        void work()
        {
            char buffer[8192];
            bool stopped = false;
            while (true)
            {
                bool full = false, writing = false;
                {
                    const std::lock_guard lock(mutex);
                    full = text.size() >= MOST_WAITING;
                    if (stopping && !stopped)
                    {
                        stopped = true;
                        TerminateJobObject(job, 1);
                    }
                    for (int i = 0; i < 64 && input != nullptr && !waiting.empty(); ++i)
                    {
                        DWORD written = 0;
                        const bool isOpen = WriteFile(input, waiting.data() + sent, static_cast<DWORD>(std::min<std::size_t>(waiting.size() - sent, 1024)), &written, nullptr) != 0;
                        sent += written;
                        writing = written > 0;
                        if (!isOpen || sent == waiting.size()) // it does not read any more, or it has all
                        {
                            waiting.clear();
                            sent = 0;
                        }
                        if (written == 0)
                            break; // the pipe is full
                    }
                    if (input != nullptr && closing && waiting.empty())
                        CloseHandle(std::exchange(input, nullptr));
                }
                const bool ended = WaitForSingleObject(process, 0) == WAIT_OBJECT_0;
                if (ended && !stopped)
                {
                    stopped = true;
                    TerminateJobObject(job, 1); // what it has left behind
                }
                DWORD there = 0, got = 0;
                const bool open = PeekNamedPipe(output, nullptr, 0, nullptr, &there, nullptr) != 0;
                if (!full && open && there > 0 && ReadFile(output, buffer, std::min<DWORD>(there, sizeof buffer), &got, nullptr) && got > 0)
                {
                    const std::lock_guard lock(mutex);
                    text.append(buffer, got);
                    continue;
                }
                if (ended && !full)
                    break;
                Sleep(writing ? 1 : 15);
            }
            DWORD number = 0;
            GetExitCodeProcess(process, &number);
            const std::lock_guard lock(mutex);
            code = static_cast<int>(number);
        }
        ~State()
        {
            for (const HANDLE each : {process, job, output, input})
                if (each != nullptr)
                    CloseHandle(each);
        }
    };

    namespace
    {
        /// As the usual programs take their command line apart again.
        std::wstring quoted(const std::wstring& argument)
        {
            if (!argument.empty() && argument.find_first_of(L" \t\n\"") == std::wstring::npos)
                return argument;
            std::wstring text = L"\"";
            std::size_t slashes = 0;
            for (const wchar_t c : argument)
            {
                if (c == L'"')
                    text.append(slashes + 1, L'\\');
                slashes = c == L'\\' ? slashes + 1 : 0;
                text += c;
            }
            text.append(slashes, L'\\');
            return text + L"\"";
        }
    }

    bool Process::echoes() { return false; }

    Process::Process(const std::vector<std::string>& arguments, const std::filesystem::path& directory, const Quiet* quiet) : state_(std::make_unique<State>())
    {
        if (arguments.empty() || arguments.front().empty())
            throw std::runtime_error("No program is given.");
        std::wstring line;
        for (const auto& each : arguments)
            line += (line.empty() ? L"" : L" ") + quoted(std::filesystem::path(each).wstring());
        SECURITY_ATTRIBUTES inherited{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
        HANDLE theirInput = nullptr, theirOutput = nullptr;
        if (!CreatePipe(&theirInput, &state_->input, &inherited, 1 << 16) || !CreatePipe(&state_->output, &theirOutput, &inherited, 1 << 16))
        {
            if (theirInput != nullptr)
                CloseHandle(theirInput);
            throw std::runtime_error("The system gives no pipes.");
        }
        SetHandleInformation(state_->input, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(state_->output, HANDLE_FLAG_INHERIT, 0);
        DWORD mode = PIPE_NOWAIT;
        SetNamedPipeHandleState(state_->input, &mode, nullptr, nullptr);
        state_->job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(state_->job, JobObjectExtendedLimitInformation, &limits, sizeof limits);

        HANDLE theirErrors = theirOutput;
        std::wstring environment; // name=value, each with a zero behind it
        if (quiet != nullptr)
        {
            theirErrors = CreateFileW(quiet->errors.empty() ? L"NUL" : quiet->errors.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inherited,
                                      quiet->errors.empty() ? OPEN_EXISTING : OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (theirErrors == INVALID_HANDLE_VALUE)
                theirErrors = theirOutput;
            std::vector<std::wstring> own, names;
            for (const auto& each : quiet->without)
                names.push_back(std::filesystem::path(each).wstring());
            for (const auto& [variable, value] : quiet->with)
            {
                names.push_back(std::filesystem::path(variable).wstring());
                own.push_back(names.back() + L"=" + std::filesystem::path(value).wstring());
            }
            wchar_t* const present = GetEnvironmentStringsW();
            for (const wchar_t* each = present; each != nullptr && *each != 0; each += std::wcslen(each) + 1)
            {
                const std::wstring variable = std::wstring(each).substr(0, std::wstring_view(each).find(L'=', 1)); // "=C:" is a name, too
                if (std::ranges::none_of(names, [&](const std::wstring& name) { return _wcsicmp(name.c_str(), variable.c_str()) == 0; }))
                    environment += std::wstring(each) + L'\0';
            }
            if (present != nullptr)
                FreeEnvironmentStringsW(present);
            for (const auto& each : own)
                environment += each + L'\0';
            environment += L'\0';
        }

        // Only these are inherited, not whatever else the program has open.
        std::vector<HANDLE> handles{theirInput, theirOutput};
        if (theirErrors != theirOutput)
            handles.push_back(theirErrors);
        SIZE_T room = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &room);
        std::vector<char> memory(room);
        STARTUPINFOEXW start{};
        start.StartupInfo.cb = sizeof start;
        start.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        start.StartupInfo.hStdInput = theirInput;
        start.StartupInfo.hStdOutput = theirOutput;
        start.StartupInfo.hStdError = theirErrors;
        start.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(memory.data());
        InitializeProcThreadAttributeList(start.lpAttributeList, 1, 0, &room);
        UpdateProcThreadAttribute(start.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, handles.data(), handles.size() * sizeof(HANDLE), nullptr, nullptr);
        PROCESS_INFORMATION made{};
        const bool started = CreateProcessW(nullptr, line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT,
                                            quiet != nullptr ? environment.data() : nullptr, directory.c_str(), &start.StartupInfo, &made) != 0;
        const DWORD error = GetLastError();
        DeleteProcThreadAttributeList(start.lpAttributeList);
        CloseHandle(theirInput);
        CloseHandle(theirOutput);
        if (theirErrors != theirOutput)
            CloseHandle(theirErrors);
        if (!started)
            throw std::runtime_error(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND ? "The program '" + arguments.front() + "' was not found."
                                                                                                    : "The program '" + arguments.front() + "' cannot be started (" + std::to_string(error) + ").");
        state_->process = made.hProcess;
        AssignProcessToJobObject(state_->job, made.hProcess);
        ResumeThread(made.hThread);
        CloseHandle(made.hThread);
        state_->worker = std::thread([state = state_.get()] { state->work(); });
    }

    Process::~Process()
    {
        stop();
        while (true)
        {
            {
                const std::lock_guard lock(state_->mutex);
                state_->text.clear(); // or the worker would wait for a reader
                if (state_->code)
                    break;
            }
            Sleep(5);
        }
        state_->worker.join();
    }

    void Process::closeInput()
    {
        const std::lock_guard lock(state_->mutex);
        state_->closing = true;
    }

    void Process::write(const std::string& text)
    {
        const std::lock_guard lock(state_->mutex);
        if (!state_->closing)
            state_->waiting += text;
    }

    void Process::stop()
    {
        const std::lock_guard lock(state_->mutex);
        state_->stopping = true;
    }

    std::string Process::read()
    {
        const std::lock_guard lock(state_->mutex);
        return std::exchange(state_->text, {});
    }

    std::optional<int> Process::exitCode() const
    {
        const std::lock_guard lock(state_->mutex);
        return state_->text.empty() ? state_->code : std::nullopt;
    }
#endif
}
