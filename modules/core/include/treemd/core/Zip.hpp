#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

/// Archives in the format of ZIP whose files are stored as they are, without being compressed. Any program that knows ZIP can
/// open them. Files and archives of more than 4 GB are written with the extension for it (ZIP64).
namespace treemd::core::zip
{
    /// Hears how many bytes of files have gone through since the last call. What it throws ends the work.
    using Progress = std::function<void(std::uint64_t bytes)>;

    /// Writes an archive. Throws std::runtime_error when something cannot be read or written.
    class Writer
    {
    public:
        /// @p large: from which size on a number is written as ZIP64 wants it. Only the tests need another one.
        explicit Writer(const std::filesystem::path& file, std::uint64_t large = 0xFFFF0000);
        /// @p name with "/" between folders.
        void add(const std::string& name, const std::filesystem::path& source, const Progress& progress = {});
        /// Writes the list of the files. Without it the archive is none.
        void finish();

    private:
        struct Item
        {
            std::string name;
            std::uint32_t crc = 0;
            std::uint64_t size = 0, offset = 0;
            std::int64_t changedAt = 0; ///< seconds since 1970
            bool readOnly = false;
        };
        void put(const std::string& bytes);
        std::filesystem::path file_;
        std::ofstream out_;
        std::vector<Item> items_;
        std::uint64_t large_, at_ = 0;
    };

    struct Entry
    {
        std::string name;
        std::uint64_t size = 0, offset = 0; ///< of its header
        std::uint32_t crc = 0;
        std::int64_t changedAt = 0; ///< seconds since 1970; 0 if the archive does not tell
        bool readOnly = false;
        bool readable = true; ///< false if it is compressed or encrypted
    };

    /// Reads an archive, which may be damaged or made to do harm: every number in it is checked before it is used. The names
    /// are given as they are, so the caller has to look at them. Throws std::runtime_error if it is no archive.
    class Reader
    {
    public:
        explicit Reader(const std::filesystem::path& file);
        [[nodiscard]] const std::vector<Entry>& entries() const { return entries_; }
        /// Reads a file of the archive to its end and compares the sum of its bytes. With @p target it is written there; what
        /// is there already is not touched, but an error.
        void read(const Entry& entry, const std::filesystem::path& target = {}, const Progress& progress = {});

    private:
        [[nodiscard]] std::string bytes(std::uint64_t from, std::uint64_t count);
        std::ifstream in_;
        std::uint64_t size_ = 0;
        std::vector<Entry> entries_;
    };
}
