#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace treemd::core::utils
{
    /// Of the program, as "0.1.0".
    [[nodiscard]] const char* appVersion();

    /// A random (version 4) UUID in lower case: 8-4-4-4-12 hexadecimal digits.
    [[nodiscard]] std::string newUuid();
    /// Whether @p text has the form of a UUID, in either case.
    [[nodiscard]] bool isUuid(std::string_view text);

    /// Milliseconds since 1970-01-01 UTC.
    [[nodiscard]] std::int64_t nowMillis();
    /// "2026-12-23 18:05" in local time.
    [[nodiscard]] std::string formatTime(std::int64_t millis);

    [[nodiscard]] std::string trim(std::string_view text);
    [[nodiscard]] std::vector<std::string> split(std::string_view text, char separator);
    [[nodiscard]] std::string join(const std::vector<std::string>& parts, std::string_view separator);
    [[nodiscard]] bool startsWith(std::string_view text, std::string_view prefix);

    /// Lower case of the letters of Latin, Greek and Cyrillic scripts in UTF-8; other characters stay. Two titles are
    /// "the same name" when their folded forms are equal.
    [[nodiscard]] std::string foldCase(std::string_view text);
    /// foldCase() without the diacritics of Latin letters: what quick filters compare, so that "rada" finds "Řada".
    [[nodiscard]] std::string searchKey(std::string_view text);

    /// The number of bytes of the UTF-8 character that starts at @p text[at]; 1 for a broken one.
    [[nodiscard]] int utf8Length(std::string_view text, std::size_t at);
    /// Counts words as runs of characters between white space.
    [[nodiscard]] int countWords(std::string_view text);
    /// Counts characters (code points), not bytes.
    [[nodiscard]] int countCharacters(std::string_view text);

    /// "%20" and the like as the characters they stand for.
    [[nodiscard]] std::string percentDecoded(std::string_view text);

    /// A file name without what file systems refuse (path separators, control characters, leading dots and blanks) and
    /// without "[", "]" and "|", which cannot stand in a link. Never empty.
    [[nodiscard]] std::string sanitizeFileName(std::string_view name);
    /// "12 kB", "3.4 MB".
    [[nodiscard]] std::string formatSize(std::int64_t bytes);
}
