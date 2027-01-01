#pragma once

#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include "treemd/core/utils/Utils.hpp"

namespace treemd::test
{
#if defined(_WIN32)
    using Socket = SOCKET;
    constexpr int SHUT_RDWR = SD_BOTH, MSG_NOSIGNAL = 0;
    inline bool valid(Socket socket) { return socket != INVALID_SOCKET; }
    inline void closeSocket(Socket socket) { ::closesocket(socket); }
    inline void startSockets()
    {
        WSADATA data;
        (void)WSAStartup(MAKEWORD(2, 2), &data);
    }
#else
    using Socket = int;
    inline bool valid(Socket socket) { return socket >= 0; }
    inline void closeSocket(Socket socket) { ::close(socket); }
    inline void startSockets() {}
#endif

    /// A server on this machine that gives prepared answers, one for each request, and keeps the requests.
    class Server
    {
    public:
        explicit Server(std::vector<std::string> answers, bool hang = false) : answers_(std::move(answers)), hang_(hang)
        {
            startSockets();
            socket_ = ::socket(AF_INET, SOCK_STREAM, 0);
            sockaddr_in address{};
            address.sin_family = AF_INET;
            address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            ::bind(socket_, reinterpret_cast<sockaddr*>(&address), sizeof address);
            ::listen(socket_, 4);
            socklen_t length = sizeof address;
            ::getsockname(socket_, reinterpret_cast<sockaddr*>(&address), &length);
            port_ = ntohs(address.sin_port);
            thread_ = std::thread([this] { serve(); });
        }
        ~Server()
        {
            stop_ = true;
            ::shutdown(socket_, SHUT_RDWR);
            closeSocket(socket_);
            thread_.join();
        }
        [[nodiscard]] std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/v1/messages"; }
        [[nodiscard]] std::vector<std::string> requests()
        {
            const std::lock_guard lock(mutex_);
            return requests_;
        }

    private:
        void serve()
        {
            for (const auto& answer : answers_)
            {
                const Socket client = ::accept(socket_, nullptr, nullptr);
                if (!valid(client))
                    return;
                std::string request;
                char buffer[4096];
                while (true)
                {
                    const auto count = ::recv(client, buffer, static_cast<int>(sizeof buffer), 0);
                    if (count <= 0)
                        break;
                    request.append(buffer, static_cast<std::size_t>(count));
                    const auto end = request.find("\r\n\r\n");
                    const auto length = treemd::core::utils::foldCase(request).find("content-length: ");
                    if (end != std::string::npos && length == std::string::npos)
                        break; // a question without a body
                    if (end != std::string::npos && request.size() >= end + 4 + std::stoul(request.substr(length + 16)))
                        break;
                }
                {
                    const std::lock_guard lock(mutex_);
                    requests_.push_back(request);
                }
                // In small pieces, as a network may deliver them.
                for (std::size_t at = 0; at < answer.size(); at += 37)
                    (void)::send(client, answer.data() + at, static_cast<int>(std::min<std::size_t>(37, answer.size() - at)), MSG_NOSIGNAL);
                while (hang_ && !stop_)
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                closeSocket(client);
            }
        }
        std::vector<std::string> answers_, requests_;
        std::mutex mutex_;
        bool hang_;
        std::atomic<bool> stop_ = false;
        int socket_ = -1, port_ = 0;
        std::thread thread_;
    };
}
