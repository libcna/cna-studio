// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Project/ProjectLock.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "CNA/Studio/Core/Sha256.hpp"
#include "CNA/Studio/Core/UserPaths.hpp"

#if defined(_WIN32)
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#else
#    include <cerrno>
#    include <fcntl.h>
#    include <sys/file.h>
#    include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace CNA::Studio
{
    bool ProjectLock::take(const std::string& projectFile)
    {
        release();
        const std::string state = getStudioStateDirectory();
        if (state.empty() || projectFile.empty()) { return true; }
        std::error_code code;
        // One project has one name here, whatever links lead to it.
        const fs::path real = fs::weakly_canonical(projectFile, code);
        const fs::path path = fs::path{state} / "open" / (studioSha256Hex(code ? projectFile : real.generic_string()).substr(0, 32) + ".lock");
        fs::create_directories(path.parent_path(), code);

        const auto heldByOther = [&] {
            elsewhere_ = true;
            std::ifstream{path} >> other_;
            return false;
        };
#if defined(_WIN32)
        const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) { return ::GetLastError() == ERROR_SHARING_VIOLATION ? heldByOther() : true; }
        const std::string text = std::to_string(::GetCurrentProcessId()) + "\n";
        DWORD written = 0;
        (void)::WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
        file_ = reinterpret_cast<std::intptr_t>(file);
#else
        // Not inherited by the game or by clangd, which would hold it when Studio is gone.
        const int file = ::open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
        if (file < 0) { return true; }
        if (::flock(file, LOCK_EX | LOCK_NB) != 0)
        {
            const bool held = errno == EWOULDBLOCK;
            ::close(file);
            return held ? heldByOther() : true;
        }
        const std::string text = std::to_string(::getpid()) + "\n";
        if (::ftruncate(file, 0) != 0 || ::write(file, text.data(), text.size()) < 0) { /* The number is for a message only. */ }
        file_ = file;
#endif
        return true;
    }

    void ProjectLock::release()
    {
        elsewhere_ = false;
        other_ = 0;
        if (file_ == -1) { return; }
#if defined(_WIN32)
        ::CloseHandle(reinterpret_cast<HANDLE>(file_));
#else
        ::close(static_cast<int>(file_));
#endif
        file_ = -1;
    }
}
