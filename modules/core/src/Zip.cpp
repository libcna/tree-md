#include "treemd/core/Zip.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <ctime>
#include <stdexcept>

#include "treemd/core/Platform.hpp"

namespace treemd::core::zip
{
    namespace fs = std::filesystem;

    namespace
    {
        constexpr std::uint32_t LOCAL = 0x04034b50, CENTRAL = 0x02014b50, END = 0x06054b50, END_64 = 0x06064b50, LOCATOR_64 = 0x07064b50;
        constexpr std::uint32_t FULL_32 = 0xFFFFFFFF; ///< "the number is in the extension"
        constexpr std::uint16_t FULL_16 = 0xFFFF, UTF_8 = 0x0800, EXTRA_64 = 0x0001, EXTRA_TIME = 0x5455;
        constexpr std::size_t LOCAL_SIZE = 30, CENTRAL_SIZE = 46, END_SIZE = 22, END_64_SIZE = 56, LOCATOR_SIZE = 20, PIECE = 256 * 1024;

        std::uint32_t crcOf(std::uint32_t crc, const char* data, std::size_t count)
        {
            static const auto table = [] {
                std::array<std::array<std::uint32_t, 256>, 8> made{};
                for (std::uint32_t i = 0; i < 256; ++i)
                {
                    std::uint32_t value = i;
                    for (int bit = 0; bit < 8; ++bit)
                        value = (value & 1) != 0 ? 0xEDB88320U ^ (value >> 1) : value >> 1;
                    made[0][i] = value;
                }
                for (std::uint32_t i = 0; i < 256; ++i)
                    for (std::size_t slice = 1; slice < 8; ++slice)
                        made[slice][i] = (made[slice - 1][i] >> 8) ^ made[0][made[slice - 1][i] & 0xFF];
                return made;
            }();
            const auto* at = reinterpret_cast<const unsigned char*>(data);
            crc = ~crc;
            for (; count >= 8; count -= 8, at += 8) // eight bytes at once: a vault may have gigabytes
            {
                const std::uint32_t low = crc ^ (at[0] | std::uint32_t{at[1]} << 8 | std::uint32_t{at[2]} << 16 | std::uint32_t{at[3]} << 24);
                crc = table[7][low & 0xFF] ^ table[6][(low >> 8) & 0xFF] ^ table[5][(low >> 16) & 0xFF] ^ table[4][low >> 24] ^ table[3][at[4]] ^ table[2][at[5]] ^ table[1][at[6]] ^ table[0][at[7]];
            }
            for (; count > 0; --count, ++at)
                crc = table[0][(crc ^ *at) & 0xFF] ^ (crc >> 8);
            return ~crc;
        }

        template <int Bytes>
        void number(std::string& to, std::uint64_t value)
        {
            for (int i = 0; i < Bytes; ++i)
                to += static_cast<char>(value >> (8 * i) & 0xFF);
        }
        template <int Bytes>
        std::uint64_t numberAt(const std::string& from, std::size_t at)
        {
            std::uint64_t value = 0;
            for (int i = 0; i < Bytes; ++i)
                value |= static_cast<std::uint64_t>(static_cast<unsigned char>(from.at(at + static_cast<std::size_t>(i)))) << (8 * i);
            return value;
        }

        /// The time as DOS had it: of the place, two seconds exact.
        std::uint32_t dosTime(std::int64_t seconds)
        {
            const std::tm time = platform::localTime(static_cast<std::time_t>(seconds));
            if (time.tm_year < 80 || time.tm_year > 207)
                return 1U << 21 | 1U << 16; // 1980-01-01
            return static_cast<std::uint32_t>(time.tm_year - 80) << 25 | static_cast<std::uint32_t>(time.tm_mon + 1) << 21 | static_cast<std::uint32_t>(time.tm_mday) << 16 |
                   static_cast<std::uint32_t>(time.tm_hour) << 11 | static_cast<std::uint32_t>(time.tm_min) << 5 | static_cast<std::uint32_t>(time.tm_sec / 2);
        }

        std::int64_t changeOf(const fs::path& file)
        {
            std::error_code error;
            const auto time = fs::last_write_time(file, error);
            return error ? 0 : std::chrono::duration_cast<std::chrono::seconds>(std::chrono::file_clock::to_sys(time).time_since_epoch()).count();
        }
        bool isReadOnly(const fs::path& file)
        {
            std::error_code error;
            const auto status = fs::status(file, error);
            return !error && (status.permissions() & fs::perms::owner_write) == fs::perms::none;
        }
        /// The extension with the exact time, if it fits into its 32 bits.
        std::string timeExtra(std::int64_t seconds)
        {
            std::string extra;
            if (seconds > 0 && seconds <= 0x7FFFFFFF)
            {
                number<2>(extra, EXTRA_TIME);
                number<2>(extra, 5);
                number<1>(extra, 1);
                number<4>(extra, static_cast<std::uint64_t>(seconds));
            }
            return extra;
        }

        [[noreturn]] void damaged(const std::string& what) { throw std::runtime_error("The archive is damaged: " + what + "."); }
    }

    Writer::Writer(const fs::path& file, std::uint64_t large) : file_(file), out_(file, std::ios::binary | std::ios::trunc), large_(large)
    {
        if (!out_)
            throw std::runtime_error(file.string() + " cannot be written.");
    }

    void Writer::put(const std::string& bytes)
    {
        out_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        at_ += bytes.size();
    }

    void Writer::add(const std::string& name, const fs::path& source, const Progress& progress)
    {
        std::ifstream in(source, std::ios::binary);
        std::error_code error;
        const std::uint64_t expected = fs::file_size(source, error);
        if (!in || error)
            throw std::runtime_error(source.string() + " cannot be read.");
        if (name.empty() || name.size() >= FULL_16)
            throw std::runtime_error("The name of " + source.string() + " is too long for an archive.");
        Item item{name, 0, 0, at_, changeOf(source), isReadOnly(source)};
        const bool large = expected >= large_;
        const auto header = [&] {
            std::string bytes;
            number<4>(bytes, LOCAL);
            number<2>(bytes, large ? 45 : 20);
            number<2>(bytes, UTF_8);
            number<2>(bytes, 0); // stored
            number<4>(bytes, dosTime(item.changedAt));
            number<4>(bytes, item.crc);
            number<4>(bytes, large ? FULL_32 : item.size);
            number<4>(bytes, large ? FULL_32 : item.size);
            std::string extra;
            if (large)
            {
                number<2>(extra, EXTRA_64);
                number<2>(extra, 16);
                number<8>(extra, item.size);
                number<8>(extra, item.size);
            }
            extra += timeExtra(item.changedAt);
            number<2>(bytes, name.size());
            number<2>(bytes, extra.size());
            return bytes + name + extra;
        };
        put(header());
        std::vector<char> piece(PIECE);
        while (in)
        {
            in.read(piece.data(), static_cast<std::streamsize>(piece.size()));
            const auto count = static_cast<std::size_t>(in.gcount());
            item.crc = crcOf(item.crc, piece.data(), count);
            item.size += count;
            out_.write(piece.data(), static_cast<std::streamsize>(count));
            if (!out_)
                throw std::runtime_error(file_.string() + " cannot be written. Is the disk full?");
            if (progress && count > 0)
                progress(count);
        }
        if (in.bad())
            throw std::runtime_error(source.string() + " cannot be read to its end.");
        if (!large && item.size >= FULL_32)
            throw std::runtime_error(source.string() + " was still growing.");
        at_ += item.size;
        // Now that the sum and the real size are known, the header is written again.
        out_.seekp(static_cast<std::streamoff>(item.offset));
        const std::string known = header();
        out_.write(known.data(), static_cast<std::streamsize>(known.size()));
        out_.seekp(static_cast<std::streamoff>(at_));
        if (!out_)
            throw std::runtime_error(file_.string() + " cannot be written. Is the disk full?");
        items_.push_back(std::move(item));
    }

    void Writer::finish()
    {
        const std::uint64_t from = at_;
        for (const auto& item : items_)
        {
            const bool largeSize = item.size >= large_, largeOffset = item.offset >= large_;
            std::string wide;
            if (largeSize)
            {
                number<8>(wide, item.size);
                number<8>(wide, item.size);
            }
            if (largeOffset)
                number<8>(wide, item.offset);
            std::string extra;
            if (!wide.empty())
            {
                number<2>(extra, EXTRA_64);
                number<2>(extra, wide.size());
                extra += wide;
            }
            extra += timeExtra(item.changedAt);
            std::string bytes;
            number<4>(bytes, CENTRAL);
            number<2>(bytes, 3 << 8 | 45); // made on Unix, so that the permissions are understood
            number<2>(bytes, wide.empty() ? 20 : 45);
            number<2>(bytes, UTF_8);
            number<2>(bytes, 0);
            number<4>(bytes, dosTime(item.changedAt));
            number<4>(bytes, item.crc);
            number<4>(bytes, largeSize ? FULL_32 : item.size);
            number<4>(bytes, largeSize ? FULL_32 : item.size);
            number<2>(bytes, item.name.size());
            number<2>(bytes, extra.size());
            number<2>(bytes, 0); // no comment
            number<2>(bytes, 0); // the first disk
            number<2>(bytes, 0);
            number<4>(bytes, std::uint64_t{item.readOnly ? 0100444U : 0100644U} << 16 | (item.readOnly ? 1U : 0U));
            number<4>(bytes, largeOffset ? FULL_32 : item.offset);
            put(bytes + item.name + extra);
        }
        const std::uint64_t size = at_ - from;
        std::string end;
        if (items_.size() >= FULL_16 || size >= large_ || from >= large_)
        {
            const std::uint64_t place = at_;
            number<4>(end, END_64);
            number<8>(end, END_64_SIZE - 12);
            number<2>(end, 3 << 8 | 45);
            number<2>(end, 45);
            number<4>(end, 0);
            number<4>(end, 0);
            number<8>(end, items_.size());
            number<8>(end, items_.size());
            number<8>(end, size);
            number<8>(end, from);
            number<4>(end, LOCATOR_64);
            number<4>(end, 0);
            number<8>(end, place);
            number<4>(end, 1);
        }
        const bool wide = !end.empty();
        number<4>(end, END);
        number<2>(end, 0);
        number<2>(end, 0);
        number<2>(end, wide ? FULL_16 : items_.size());
        number<2>(end, wide ? FULL_16 : items_.size());
        number<4>(end, wide ? FULL_32 : size);
        number<4>(end, wide ? FULL_32 : from);
        number<2>(end, 0);
        put(end);
        out_.close();
        if (!out_)
            throw std::runtime_error(file_.string() + " cannot be written. Is the disk full?");
    }

    Reader::Reader(const fs::path& file) : in_(file, std::ios::binary)
    {
        std::error_code error;
        size_ = fs::file_size(file, error);
        if (!in_ || error)
            throw std::runtime_error(file.string() + " cannot be read.");
        // The end of the list stands at the end of the file, before a comment of any length up to 64 KB.
        const std::uint64_t tailSize = std::min<std::uint64_t>(size_, END_SIZE + FULL_16);
        const std::string tail = bytes(size_ - tailSize, tailSize);
        std::string mark;
        number<4>(mark, END);
        std::size_t at = tail.rfind(mark);
        while (at != std::string::npos && (at + END_SIZE > tail.size() || at + END_SIZE + numberAt<2>(tail, at + 20) != tail.size()))
            at = at == 0 ? std::string::npos : tail.rfind(mark, at - 1);
        if (at == std::string::npos)
            throw std::runtime_error(file.string() + " is not a ZIP archive, or its end is missing.");
        std::uint64_t count = numberAt<2>(tail, at + 10), length = numberAt<4>(tail, at + 12), from = numberAt<4>(tail, at + 16);
        std::uint64_t end = size_ - tailSize + at;
        if (count == FULL_16 || length == FULL_32 || from == FULL_32)
        {
            if (end < LOCATOR_SIZE)
                damaged("its list is not there");
            const std::string locator = bytes(end - LOCATOR_SIZE, LOCATOR_SIZE);
            if (numberAt<4>(locator, 0) != LOCATOR_64)
                damaged("its list is not there");
            end = numberAt<8>(locator, 8);
            const std::string wide = bytes(end, END_64_SIZE);
            if (numberAt<4>(wide, 0) != END_64)
                damaged("its list is not there");
            count = numberAt<8>(wide, 32);
            length = numberAt<8>(wide, 40);
            from = numberAt<8>(wide, 48);
        }
        if (from > end || length > end - from || length > 512 * 1024 * 1024 || count > length / CENTRAL_SIZE)
            damaged("its list is not where it should be");
        const std::string list = bytes(from, length);
        std::size_t next = 0;
        for (std::uint64_t i = 0; i < count; ++i)
        {
            if (next + CENTRAL_SIZE > list.size() || numberAt<4>(list, next) != CENTRAL)
                damaged("its list is not readable");
            const std::uint64_t nameLength = numberAt<2>(list, next + 28), extraLength = numberAt<2>(list, next + 30), commentLength = numberAt<2>(list, next + 32);
            if (next + CENTRAL_SIZE + nameLength + extraLength + commentLength > list.size())
                damaged("its list is not readable");
            Entry entry;
            entry.name = list.substr(next + CENTRAL_SIZE, nameLength);
            entry.crc = static_cast<std::uint32_t>(numberAt<4>(list, next + 16));
            std::uint64_t packed = numberAt<4>(list, next + 20);
            entry.size = numberAt<4>(list, next + 24);
            entry.offset = numberAt<4>(list, next + 42);
            entry.readOnly = (numberAt<4>(list, next + 38) & 1) != 0;
            const std::string extra = list.substr(next + CENTRAL_SIZE + nameLength, extraLength);
            for (std::size_t field = 0; field + 4 <= extra.size();)
            {
                const auto kind = numberAt<2>(extra, field);
                const auto size = static_cast<std::size_t>(numberAt<2>(extra, field + 2));
                field += 4;
                if (field + size > extra.size())
                    break;
                if (kind == EXTRA_64)
                {
                    std::size_t place = field;
                    for (std::uint64_t* value : {&entry.size, &packed, &entry.offset})
                        if (*value == FULL_32)
                        {
                            if (place + 8 > field + size)
                                damaged("the size of a file is missing");
                            *value = numberAt<8>(extra, place);
                            place += 8;
                        }
                }
                else if (kind == EXTRA_TIME && size >= 5 && (numberAt<1>(extra, field) & 1) != 0)
                    entry.changedAt = static_cast<std::int64_t>(numberAt<4>(extra, field + 1));
                field += size;
            }
            entry.readable = numberAt<2>(list, next + 10) == 0 && (numberAt<2>(list, next + 8) & 1) == 0 && packed == entry.size;
            entries_.push_back(std::move(entry));
            next += static_cast<std::size_t>(CENTRAL_SIZE + nameLength + extraLength + commentLength);
        }
    }

    std::string Reader::bytes(std::uint64_t from, std::uint64_t count)
    {
        if (from > size_ || count > size_ - from)
            damaged("a part of it is missing");
        std::string result(static_cast<std::size_t>(count), '\0');
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(from));
        in_.read(result.data(), static_cast<std::streamsize>(count));
        if (static_cast<std::uint64_t>(in_.gcount()) != count)
            throw std::runtime_error("The archive cannot be read.");
        return result;
    }

    void Reader::read(const Entry& entry, const fs::path& target, const Progress& progress)
    {
        if (!entry.readable)
            throw std::runtime_error("'" + entry.name + "' is compressed or encrypted.");
        const std::string header = bytes(entry.offset, LOCAL_SIZE);
        if (numberAt<4>(header, 0) != LOCAL)
            damaged("'" + entry.name + "' is not where it should be");
        const std::uint64_t from = entry.offset + LOCAL_SIZE + numberAt<2>(header, 26) + numberAt<2>(header, 28);
        if (from > size_ || entry.size > size_ - from)
            damaged("a part of '" + entry.name + "' is missing");
        std::ofstream out;
        if (!target.empty())
        {
            if (fs::exists(fs::symlink_status(target)))
                throw std::runtime_error(target.string() + " is there already.");
            out.open(target, std::ios::binary);
            if (!out)
                throw std::runtime_error(target.string() + " cannot be written.");
        }
        in_.clear();
        in_.seekg(static_cast<std::streamoff>(from));
        std::vector<char> piece(PIECE);
        std::uint32_t crc = 0;
        for (std::uint64_t left = entry.size; left > 0;)
        {
            const auto wanted = static_cast<std::size_t>(std::min<std::uint64_t>(left, piece.size()));
            in_.read(piece.data(), static_cast<std::streamsize>(wanted));
            if (static_cast<std::size_t>(in_.gcount()) != wanted)
                throw std::runtime_error("The archive cannot be read.");
            crc = crcOf(crc, piece.data(), wanted);
            if (!target.empty())
            {
                out.write(piece.data(), static_cast<std::streamsize>(wanted));
                if (!out)
                    throw std::runtime_error(target.string() + " cannot be written. Is the disk full?");
            }
            left -= wanted;
            if (progress)
                progress(wanted);
        }
        if (crc != entry.crc)
            damaged("'" + entry.name + "' has other bytes than it had");
        if (target.empty())
            return;
        out.close();
        if (!out)
            throw std::runtime_error(target.string() + " cannot be written. Is the disk full?");
        std::error_code ignored; // the time and the mark are not worth giving up for
        if (entry.changedAt > 0)
            fs::last_write_time(target, std::chrono::file_clock::from_sys(std::chrono::sys_seconds(std::chrono::seconds(entry.changedAt))), ignored);
        if (entry.readOnly)
            fs::permissions(target, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove, ignored);
    }
}
