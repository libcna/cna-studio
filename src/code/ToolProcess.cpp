// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Code/ToolProcess.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>

#if !defined(_WIN32)
#    include <cerrno>
#    include <csignal>
#    include <cstring>
#    include <fcntl.h>
#    include <sys/socket.h>
#    include <sys/wait.h>
#    include <unistd.h>
#endif

namespace CNA::Studio
{
    std::string LspFraming::frame(std::string_view body)
    {
        return "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + std::string{body};
    }

    std::vector<std::string> LspFraming::feed(std::string_view bytes)
    {
        buffer_ += bytes;
        std::vector<std::string> bodies;
        std::size_t used = 0;
        while (true)
        {
            const std::size_t end = buffer_.find("\r\n\r\n", used);
            if (end == std::string::npos) { break; }
            constexpr std::string_view kName = "content-length:";
            std::string header = buffer_.substr(used, end - used);
            std::transform(header.begin(), header.end(), header.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const std::size_t at = header.rfind(kName);
            std::size_t length = 0;
            bool known = false;
            if (at != std::string::npos)
            {
                const std::size_t digits = header.find_first_not_of(' ', at + kName.size());
                if (digits != std::string::npos)
                {
                    known = std::from_chars(header.data() + digits, header.data() + header.size(), length).ec == std::errc{};
                }
            }
            if (!known) { used = end + 4; continue; }
            if (buffer_.size() - (end + 4) < length) { break; }
            bodies.push_back(buffer_.substr(end + 4, length));
            used = end + 4 + length;
        }
        buffer_.erase(0, used);
        return bodies;
    }

    std::string findTool(const std::vector<std::string>& names)
    {
#if !defined(_WIN32)
        const char* path = std::getenv("PATH");
        const std::string entries = path != nullptr ? path : "";
        for (const std::string& name : names)
        {
            for (std::size_t start = 0; start <= entries.size();)
            {
                const std::size_t end = std::min(entries.find(':', start), entries.size());
                const std::string candidate = entries.substr(start, end - start) + "/" + name;
                if (end > start && ::access(candidate.c_str(), X_OK) == 0) { return candidate; }
                start = end + 1;
            }
        }
#else
        (void)names;
#endif
        return {};
    }

    void ToolProcess::send(std::string_view bytes)
    {
        unsent_ += bytes;
        (void)flush();  // A failure shows when it is read from.
    }

#if defined(_WIN32)
    std::string ToolProcess::start(const std::vector<std::string>&, const std::string&) { return "such programs are not supported on Windows yet"; }
    std::string ToolProcess::read(std::string&) { return "ended"; }
    std::string ToolProcess::flush() { return {}; }
    void ToolProcess::end() {}
#else
    std::string ToolProcess::start(const std::vector<std::string>& command, const std::string& directory)
    {
        int ends[2] = {-1, -1};
        // A socket rather than two pipes: writing to a server that died must not end Studio.
        if (::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) { return std::strerror(errno); }
        std::vector<std::string> storage = command;
        std::vector<char*> arguments;
        for (std::string& argument : storage) { arguments.push_back(argument.data()); }
        arguments.push_back(nullptr);
        const pid_t child = ::fork();
        if (child == 0)
        {
            const int nowhere = ::open("/dev/null", O_WRONLY);
            if (::chdir(directory.c_str()) != 0 || ::dup2(ends[1], STDIN_FILENO) < 0 || ::dup2(ends[1], STDOUT_FILENO) < 0
                || ::dup2(nowhere, STDERR_FILENO) < 0) { ::_exit(127); }
            ::execv(arguments[0], arguments.data());
            ::_exit(127);
        }
        ::close(ends[1]);
        if (child < 0) { ::close(ends[0]); return "it could not be started"; }
        ::fcntl(ends[0], F_SETFL, ::fcntl(ends[0], F_GETFL) | O_NONBLOCK);
        stream_ = ends[0];
        process_ = child;
        return {};
    }

    std::string ToolProcess::read(std::string& into)
    {
        if (stream_ < 0) { return "ended"; }
        char chunk[65536];
        while (true)
        {
            const ssize_t count = ::recv(stream_, chunk, sizeof chunk, 0);
            if (count > 0) { into.append(chunk, static_cast<std::size_t>(count)); continue; }
            if (count < 0 && errno == EINTR) { continue; }
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { return {}; }
            return "ended";
        }
    }

    std::string ToolProcess::flush()
    {
        if (stream_ < 0) { return "ended"; }
        while (!unsent_.empty())
        {
            const ssize_t count = ::send(stream_, unsent_.data(), unsent_.size(), MSG_NOSIGNAL);
            if (count > 0) { unsent_.erase(0, static_cast<std::size_t>(count)); continue; }
            if (count < 0 && errno == EINTR) { continue; }
            if (count < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { return {}; }
            return "ended";
        }
        return {};
    }

    void ToolProcess::end()
    {
        if (stream_ >= 0) { ::close(stream_); stream_ = -1; }
        if (process_ > 0)
        {
            // A server in the middle of a parse would make closing Studio wait.
            ::kill(process_, SIGKILL);
            ::waitpid(process_, nullptr, 0);
            process_ = -1;
        }
        unsent_.clear();
    }
#endif
}
