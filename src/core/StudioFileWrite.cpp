// SPDX-License-Identifier: MS-PL
#include "CNA/Studio/Core/StudioFileWrite.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <fstream>
#include <random>
#include <string>
#include <system_error>

#if defined(_WIN32)
#    define WIN32_LEAN_AND_MEAN
#    include <windows.h>
#else
#    include <cerrno>
#    include <fcntl.h>
#    include <unistd.h>
#endif

namespace CNA::Studio
{
    namespace
    {
        /** @brief Digits no other write uses at this time: the process, and a count from a random place. */
        std::string nextWriteTicket()
        {
            static std::atomic<std::uint64_t> counter{std::random_device{}()};
#if defined(_WIN32)
            const auto process = ::GetCurrentProcessId();
#else
            const auto process = ::getpid();
#endif
            return std::to_string(process) + std::to_string(counter.fetch_add(1, std::memory_order_relaxed));
        }

        std::filesystem::path temporaryBeside(const std::filesystem::path& target)
        {
            // One that is there is what a crash left behind. The number is not used again then, but the
            // name could be: whoever creates the file refuses it, and this saves the failure.
            std::filesystem::path temporary;
            std::error_code code;
            do
            {
                temporary = target;
                temporary += std::string{kStudioWriteTemporarySuffix} + nextWriteTicket();
            } while (std::filesystem::exists(temporary, code));
            return temporary;
        }

        /** @brief Creates a file, and refuses one that is there: it is somebody else's. */
        constexpr std::ios::openmode kCreateNew = std::ios::binary
#if defined(__cpp_lib_ios_noreplace) && !defined(_WIN32)
                                                  | std::ios::out | std::ios::noreplace;
#else
                                                  | std::ios::trunc;
#endif

        /**
         * @brief Makes the file for `kCreateNew` where the C library cannot: `msvcrt.dll` refuses every file that is
         *        to be new, so nothing could be saved there. @return Whether it is there now, and ours.
         */
        bool claimNew([[maybe_unused]] const std::filesystem::path& path)
        {
#if defined(_WIN32)
            const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE) { return false; }
            ::CloseHandle(file);
#endif
            return true;
        }

        /** @brief Waits until the file's bytes are on the disk. @return Why they are not, or nothing. */
        std::string flushToDisk(const std::filesystem::path& path)
        {
#if defined(_WIN32)
            const HANDLE file = ::CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (file == INVALID_HANDLE_VALUE) { return "error " + std::to_string(::GetLastError()); }
            const std::string problem = ::FlushFileBuffers(file) != 0 ? std::string{} : "error " + std::to_string(::GetLastError());
            ::CloseHandle(file);
            return problem;
#else
            const int file = ::open(path.c_str(), O_RDWR | O_CLOEXEC);
            if (file < 0) { return std::generic_category().message(errno); }
            int code = 0;
            while ((code = ::fsync(file)) != 0 && errno == EINTR) {}
            // A file system that cannot do it is no reason not to save.
            const std::string problem = code == 0 || errno == EINVAL || errno == ENOTSUP ? std::string{} : std::generic_category().message(errno);
            ::close(file);
            return problem;
#endif
        }

        /** @brief Where to write, and with what permissions. */
        struct Target
        {
            std::filesystem::path path;
            std::filesystem::perms permissions = std::filesystem::perms::unknown;
            std::string problem;
        };

        Target prepare(const std::filesystem::path& path)
        {
            Target target{path, std::filesystem::perms::unknown, {}};
            std::error_code code;
            if (std::filesystem::is_symlink(path, code))
            {
                const std::filesystem::path real = std::filesystem::canonical(path, code);
                if (code) { target.problem = "cannot follow the link '" + path.generic_string() + "': " + code.message(); return target; }
                target.path = real;
            }

            const std::filesystem::path parent = target.path.parent_path();
            if (!parent.empty())
            {
                std::filesystem::create_directories(parent, code);

                // Checked rather than trusted: `create_directories` reports failure through the code,
                // and a caller told "saved" into a directory that does not exist has been told the
                // opposite of what happened.
                std::error_code other;
                if (code && !std::filesystem::is_directory(parent, other))
                {
                    target.problem = "cannot create the folder '" + parent.generic_string() + "': " + code.message();
                    return target;
                }
            }

            const std::filesystem::file_status there = std::filesystem::status(target.path, code);
            if (code || !std::filesystem::exists(there)) { return target; }
            using enum std::filesystem::perms;
            if (std::filesystem::is_directory(there)) { target.problem = "'" + path.generic_string() + "' is a folder"; }
            else if ((there.permissions() & (owner_write | group_write | others_write)) == none) { target.problem = "'" + path.generic_string() + "' is read-only"; }
            target.permissions = there.permissions();
            return target;
        }

        StudioFileWriteResult failure(std::string message)
        {
            return StudioFileWriteResult{false, std::move(message)};
        }

        /** @brief The temporary goes: a failed save must not leave files the user did not make. */
        StudioFileWriteResult giveUp(const std::filesystem::path& temporary, std::string message)
        {
            std::error_code ignored;
            std::filesystem::remove(temporary, ignored);
            return failure(std::move(message));
        }

        /** @brief Gives the finished temporary its target's name. */
        StudioFileWriteResult takePlace(const std::filesystem::path& temporary, const Target& target)
        {
            std::error_code code;
            // Not worth failing for: the bytes are what matters, and some file systems know no permissions.
            if (target.permissions != std::filesystem::perms::unknown) { std::filesystem::permissions(temporary, target.permissions, code); }
            code.clear();
            std::filesystem::rename(temporary, target.path, code);
            if (code) { return giveUp(temporary, "cannot replace '" + target.path.generic_string() + "': " + code.message()); }
            return StudioFileWriteResult{true, {}};
        }
    }

    bool studioIsWriteTemporaryName(std::string_view fileName)
    {
        // The suffix and then digits, rather than the suffix anywhere in the name. A document a
        // user deliberately called `notes.cnatmp-ideas.txt` is theirs, and a scanner that hid it
        // would be deciding what their files mean from a substring.
        const std::size_t at = fileName.rfind(kStudioWriteTemporarySuffix);
        if (at == std::string_view::npos) { return false; }

        const std::string_view tail =
            fileName.substr(at + std::string_view{kStudioWriteTemporarySuffix}.size());
        if (tail.empty()) { return false; }

        return std::all_of(tail.begin(), tail.end(),
                           [](char character) { return character >= '0' && character <= '9'; });
    }

    StudioFileWriteResult studioWriteFileAtomically(const std::filesystem::path& path, std::string_view bytes, StudioWriteCare care)
    {
        if (path.empty()) { return failure("no path was given"); }
        const Target target = prepare(path);
        if (!target.problem.empty()) { return failure(target.problem); }

        // Beside the target, for the reason the header gives: a rename is atomic only within one
        // filesystem, and the system temp directory is routinely on another.
        const std::filesystem::path temporary = temporaryBeside(target.path);
        {
            const bool claimed = claimNew(temporary);
            std::ofstream stream{temporary, kCreateNew};
            if (!claimed || !stream) { return failure("cannot open '" + temporary.generic_string() + "' for writing"); }
            stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));

            // Closed explicitly and *then* checked, rather than checked while open. A stream that
            // has buffered the whole document and not yet flushed it reports success right up
            // until the flush that fails -- which on a full disk is the only moment it can fail.
            stream.close();
            if (!stream)
            {
                return giveUp(temporary, "writing '" + temporary.generic_string() + "' failed, so '" + path.generic_string() + "' was left as it was");
            }
        }
        if (care == StudioWriteCare::Durable)
        {
            if (const std::string why = flushToDisk(temporary); !why.empty())
            {
                return giveUp(temporary, "the disk did not take '" + path.generic_string() + "', which was left as it was: " + why);
            }
        }
        return takePlace(temporary, target);
    }

    StudioFileWriteResult studioCopyFileAtomically(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        if (to.empty()) { return failure("no path was given"); }
        Target target = prepare(to);
        if (!target.problem.empty()) { return failure(target.problem); }
        const std::filesystem::path temporary = temporaryBeside(target.path);
        std::error_code code;
        std::filesystem::copy_file(from, temporary, code);
        if (code) { return giveUp(temporary, "cannot copy '" + from.generic_string() + "': " + code.message()); }
        return takePlace(temporary, target);
    }

    StudioFileWriteResult studioWriteFileAtomically(const std::string& path, std::string_view bytes, StudioWriteCare care)
    {
        return studioWriteFileAtomically(std::filesystem::path{path}, bytes, care);
    }
}
