#pragma once

#include <filesystem>

/// A directory that is removed at the end. As a member before a Vault it goes after the vault has been closed: Windows
/// removes no files that are open.
struct RemovedDirectory : std::filesystem::path
{
    explicit RemovedDirectory(const std::filesystem::path& directory) : path(directory) {}
    ~RemovedDirectory()
    {
        std::error_code error;
        std::filesystem::remove_all(*this, error);
    }
    RemovedDirectory(const RemovedDirectory&) = delete;
    RemovedDirectory& operator=(const RemovedDirectory&) = delete;
};
