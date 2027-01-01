#include "treemd/core/Pdf.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>

#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::pdf
{
    using namespace treemd::core::utils;
    namespace
    {
        /// Something in the file is not as it should be; another way may still find what is looked for.
        struct Bad : std::runtime_error
        {
            Bad() : std::runtime_error("The PDF is damaged and cannot be read.") {}
        };
        constexpr int DEEPEST = 200;
        constexpr std::size_t MOST_UNPACKED = 256 * 1024 * 1024, MOST_IN_CONTENT = 32 * 1024 * 1024, MOST_PAGES = 200'000;
        constexpr int HIGHEST = 8'388'607; ///< number of an object, by the standard

        // --- inflate ------------------------------------------------------------------------------------------------------------

        class Inflater
        {
        public:
            Inflater(std::string_view data, std::size_t most) : data_(data), most_(most) {}
            std::string run()
            {
                if (data_.size() >= 2 && (data_[0] & 0x0F) == 8 && ((static_cast<unsigned char>(data_[0]) << 8) | static_cast<unsigned char>(data_[1])) % 31 == 0)
                    at_ = 2;
                try
                {
                    for (bool isLast = false; !isLast;)
                    {
                        isLast = bits(1) == 1;
                        switch (bits(2))
                        {
                        case 0: stored(); break;
                        case 1: fixed(); break;
                        case 2: dynamic(); break;
                        default: throw Bad();
                        }
                    }
                    end_ = at_ - static_cast<std::size_t>(held_ / 8);
                }
                catch (const Bad&)
                {
                    // What was unpacked until here is all there is.
                }
                return std::move(out_);
            }
            /// Where the data end, without the sum that may follow; none before run(), or if they are damaged.
            [[nodiscard]] std::optional<std::size_t> end() const { return end_; }

        private:
            struct Code
            {
                std::array<std::uint16_t, 16> count{};
                std::array<std::uint16_t, 320> symbol{};
                Code(const std::uint8_t* lengths, std::size_t size)
                {
                    for (std::size_t i = 0; i < size; ++i)
                        ++count[lengths[i]];
                    count[0] = 0;
                    std::array<std::uint16_t, 16> offset{};
                    for (std::size_t i = 1; i < 15; ++i)
                        offset[i + 1] = static_cast<std::uint16_t>(offset[i] + count[i]);
                    for (std::size_t i = 0; i < size; ++i)
                        if (lengths[i] != 0)
                            symbol[offset[lengths[i]]++] = static_cast<std::uint16_t>(i);
                }
            };

            unsigned bits(int count)
            {
                while (held_ < count)
                {
                    if (at_ >= data_.size())
                        throw Bad();
                    hold_ |= static_cast<std::uint32_t>(static_cast<unsigned char>(data_[at_++])) << held_;
                    held_ += 8;
                }
                const unsigned result = hold_ & ((1U << count) - 1);
                hold_ >>= count;
                held_ -= count;
                return result;
            }
            unsigned next(const Code& code)
            {
                int value = 0, first = 0, index = 0;
                for (std::size_t length = 1; length <= 15; ++length)
                {
                    value |= static_cast<int>(bits(1));
                    const int count = code.count[length];
                    if (value - count < first)
                        return code.symbol[static_cast<std::size_t>(index + value - first)];
                    index += count;
                    first = (first + count) << 1;
                    value <<= 1;
                }
                throw Bad();
            }
            void put(char byte)
            {
                if (out_.size() >= most_)
                    throw Bad();
                out_ += byte;
            }
            void stored()
            {
                hold_ = 0;
                held_ = 0;
                const unsigned size = bits(16), inverse = bits(16);
                if (size != (~inverse & 0xFFFFU))
                    throw Bad();
                for (unsigned i = 0; i < size; ++i)
                {
                    if (at_ >= data_.size())
                        throw Bad();
                    put(data_[at_++]);
                }
            }
            void fixed()
            {
                std::array<std::uint8_t, 288> lengths{};
                for (std::size_t i = 0; i < 288; ++i)
                    lengths[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
                std::array<std::uint8_t, 30> distances{};
                distances.fill(5);
                codes(Code(lengths.data(), lengths.size()), Code(distances.data(), distances.size()));
            }
            void dynamic()
            {
                constexpr std::array<std::uint8_t, 19> ORDER{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
                const std::size_t literals = bits(5) + 257, distances = bits(5) + 1, lengthCodes = bits(4) + 4;
                std::array<std::uint8_t, 320> lengths{};
                for (std::size_t i = 0; i < lengthCodes; ++i)
                    lengths[ORDER[i]] = static_cast<std::uint8_t>(bits(3));
                const Code code(lengths.data(), 19);
                lengths.fill(0);
                for (std::size_t i = 0; i < literals + distances;)
                {
                    const unsigned symbol = next(code);
                    if (symbol < 16)
                    {
                        lengths[i++] = static_cast<std::uint8_t>(symbol);
                        continue;
                    }
                    if (symbol == 16 && i == 0)
                        throw Bad();
                    const std::uint8_t value = symbol == 16 ? lengths[i - 1] : std::uint8_t{0};
                    std::size_t times = symbol == 16 ? 3 + bits(2) : symbol == 17 ? 3 + bits(3) : 11 + bits(7);
                    if (i + times > literals + distances)
                        throw Bad();
                    while (times-- > 0)
                        lengths[i++] = value;
                }
                codes(Code(lengths.data(), literals), Code(lengths.data() + literals, distances));
            }
            void codes(const Code& literals, const Code& distances)
            {
                constexpr std::array<std::uint16_t, 29> LENGTH{3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
                constexpr std::array<std::uint8_t, 29> LENGTH_BITS{0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
                constexpr std::array<std::uint16_t, 30> DISTANCE{1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
                while (true)
                {
                    const unsigned symbol = next(literals);
                    if (symbol < 256)
                        put(static_cast<char>(symbol));
                    else if (symbol == 256)
                        return;
                    else
                    {
                        if (symbol > 285)
                            throw Bad();
                        std::size_t length = LENGTH[symbol - 257] + bits(LENGTH_BITS[symbol - 257]);
                        const unsigned which = next(distances);
                        if (which > 29)
                            throw Bad();
                        const std::size_t distance = DISTANCE[which] + bits(which < 4 ? 0 : static_cast<int>(which) / 2 - 1);
                        if (distance > out_.size())
                            throw Bad();
                        while (length-- > 0)
                            put(out_[out_.size() - distance]);
                    }
                }
            }

            std::string_view data_;
            std::size_t most_, at_ = 0;
            std::uint32_t hold_ = 0;
            int held_ = 0;
            std::optional<std::size_t> end_;
            std::string out_;
        };

        // --- other ways to pack ---------------------------------------------------------------------------------------------------

        std::string fromHex(std::string_view data)
        {
            std::string out;
            int first = -1;
            for (const char c : data)
            {
                const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (c == '>')
                    break;
                if (digit < 0)
                    continue;
                if (first >= 0)
                    out += static_cast<char>(first * 16 + digit);
                first = first >= 0 ? -1 : digit;
            }
            if (first >= 0)
                out += static_cast<char>(first * 16);
            return out;
        }

        std::string fromAscii85(std::string_view data)
        {
            std::string out;
            std::uint32_t value = 0;
            int held = 0;
            const auto put = [&](int bytes) {
                for (int i = 0; i < bytes; ++i)
                    out += static_cast<char>(value >> (24 - 8 * i));
                value = 0;
                held = 0;
            };
            for (const char c : data)
            {
                if (c == '~')
                    break;
                if (c == 'z' && held == 0)
                    put(4);
                if (c < '!' || c > 'u')
                    continue;
                value = value * 85 + static_cast<std::uint32_t>(c - '!');
                if (++held == 5)
                    put(4);
            }
            if (const int rest = held; rest > 1)
            {
                while (held++ < 5)
                    value = value * 85 + 84;
                put(rest - 1);
            }
            return out;
        }

        /// @p end: gets the place after the sign for the end, if there is one.
        std::string fromRunLength(std::string_view data, std::size_t most, std::optional<std::size_t>* end = nullptr)
        {
            std::string out;
            for (std::size_t at = 0; at < data.size() && out.size() < most;)
            {
                const std::size_t length = static_cast<unsigned char>(data[at++]);
                if (length == 128 && end != nullptr)
                    *end = at;
                if (length == 128 || at == data.size())
                    break;
                if (length < 128)
                {
                    out += data.substr(at, length + 1);
                    at += length + 1;
                }
                else
                    out.append(257 - length, data[at++]);
            }
            return out;
        }

        /// @p early: 1 if codes get longer one code before they have to, which is usual. @p end: as for fromRunLength().
        std::string fromLzw(std::string_view data, std::size_t early, std::size_t most, std::optional<std::size_t>* end = nullptr)
        {
            std::string out;
            std::vector<std::pair<std::size_t, std::size_t>> words; // where they stand in what has come out, and how long they are; from 258
            std::pair<std::size_t, std::size_t> before{0, 0};
            std::uint32_t hold = 0;
            unsigned held = 0, width = 9;
            for (const char& c : data)
            {
                hold = (hold << 8) | static_cast<unsigned char>(c);
                held += 8;
                if (held < width)
                    continue;
                held -= width;
                const std::size_t code = (hold >> held) & ((1U << width) - 1);
                if (code == 257 && end != nullptr)
                    *end = static_cast<std::size_t>(&c - data.data()) + 1;
                if (code == 257 || out.size() >= most)
                    break;
                if (code == 256)
                {
                    words.clear();
                    before = {0, 0};
                    width = 9;
                    continue;
                }
                const std::pair<std::size_t, std::size_t> here{out.size(), code < 256 ? 1 : code - 258 < words.size() ? words[code - 258].second : before.second + 1};
                if (code < 256)
                    out += static_cast<char>(code);
                else if (code - 258 < words.size() || (code - 258 == words.size() && before.second > 0))
                {
                    const std::size_t from = code - 258 < words.size() ? words[code - 258].first : before.first;
                    for (std::size_t i = 0; i < here.second; ++i)
                        out += out[from + i];
                }
                else
                    break; // damaged; what was there until now may do
                if (before.second > 0 && words.size() < 4096 - 258)
                    words.emplace_back(before.first, before.second + 1); // the word before with the first letter of this one, which comes right after it
                before = here;
                const std::size_t next = 258 + words.size() + early;
                width = next >= 2048 ? 12 : next >= 1024 ? 11 : next >= 512 ? 10 : 9;
            }
            return out;
        }

        // --- where packed data end, for those that are not unpacked here -----------------------------------------------------------

        std::optional<std::size_t> endOfJpeg(std::string_view data)
        {
            const auto byte = [data](std::size_t at) { return static_cast<unsigned char>(data[at]); };
            if (!data.starts_with("\xFF\xD8"))
                return std::nullopt;
            for (std::size_t at = 2; at + 3 < data.size() || (at + 1 < data.size() && byte(at + 1) == 0xD9);)
            {
                if (byte(at) != 0xFF)
                    return std::nullopt;
                const unsigned kind = byte(at + 1);
                if (kind == 0xD9)
                    return at + 2;
                if (kind == 0xFF)
                    ++at;
                else if (kind == 0x01 || (kind >= 0xD0 && kind <= 0xD7))
                    at += 2;
                else
                {
                    at += 2 + (std::size_t{byte(at + 2)} << 8) + byte(at + 3);
                    if (kind == 0xDA) // what comes until the next mark is the picture
                        while (at + 1 < data.size() && (byte(at) != 0xFF || byte(at + 1) == 0 || (byte(at + 1) >= 0xD0 && byte(at + 1) <= 0xD7)))
                            ++at;
                }
            }
            return std::nullopt;
        }

        /// Two signs for the end of a line, one after the other: no picture has them before its end.
        std::optional<std::size_t> endOfFax(std::string_view data, bool isMixed)
        {
            const std::uint32_t wanted = isMixed ? 0x3001 : 0x1001, all = isMixed ? 0x1FFFFFF : 0xFFFFFF; // with a bit between them, or without
            std::uint32_t hold = all;
            for (std::size_t at = 0; at < data.size(); ++at)
                for (int bit = 7; bit >= 0; --bit)
                {
                    hold = ((hold << 1) | ((static_cast<unsigned char>(data[at]) >> bit) & 1U)) & all;
                    if (hold == wanted)
                        return at + 1;
                }
            return std::nullopt;
        }

        // --- the language of the files ----------------------------------------------------------------------------------------------

        struct Value
        {
            enum class Kind
            {
                Plain, ///< a number, a text, true, null: kept as it is written
                Name,  ///< @p text without the slash, as it is written
                List,
                Dictionary,
                Reference
            };
            Kind kind = Kind::Plain;
            std::string text = "null";
            int number = 0; ///< Reference
            std::vector<Value> items;
            std::vector<std::pair<std::string, Value>> entries;
            std::optional<std::string_view> stream; ///< the data that come after a dictionary

            [[nodiscard]] const Value* find(std::string_view key) const
            {
                for (const auto& [name, value] : entries)
                    if (name == key)
                        return &value;
                return nullptr;
            }
            [[nodiscard]] bool isName(std::string_view name) const { return kind == Kind::Name && text == name; }
            [[nodiscard]] bool isNull() const { return kind == Kind::Plain && text == "null"; }
            /// A whole number that is not negative.
            [[nodiscard]] std::optional<std::size_t> size() const
            {
                std::size_t value = 0;
                const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
                return kind == Kind::Plain && error == std::errc() && end == text.data() + text.size() ? std::optional(value) : std::nullopt;
            }
        };

        bool isSpace(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == '\0'; }
        bool isRegular(char c) { return !isSpace(c) && std::string_view("()<>[]{}/%").find(c) == std::string_view::npos; }
        bool isDigit(char c) { return c >= '0' && c <= '9'; }

        /// "#41" in a name stands for "A".
        std::string plainName(std::string_view name)
        {
            std::string plain;
            for (std::size_t i = 0; i < name.size(); ++i)
                if (const std::string sign = name[i] == '#' && i + 2 < name.size() ? fromHex(name.substr(i + 1, 2)) : ""; !sign.empty())
                {
                    plain += sign;
                    i += 2;
                }
                else
                    plain += name[i];
            return plain;
        }
        /// Of entries with the same name the last one counts. The standard leaves it open, and most programs do so; some programs of
        /// TeX add to the resources of a page by writing them once more.
        void keepLast(std::vector<std::pair<std::string, Value>>& entries)
        {
            std::set<std::string> names;
            std::vector<bool> isKept(entries.size());
            for (std::size_t i = entries.size(); i-- > 0;)
                isKept[i] = names.insert(plainName(entries[i].first)).second;
            if (names.size() == entries.size())
                return;
            std::size_t kept = 0;
            for (std::size_t i = 0; i < entries.size(); ++i)
                if (isKept[i])
                {
                    if (kept != i)
                        entries[kept] = std::move(entries[i]);
                    ++kept;
                }
            entries.resize(kept);
        }

        class Parser
        {
        public:
            Parser(std::string_view text, std::size_t at) : text_(text), at_(std::min(at, text.size())) {}

            void skipSpace()
            {
                for (; at_ < text_.size(); ++at_)
                    if (text_[at_] == '%')
                        while (at_ + 1 < text_.size() && text_[at_ + 1] != '\n' && text_[at_ + 1] != '\r')
                            ++at_;
                    else if (!isSpace(text_[at_]))
                        return;
            }
            /// Goes over this word, if it comes next.
            bool word(std::string_view wanted)
            {
                skipSpace();
                if (text_.substr(at_, wanted.size()) != wanted || (at_ + wanted.size() < text_.size() && isRegular(text_[at_ + wanted.size()]) && isRegular(wanted.back())))
                    return false;
                at_ += wanted.size();
                return true;
            }
            std::optional<std::size_t> number()
            {
                skipSpace();
                std::size_t end = at_;
                while (end < text_.size() && isDigit(text_[end]))
                    ++end;
                std::size_t value = 0;
                if (end == at_ || std::from_chars(text_.data() + at_, text_.data() + end, value).ec != std::errc())
                    return std::nullopt;
                at_ = end;
                return value;
            }
            Value value(int depth = 0)
            {
                if (depth > DEEPEST)
                    throw Bad();
                skipSpace();
                if (at_ >= text_.size())
                    throw Bad();
                Value result;
                const std::size_t begin = at_;
                switch (text_[at_])
                {
                case '/':
                    ++at_;
                    while (at_ < text_.size() && isRegular(text_[at_]))
                        ++at_;
                    result.kind = Value::Kind::Name;
                    result.text = text_.substr(begin + 1, at_ - begin - 1);
                    return result;
                case '(': {
                    int open = 0;
                    for (; at_ < text_.size(); ++at_)
                        if (text_[at_] == '\\')
                            ++at_;
                        else if (text_[at_] == '(')
                            ++open;
                        else if (text_[at_] == ')' && --open == 0)
                        {
                            ++at_;
                            result.text = text_.substr(begin, at_ - begin);
                            return result;
                        }
                    throw Bad();
                }
                case '[':
                    ++at_;
                    result.kind = Value::Kind::List;
                    while (!word("]"))
                        result.items.push_back(value(depth + 1));
                    return result;
                case '<':
                    if (text_.substr(at_, 2) == "<<")
                    {
                        at_ += 2;
                        result.kind = Value::Kind::Dictionary;
                        while (!word(">>"))
                        {
                            const Value key = value(depth + 1);
                            if (key.kind != Value::Kind::Name)
                                throw Bad();
                            Value of = value(depth + 1);
                            result.entries.emplace_back(key.text, std::move(of));
                        }
                        keepLast(result.entries);
                        return result;
                    }
                    at_ = text_.find('>', at_);
                    if (at_ == std::string_view::npos)
                        throw Bad();
                    ++at_;
                    result.text = text_.substr(begin, at_ - begin);
                    return result;
                default:
                    break;
                }
                while (at_ < text_.size() && isRegular(text_[at_]))
                    ++at_;
                if (at_ == begin)
                    throw Bad();
                result.text = text_.substr(begin, at_ - begin);
                if (const auto id = result.size(); id && *id <= static_cast<std::size_t>(HIGHEST))
                {
                    const std::size_t after = at_;
                    if (number() && word("R"))
                    {
                        result.kind = Value::Kind::Reference;
                        result.number = static_cast<int>(*id);
                        return result;
                    }
                    at_ = after;
                }
                return result;
            }
            [[nodiscard]] std::size_t at() const { return at_; }

        private:
            std::string_view text_;
            std::size_t at_;
        };
    }

    struct Document::File
    {
        struct Place
        {
            bool isPacked = false;
            std::size_t offset = 0; ///< in the file; if packed, the number of the object that has it
        };
        struct Page
        {
            int number = 0;
            std::vector<std::pair<std::string, Value>> inherited;
        };
        struct Pack
        {
            std::string data;
            std::map<int, std::size_t> offsets;
        };

        std::string bytes;
        std::size_t start = 0; ///< of the header, which the offsets count from
        std::map<int, Place> places;
        Value trailer;
        std::vector<Page> pages;
        std::set<int> tree; ///< the pages and their groups
        bool isSearched = false; ///< the tables were not used
        mutable std::map<int, Value> objects;
        mutable std::map<int, Pack> packs;
        mutable std::set<int> beingRead;
        // About the pages that are picked.
        mutable bool isIncomplete = false;                                       ///< something of them could not be read
        mutable bool isUnsure = false;                                           ///< it cannot be told what belongs to them
        mutable bool areAll = false;                                             ///< there are no others
        mutable std::map<std::string, std::set<std::string>> shown;              ///< signs of fonts of type 3; see signsOf()
        mutable std::set<std::tuple<const Value*, const Value*, const Value*>> gone; ///< contents that goThrough() knows, with their resources and the font
        mutable std::set<std::tuple<const Value*, const Value*, std::size_t>> codes;
        [[nodiscard]] bool keepsAll() const { return isUnsure && areAll; }

        // --- objects ----------------------------------------------------------------------------------------------------------

        [[nodiscard]] const Value& follow(const Value& value) const { return value.kind == Value::Kind::Reference ? object(value.number) : value; }
        /// The value of a dictionary, or null.
        [[nodiscard]] const Value& of(const Value& dictionary, std::string_view key) const
        {
            static const Value NONE;
            const Value* found = dictionary.find(key);
            return found != nullptr ? follow(*found) : NONE;
        }

        /// The object at a place of the file, whatever number it has there.
        [[nodiscard]] std::pair<int, Value> objectAt(std::size_t offset) const
        {
            Parser parser(bytes, offset);
            const auto number = parser.number();
            if (!number || *number > static_cast<std::size_t>(HIGHEST) || !parser.number() || !parser.word("obj"))
                throw Bad();
            Value value = parser.value();
            if (value.kind == Value::Kind::Dictionary && parser.word("stream"))
            {
                std::size_t begin = parser.at();
                if (begin < bytes.size() && bytes[begin] == '\r')
                    ++begin;
                if (begin < bytes.size() && bytes[begin] == '\n')
                    ++begin;
                std::optional<std::size_t> size;
                try
                {
                    size = of(value, "Length").size();
                }
                catch (const Bad&)
                {
                    // It is found by its end.
                }
                if (!size || *size > bytes.size() - begin || !Parser(bytes, begin + *size).word("endstream"))
                {
                    const std::size_t end = bytes.find("endstream", begin);
                    if (end == std::string::npos)
                        throw Bad();
                    size = end - begin;
                }
                value.stream = std::string_view(bytes).substr(begin, *size);
            }
            return {static_cast<int>(*number), std::move(value)};
        }

        [[nodiscard]] const Value& object(int number, int depth = 0) const
        {
            static const Value NONE;
            if (const auto known = objects.find(number); known != objects.end())
                return known->second;
            const auto place = places.find(number);
            if (place == places.end() || depth > DEEPEST || !beingRead.insert(number).second)
                return NONE;
            struct Done
            {
                std::set<int>& numbers;
                int number;
                ~Done() { numbers.erase(number); }
            } const done{beingRead, number};
            Value value;
            if (place->second.isPacked)
            {
                const Pack& pack = packOf(static_cast<int>(place->second.offset));
                const auto offset = pack.offsets.find(number);
                if (offset == pack.offsets.end())
                    return NONE;
                value = Parser(pack.data, offset->second).value();
            }
            else
            {
                auto [found, read] = objectAt(place->second.offset);
                if (found != number)
                    throw Bad();
                value = std::move(read);
            }
            if (value.kind == Value::Kind::Reference) // to another object, instead of a value of its own
                value = object(value.number, depth + 1);
            return objects.emplace(number, std::move(value)).first->second;
        }

        /// What a stream is when it is unpacked, for those that belong to the structure of the file or tell what is drawn.
        [[nodiscard]] std::string unpacked(const Value& stream) const
        {
            const Value &filter = of(stream, "Filter"), &given = of(stream, "DecodeParms");
            const std::vector<Value> filters = filter.isNull() ? std::vector<Value>{} : filter.kind == Value::Kind::List ? filter.items : std::vector<Value>{filter};
            std::string data(*stream.stream);
            for (std::size_t i = 0; i < filters.size(); ++i)
            {
                const Value& name = follow(filters[i]);
                const Value parameters = given.kind != Value::Kind::List ? given : i < given.items.size() ? follow(given.items[i]) : Value();
                const auto isOne = [&name](const char* full, const char* brief) { return name.isName(full) || name.isName(brief); };
                if (isOne("FlateDecode", "Fl"))
                    data = unpredicted(Inflater(data, MOST_UNPACKED).run(), parameters);
                else if (isOne("LZWDecode", "LZW"))
                    data = unpredicted(fromLzw(data, of(parameters, "EarlyChange").size().value_or(1), MOST_UNPACKED), parameters);
                else if (isOne("ASCII85Decode", "A85"))
                    data = fromAscii85(data);
                else if (isOne("ASCIIHexDecode", "AHx"))
                    data = fromHex(data);
                else if (isOne("RunLengthDecode", "RL"))
                    data = fromRunLength(data, MOST_UNPACKED);
                else
                    throw Bad();
            }
            return data;
        }
        /// Rows may be written as the difference to what is beside or above.
        [[nodiscard]] std::string unpredicted(std::string data, const Value& parameters) const
        {
            const std::size_t predictor = of(parameters, "Predictor").size().value_or(1);
            if (predictor < 2)
                return data;
            const auto number = [&](const char* key, std::size_t otherwise) { return std::min<std::size_t>(of(parameters, key).size().value_or(otherwise), 1 << 20); };
            const std::size_t colors = number("Colors", 1), bits = number("BitsPerComponent", 8), columns = number("Columns", 1);
            const std::size_t step = std::max<std::size_t>(1, colors * bits / 8), row = (colors * bits * columns + 7) / 8;
            if (predictor < 10 || row == 0)
                throw Bad();
            std::string plain;
            std::string before(row, '\0');
            for (std::size_t at = 0; at + row < data.size(); at += row + 1)
            {
                std::string line = data.substr(at + 1, row);
                for (std::size_t i = 0; i < row; ++i)
                {
                    const int left = i >= step ? static_cast<unsigned char>(line[i - step]) : 0, up = static_cast<unsigned char>(before[i]), corner = i >= step ? static_cast<unsigned char>(before[i - step]) : 0;
                    int guess = 0;
                    switch (data[at])
                    {
                    case 1: guess = left; break;
                    case 2: guess = up; break;
                    case 3: guess = (left + up) / 2; break;
                    case 4: {
                        const int sum = left + up - corner, a = std::abs(sum - left), b = std::abs(sum - up), c = std::abs(sum - corner);
                        guess = a <= b && a <= c ? left : b <= c ? up : corner;
                        break;
                    }
                    default: break;
                    }
                    line[i] = static_cast<char>(static_cast<unsigned char>(line[i]) + guess);
                }
                plain += line;
                before = std::move(line);
            }
            return plain;
        }

        [[nodiscard]] const Pack& packOf(int number) const
        {
            if (const auto known = packs.find(number); known != packs.end())
                return known->second;
            const auto place = places.find(number);
            if (place == places.end() || place->second.isPacked)
                throw Bad();
            const Value& stream = object(number);
            if (!stream.stream)
                throw Bad();
            Pack pack{unpacked(stream), {}};
            const std::size_t count = of(stream, "N").size().value_or(0), first = of(stream, "First").size().value_or(0);
            Parser parser(pack.data, 0);
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto id = parser.number(), offset = parser.number();
                if (!id || !offset || *id > static_cast<std::size_t>(HIGHEST))
                    break;
                pack.offsets.emplace(static_cast<int>(*id), first + *offset);
            }
            return packs.emplace(number, std::move(pack)).first->second;
        }

        // --- where the objects are ----------------------------------------------------------------------------------------------

        void addTrailer(const Value& found)
        {
            trailer.kind = Value::Kind::Dictionary;
            for (const auto& [key, value] : found.entries)
                if (trailer.find(key) == nullptr) // the newest one comes first
                    trailer.entries.emplace_back(key, value);
        }

        void readTables()
        {
            const std::size_t word = bytes.rfind("startxref");
            if (word == std::string::npos)
                throw Bad();
            std::vector<std::size_t> waiting;
            if (const auto first = Parser(bytes, word + 9).number())
                waiting.push_back(*first);
            std::set<std::size_t> seen;
            for (std::size_t i = 0; i < waiting.size(); ++i)
            {
                if (!seen.insert(waiting[i]).second)
                    continue;
                if (waiting[i] > bytes.size() - start)
                    throw Bad();
                Parser parser(bytes, start + waiting[i]);
                Value found;
                if (parser.word("xref"))
                {
                    while (!parser.word("trailer"))
                    {
                        const auto first = parser.number(), count = parser.number();
                        if (!first || !count || *first > static_cast<std::size_t>(HIGHEST))
                            throw Bad();
                        for (std::size_t each = 0; each < *count; ++each)
                        {
                            const auto offset = parser.number();
                            if (!offset || !parser.number())
                                throw Bad();
                            if (parser.word("n"))
                                places.emplace(static_cast<int>(std::min<std::size_t>(*first + each, HIGHEST)), Place{false, start + *offset});
                            else if (!parser.word("f"))
                                throw Bad();
                        }
                    }
                    found = parser.value();
                    if (const Value* hybrid = found.find("XRefStm"))
                        if (const auto offset = hybrid->size())
                            waiting.insert(waiting.begin() + static_cast<std::ptrdiff_t>(i) + 1, *offset);
                }
                else
                {
                    found = objectAt(start + waiting[i]).second;
                    readTableStream(found);
                }
                addTrailer(found);
                if (const Value* previous = found.find("Prev"))
                    if (const auto offset = previous->size())
                        waiting.push_back(*offset);
            }
        }

        void readTableStream(const Value& stream)
        {
            const Value* widths = stream.find("W");
            if (!stream.stream || widths == nullptr || widths->items.size() < 3)
                throw Bad();
            std::array<std::size_t, 3> width{};
            for (std::size_t i = 0; i < 3; ++i)
                if (width[i] = widths->items[i].size().value_or(9); width[i] > 8)
                    throw Bad();
            std::vector<std::size_t> ranges;
            if (const Value* index = stream.find("Index"))
                for (const auto& each : index->items)
                    ranges.push_back(each.size().value_or(0));
            if (ranges.size() < 2)
                ranges = {0, of(stream, "Size").size().value_or(0)};
            const std::string data = unpacked(stream);
            std::size_t at = 0;
            const auto field = [&](std::size_t i, std::size_t otherwise) {
                std::size_t value = width[i] == 0 ? otherwise : 0;
                for (std::size_t each = 0; each < width[i]; ++each)
                    value = (value << 8) | static_cast<unsigned char>(data[at++]);
                return value;
            };
            const std::size_t row = width[0] + width[1] + width[2];
            for (std::size_t range = 0; range + 1 < ranges.size(); range += 2)
                for (std::size_t i = 0; i < ranges[range + 1] && row > 0 && at + row <= data.size(); ++i)
                {
                    const std::size_t kind = field(0, 1), offset = field(1, 0);
                    (void)field(2, 0);
                    if ((kind != 1 && kind != 2) || ranges[range] + i > static_cast<std::size_t>(HIGHEST) || (kind == 2 && offset > static_cast<std::size_t>(HIGHEST)) || (kind == 1 && offset > bytes.size()))
                        continue;
                    places.emplace(static_cast<int>(ranges[range] + i), kind == 1 ? Place{false, start + offset} : Place{true, offset});
                }
        }

        /// Looks through the whole file for objects, as the tables are missing or wrong.
        void searchObjects()
        {
            isSearched = true;
            places.clear();
            objects.clear();
            packs.clear();
            trailer = {};
            const std::string_view all = bytes;
            for (std::size_t at = all.find("obj"); at != std::string_view::npos; at = all.find("obj", at + 3))
            {
                std::size_t i = at;
                const auto back = [&](auto test) {
                    const std::size_t end = i;
                    while (i > 0 && test(all[i - 1]))
                        --i;
                    return end - i;
                };
                (void)back(isSpace);
                if (back(isDigit) == 0 || back(isSpace) == 0 || back(isDigit) == 0)
                    continue;
                if (const auto number = Parser(all, i).number(); number && *number <= static_cast<std::size_t>(HIGHEST))
                    places[static_cast<int>(*number)] = {false, i}; // the last one is the newest
            }
            std::vector<Value> trailers;
            for (std::size_t at = all.rfind("trailer"); at != std::string_view::npos; at = at == 0 ? std::string_view::npos : all.rfind("trailer", at - 1))
                try
                {
                    addTrailer(Parser(all, at + 7).value());
                }
                catch (const Bad&)
                {
                    continue;
                }
            const auto plain = places;
            for (const auto& [number, place] : plain)
                try
                {
                    const Value& value = object(number);
                    const Value* type = value.find("Type");
                    if (type == nullptr)
                        continue;
                    if (type->isName("XRef"))
                        addTrailer(value);
                    else if (type->isName("ObjStm"))
                        for (const auto& [id, offset] : packOf(number).offsets)
                            if (!plain.contains(id))
                                places[id] = {true, static_cast<std::size_t>(number)};
                }
                catch (const Bad&)
                {
                    continue; // this one is lost
                }
            if (of(trailer, "Root").kind != Value::Kind::Dictionary)
                for (const auto& [number, place] : places)
                    try
                    {
                        if (const Value* type = object(number).find("Type"); type != nullptr && type->isName("Catalog"))
                        {
                            Value root;
                            root.kind = Value::Kind::Reference;
                            root.number = number;
                            std::erase_if(trailer.entries, [](const auto& entry) { return entry.first == "Root"; });
                            trailer.entries.emplace_back("Root", root);
                        }
                    }
                    catch (const Bad&)
                    {
                        continue;
                    }
        }

        // --- what a page needs --------------------------------------------------------------------------------------------------------

        /// Like follow(), but what cannot be read is null: the rest of the page may still be good.
        [[nodiscard]] const Value& look(const Value& value) const
        {
            static const Value NONE;
            try
            {
                return follow(value);
            }
            catch (const Bad&)
            {
                isIncomplete = true;
                return NONE;
            }
        }
        [[nodiscard]] const Value& look(const Value& dictionary, std::string_view key) const
        {
            static const Value NONE;
            const Value* found = dictionary.find(key);
            return found != nullptr ? look(*found) : NONE;
        }

        /// The names that a content uses, each with the operator that gets it.
        using Uses = std::set<std::pair<std::string, std::string>>;
        /// How many numbers a color has.
        [[nodiscard]] std::optional<std::size_t> partsOf(const Value& colors, const Value& resources, int depth = 0) const
        {
            static const std::map<std::string, std::size_t, std::less<>> KNOWN{{"G", 1}, {"DeviceGray", 1}, {"CalGray", 1}, {"I", 1}, {"Indexed", 1}, {"Separation", 1}, {"RGB", 3}, {"DeviceRGB", 3}, {"CalRGB", 3}, {"Lab", 3}, {"CMYK", 4}, {"DeviceCMYK", 4}};
            const bool isList = colors.kind == Value::Kind::List && !colors.items.empty();
            const Value& name = isList ? look(colors.items[0]) : colors;
            if (name.kind != Value::Kind::Name || depth > 3)
                return std::nullopt;
            if (const auto known = KNOWN.find(name.text); known != KNOWN.end())
                return known->second;
            if (isList && colors.items.size() > 1 && name.isName("ICCBased"))
                return look(look(colors.items[1]), "N").size();
            if (isList && colors.items.size() > 1 && name.isName("DeviceN"))
                return look(colors.items[1]).items.size();
            for (const auto& [key, value] : look(resources, "ColorSpace").entries)
                if (plainName(key) == plainName(name.text))
                    return partsOf(look(value), resources, depth + 1);
            return std::nullopt;
        }
        /// How long the data of a picture within a content are, by its size or by the way they are packed.
        [[nodiscard]] std::optional<std::size_t> lengthOfPicture(const Value& picture, std::string_view data, const Value& resources) const
        {
            const auto of = [&picture](const char* brief, const char* name) -> const Value& {
                static const Value NONE;
                const Value* found = picture.find(brief) != nullptr ? picture.find(brief) : picture.find(name);
                return found != nullptr ? *found : NONE;
            };
            const auto first = [](const Value& value) -> const Value& { return value.kind == Value::Kind::List && !value.items.empty() ? value.items[0] : value; };
            const Value &filter = first(of("F", "Filter")), &parameters = first(of("DP", "DecodeParms"));
            std::optional<std::size_t> end;
            if (filter.kind != Value::Kind::Name)
            {
                constexpr std::size_t MOST = 1 << 20;
                const bool isMask = of("IM", "ImageMask").text == "true";
                const auto width = of("W", "Width").size(), height = of("H", "Height").size(), bits = isMask ? 1 : of("BPC", "BitsPerComponent").size(), parts = isMask ? 1 : partsOf(of("CS", "ColorSpace"), resources);
                if (width && height && bits && parts && *width <= MOST && *height <= MOST && *bits <= 16 && *parts <= 32)
                    end = (*width * *bits * *parts + 7) / 8 * *height;
            }
            else if (const std::string& name = filter.text; name == "Fl" || name == "FlateDecode")
            {
                Inflater inflater(data, MOST_IN_CONTENT);
                (void)inflater.run();
                end = inflater.end();
            }
            else if (name == "LZW" || name == "LZWDecode")
                (void)fromLzw(data, look(parameters, "EarlyChange").size().value_or(1), MOST_IN_CONTENT, &end);
            else if (name == "RL" || name == "RunLengthDecode")
                (void)fromRunLength(data, MOST_IN_CONTENT, &end);
            else if (name == "DCT" || name == "DCTDecode")
                end = endOfJpeg(data);
            else if (name == "CCF" || name == "CCITTFaxDecode")
            {
                const std::string& kind = look(parameters, "K").text;
                if (look(parameters, "EndOfBlock").text != "false")
                    end = endOfFax(data, kind != "null" && !kind.starts_with('-') && kind != "0");
            }
            else if (const bool isHex = name == "AHx" || name == "ASCIIHexDecode"; isHex || name == "A85" || name == "ASCII85Decode")
                if (const std::size_t sign = data.find(isHex ? ">" : "~>"); sign != std::string_view::npos)
                    end = sign + (isHex ? 1 : 2);
            return end && *end <= data.size() ? end : std::nullopt;
        }
        /// The place after the "EI" of a picture whose data begin after @p at.
        [[nodiscard]] std::optional<std::size_t> endOfPicture(const Value& picture, std::string_view content, std::size_t at, const Value& resources) const
        {
            std::vector<std::size_t> begins{at + 1};
            if (content.substr(at).starts_with("\r\n"))
                begins.push_back(at + 2);
            std::optional<std::size_t> least;
            for (const std::size_t begin : begins)
            {
                if (begin >= content.size())
                    break;
                const Value* said = picture.find("L") != nullptr ? picture.find("L") : picture.find("Length");
                for (const auto& length : {said != nullptr ? said->size() : std::nullopt, lengthOfPicture(picture, content.substr(begin), resources)})
                {
                    if (!length || *length > content.size() - begin)
                        continue;
                    std::size_t end = begin + *length;
                    while (end < content.size() && isSpace(content[end]))
                        ++end;
                    if (content.substr(end).starts_with("EI") && (end + 2 == content.size() || !isRegular(content[end + 2])))
                        return end + 2;
                }
                if (const bool isPacked = picture.find("F") != nullptr || picture.find("Filter") != nullptr; isPacked && !least) // a sum, or lines without anything, may come after it
                    if (const auto length = lengthOfPicture(picture, content.substr(begin), resources))
                        least = begin + *length;
            }
            return onlyEnd(content, least.value_or(at));
        }
        /// The end of a picture that does not tell it: the place that looks like one, if there is no other. Its data may look like anything,
        /// also like the "EI" after them, and what is read from a wrong place on may name things of other pages.
        [[nodiscard]] static std::optional<std::size_t> onlyEnd(std::string_view content, std::size_t at)
        {
            const auto next = [content](std::size_t from) {
                std::size_t end = content.find("EI", from);
                while (end != std::string_view::npos && end + 2 < content.size() && isRegular(content[end + 2]))
                    end = content.find("EI", end + 1);
                return end;
            };
            for (std::size_t end = next(at); end != std::string_view::npos; end = next(end + 2))
            {
                const std::string_view after = content.substr(end + 2, 16);
                const std::size_t text = std::min(after.find_first_of("(<"), after.size()); // a text may have any bytes again
                if (!std::ranges::all_of(after.substr(0, text), [](char c) { return isSpace(c) ? c != '\0' : c > ' ' && c < 127; }))
                    continue;
                const std::size_t other = next(end + 2);
                for (std::size_t begin = content.find("BI", end + 2); other != std::string_view::npos && begin < other; begin = content.find("BI", begin + 1))
                    if (!isRegular(content[begin - 1]) && pictureAt(content, begin + 2)) // the other one is that of the next picture
                        return end + 2;
                return other == std::string_view::npos ? std::optional(end + 2) : std::nullopt;
            }
            return std::nullopt;
        }
        /// What is said about a picture within a content, and the place after the "ID" that follows it.
        [[nodiscard]] static std::optional<std::pair<Value, std::size_t>> pictureAt(std::string_view content, std::size_t at)
        {
            constexpr std::size_t LONGEST = 8192;
            try
            {
                Parser parser(content.substr(0, std::min(content.size(), at + LONGEST)), at);
                Value picture;
                picture.kind = Value::Kind::Dictionary;
                while (!parser.word("ID"))
                {
                    const Value key = parser.value();
                    if (key.kind != Value::Kind::Name)
                        return std::nullopt;
                    picture.entries.emplace_back(key.text, parser.value());
                }
                return std::pair(std::move(picture), parser.at());
            }
            catch (const Bad&)
            {
                return std::nullopt;
            }
        }
        /// Reads a content as who draws it does: what stands in a text, a remark or a picture is no name and no operator. Calls
        /// @p on(operator, name, texts) for each operator, with the name that comes last before it, but for numbers, and with the texts;
        /// and with no operator for the colors of a picture. Stops if it cannot tell where a picture ends.
        template <class On>
        void read(std::string_view content, const Value& resources, const On& on) const
        {
            std::string_view name;
            std::vector<std::string_view> texts;
            for (std::size_t at = 0; at < content.size();)
            {
                const char c = content[at];
                const std::size_t begin = at;
                if (c == '%')
                    at = std::min(content.find_first_of("\r\n", at), content.size());
                else if (c == '(' || (c == '<' && !content.substr(at).starts_with("<<")))
                {
                    int depth = 0;
                    if (c == '<')
                        at = std::min(content.find('>', at), content.size() - 1) + 1;
                    else
                        do
                        {
                            if (content[at] == '\\')
                                ++at;
                            else if (content[at] == '(')
                                ++depth;
                            else if (content[at] == ')')
                                --depth;
                            ++at;
                        } while (depth > 0 && at < content.size());
                    texts.push_back(content.substr(begin, at - begin));
                    name = {};
                }
                else if (!isRegular(c) && c != '/')
                {
                    if (!isSpace(c))
                        name = {};
                    at += c == '<' ? 2 : 1;
                }
                else
                {
                    for (at += c == '/' ? 1 : 0; at < content.size() && isRegular(content[at]);)
                        ++at;
                    const std::string_view word = content.substr(begin, at - begin);
                    if (c == '/')
                        name = word.substr(1);
                    else if (word == "BI")
                    {
                        const auto picture = pictureAt(content, at);
                        const auto end = picture ? endOfPicture(picture->first, content, picture->second, resources) : std::nullopt;
                        if (!end)
                        {
                            isUnsure = true;
                            return;
                        }
                        at = *end;
                        for (const char* key : {"CS", "ColorSpace"})
                            if (const Value* colors = picture->first.find(key))
                                for (const Value* each : {colors, colors->items.size() > 1 ? &colors->items[1] : colors}) // also those from which some are taken
                                    if (each->kind == Value::Kind::Name)
                                        on(std::string_view(), std::string_view(each->text), std::vector<std::string_view>());
                        name = {};
                        texts.clear();
                    }
                    else if (word.find_first_not_of("+-.0123456789") != std::string_view::npos) // no number, such as the size of a font
                    {
                        on(word, name, texts);
                        name = {};
                        texts.clear();
                    }
                }
            }
        }
        void addUses(Uses& uses, std::string_view content, const Value& resources) const
        {
            read(content, resources, [&uses](std::string_view word, std::string_view name, const auto&) {
                if (!name.empty())
                    uses.emplace(plainName(name), word);
            });
        }
        void addUsesOf(Uses& uses, const Value& stream, const Value& resources) const
        {
            if (!stream.stream)
                return;
            try
            {
                addUses(uses, unpacked(stream), resources);
            }
            catch (const Bad&)
            {
                isIncomplete = true; // who reads it later cannot draw it either
            }
        }
        /// What draws with a part of the resources that has none of its own uses those of the one who uses it.
        void addBorrowed(Uses& uses, const Value& part, const Value& resources) const
        {
            if (part.find("Resources") != nullptr)
                return;
            if (const Value& mask = look(look(part, "SMask"), "G"); mask.stream && mask.find("Resources") == nullptr)
                addUsesOf(uses, mask, resources);
            if (look(part, "Subtype").isName("Type3"))
                addGlyphs(uses, part, resources);
            if (look(part, "Subtype").isName("Image"))
            {
                if (const Value& colors = look(part, "ColorSpace"); colors.kind == Value::Kind::Name)
                    uses.emplace(plainName(colors.text), "");
            }
            else
                addUsesOf(uses, part, resources);
        }
        void addGlyphs(Uses& uses, const Value& font, const Value& resources) const
        {
            for (const auto& [name, glyph] : shownGlyphs(font).entries)
                addUsesOf(uses, look(glyph), resources);
        }

        // --- which signs of a font are shown -----------------------------------------------------------------------------------------

        // The signs of a font of type 3 are contents like that of a page. The pages of a book may have one such font together, and what
        // only another page shows must not come along. So the pages are gone through as if they were drawn.

        /// Two fonts with the same signs are one.
        [[nodiscard]] std::string signsOf(const Value& font) const
        {
            std::string key;
            for (const auto& [name, glyph] : look(font, "CharProcs").entries)
                key += name + ' ' + std::to_string(glyph.number) + ' ';
            return key;
        }
        /// The signs of a font that the chosen pages show.
        [[nodiscard]] Value shownGlyphs(const Value& font) const
        {
            Value result = look(font, "CharProcs");
            const auto found = shown.find(signsOf(font));
            if (!keepsAll())
                std::erase_if(result.entries, [&](const auto& entry) { return found == shown.end() || !found->second.contains(plainName(entry.first)); });
            return result;
        }
        /// The bytes of a text as it is written in a content.
        [[nodiscard]] static std::string bytesOf(std::string_view text)
        {
            if (text.starts_with('<'))
                return fromHex(text.substr(1));
            std::string bytes;
            for (std::size_t at = 1; at + 1 < text.size(); ++at)
            {
                if (text[at] != '\\')
                {
                    bytes += text[at];
                    continue;
                }
                const char c = text[++at];
                if (c >= '0' && c <= '7')
                {
                    int value = 0;
                    for (int i = 0; i < 3 && at < text.size() && text[at] >= '0' && text[at] <= '7'; ++i)
                        value = value * 8 + (text[at++] - '0');
                    --at;
                    bytes += static_cast<char>(value);
                }
                else if (c == '\r' || c == '\n') // the line goes on
                    at += c == '\r' && text.substr(at + 1).starts_with('\n') ? 1 : 0;
                else
                    bytes += c == 'n' ? '\n' : c == 'r' ? '\r' : c == 't' ? '\t' : c == 'b' ? '\b' : c == 'f' ? '\f' : c;
            }
            return bytes;
        }
        /// The names that a sign may have in a font of type 3.
        [[nodiscard]] std::vector<std::string> namesOf(const Value& font, std::size_t code) const
        {
            const Value& encoding = look(font, "Encoding");
            std::string name;
            std::set<std::string> own;
            std::size_t at = 0;
            for (const auto& each : look(encoding, "Differences").items)
                if (const Value& item = look(each); item.kind == Value::Kind::Name)
                {
                    own.insert(plainName(item.text));
                    if (at++ == code)
                        name = plainName(item.text);
                }
                else
                    at = item.size().value_or(at);
            if (!name.empty())
                return {name};
            // The usual names, for a font that has no others.
            static const std::map<std::size_t, std::vector<std::string>> USUAL = [] {
                std::map<std::size_t, std::vector<std::string>> names;
                const auto add = [&names](std::size_t first, const std::string& words) {
                    for (const auto& word : split(words, ' '))
                        names[first++].push_back(word);
                };
                add(32, "space exclam quotedbl numbersign dollar percent ampersand quotesingle parenleft parenright asterisk plus comma hyphen period slash zero one two three four five six seven eight nine colon semicolon less equal greater question at");
                for (char c = 'A'; c <= 'Z'; ++c)
                {
                    add(static_cast<std::size_t>(c), std::string(1, c));
                    add(static_cast<std::size_t>(c - 'A' + 'a'), std::string(1, static_cast<char>(c - 'A' + 'a')));
                }
                add(91, "bracketleft backslash bracketright asciicircum underscore grave");
                add(123, "braceleft bar braceright asciitilde");
                add(39, "quoteright");
                add(45, "minus");
                add(96, "quoteleft");
                return names;
            }();
            if (const auto usual = USUAL.find(code); usual != USUAL.end())
                return usual->second;
            // Which one it is depends on tables that are not here. Mostly there is none.
            if (code > 126 && (encoding.kind == Value::Kind::Name || encoding.find("BaseEncoding") != nullptr))
                for (const auto& [glyph, value] : look(font, "CharProcs").entries)
                    if (const std::string plain = plainName(glyph); !own.contains(plain) && std::ranges::none_of(USUAL, [&](const auto& each) { return std::ranges::contains(each.second, plain); }))
                        isUnsure = true;
            return {};
        }
        /// An entry of the resources by the name that a content gives it.
        [[nodiscard]] const Value& resource(const Value& resources, std::string_view kind, std::string_view name) const
        {
            static const Value NONE;
            const std::string plain = plainName(name);
            for (const auto& [key, value] : look(resources, kind).entries)
                if (plainName(key) == plain)
                    return look(value);
            return NONE;
        }
        /// @p font: the one that is used when this content begins, if it is of type 3.
        void goThrough(const Value& stream, const Value& resources, const Value* font, int depth = 0) const
        {
            if (!stream.stream || depth > DEEPEST)
                return;
            const Value& own = stream.find("Resources") != nullptr ? look(stream, "Resources") : resources;
            if (!gone.emplace(&stream, &own, font).second)
                return;
            try
            {
                goThrough(unpacked(stream), own, font, depth);
            }
            catch (const Bad&)
            {
                isIncomplete = true;
            }
        }
        void goThrough(const std::string& content, const Value& resources, const Value* font, int depth = 0) const
        {
            const auto wanted = [this](const Value& each) { return look(each, "Subtype").isName("Type3") ? &each : nullptr; };
            std::vector<const Value*> kept;
            read(content, resources, [&](std::string_view word, std::string_view name, const std::vector<std::string_view>& texts) {
                if (word == "q")
                    kept.push_back(font);
                else if (word == "Q" && !kept.empty())
                {
                    font = kept.back();
                    kept.pop_back();
                }
                else if (word == "Tf")
                    font = wanted(resource(resources, "Font", name));
                else if (word == "gs")
                {
                    const Value& state = resource(resources, "ExtGState", name);
                    if (const Value& other = look(state, "Font"); !other.items.empty())
                        font = wanted(look(other.items[0]));
                    goThrough(look(look(state, "SMask"), "G"), resources, font, depth + 1);
                }
                else if (word == "Do")
                {
                    if (const Value& drawn = resource(resources, "XObject", name); !look(drawn, "Subtype").isName("Image"))
                        goThrough(drawn, resources, font, depth + 1);
                }
                else if ((word == "scn" || word == "SCN") && !name.empty())
                    goThrough(resource(resources, "Pattern", name), resources, font, depth + 1);
                else if (font != nullptr && (word == "Tj" || word == "TJ" || word == "'" || word == "\""))
                    for (const auto& text : texts)
                        for (const char c : bytesOf(text))
                            show(*font, static_cast<unsigned char>(c), resources, depth);
            });
        }
        void show(const Value& font, std::size_t code, const Value& resources, int depth) const
        {
            if (!codes.emplace(&font, &resources, code).second)
                return;
            for (const auto& name : namesOf(font, code))
            {
                shown[signsOf(font)].insert(name);
                goThrough(resource(font, "CharProcs", name), font.find("Resources") != nullptr ? look(font, "Resources") : resources, &font, depth + 1);
            }
        }
        /// All that is on a page.
        void goThrough(const Page& page) const
        {
            static const Value NONE;
            const Value& own = object(page.number);
            const auto resources = std::ranges::find(page.inherited, "Resources", [](const auto& entry) { return entry.first; });
            goThrough(contentOf(own), resources != page.inherited.end() ? look(resources->second) : NONE, nullptr);
            for (const auto& each : look(own, "Annots").items)
                if (const Value& note = look(each); isShown(note))
                {
                    const Value seen = shownNote(note);
                    if (const Value& normal = look(look(seen, "AP"), "N"); normal.stream)
                        goThrough(normal, NONE, nullptr);
                    else
                        for (const auto& [state, one] : normal.entries)
                            goThrough(look(one), NONE, nullptr);
                }
        }
        /// The content of a page, which may be in some parts: a name and its operator may be in two of them.
        [[nodiscard]] std::string contentOf(const Value& page) const
        {
            std::string all;
            const Value& contents = look(page, "Contents");
            const std::vector<Value> one{contents};
            for (const auto& part : contents.kind == Value::Kind::List ? contents.items : one)
                try
                {
                    if (const Value& stream = look(part); stream.stream)
                        all += unpacked(stream) + "\n";
                }
                catch (const Bad&)
                {
                    isIncomplete = true;
                }
            return all;
        }

        /// Those of the resources that are used. Some programs give all pages, and all that is drawn on them, the resources of the whole
        /// book, and what other pages show must not come along.
        [[nodiscard]] Value needed(const Value& resources, Uses uses) const
        {
            static const std::vector<std::pair<std::string, std::set<std::string>>> KINDS{
                {"XObject", {"Do"}}, {"Pattern", {"scn", "SCN"}}, {"ExtGState", {"gs"}}, {"Properties", {"BDC", "DP"}}, {"Font", {"Tf"}}, {"ColorSpace", {"cs", "CS", ""}}, {"Shading", {"sh"}}};
            const Value& all = look(resources);
            std::map<std::string, std::set<std::size_t>> kept;
            for (bool isMore = true; isMore;)
            {
                isMore = false;
                for (const auto& [kind, operators] : KINDS)
                {
                    const auto& entries = look(all, kind).entries;
                    for (std::size_t i = 0; i < entries.size(); ++i)
                    {
                        const std::string name = plainName(entries[i].first);
                        bool isUsed = keepsAll() || (kind == "ColorSpace" && startsWith(name, "Default")); // for all colors
                        for (auto use = uses.lower_bound({name, ""}); use != uses.end() && use->first == name && !isUsed; ++use)
                            isUsed = operators.contains(use->second);
                        if (!isUsed || !kept[kind].insert(i).second)
                            continue;
                        const std::size_t before = uses.size();
                        addBorrowed(uses, look(entries[i].second), all);
                        isMore = isMore || uses.size() > before;
                    }
                }
            }
            Value result;
            result.kind = Value::Kind::Dictionary;
            for (const auto& [key, value] : all.entries)
                if (key == "ProcSet")
                    result.entries.emplace_back(key, value);
                else if (const auto some = kept.find(key); some != kept.end())
                {
                    Value part;
                    part.kind = Value::Kind::Dictionary;
                    for (const std::size_t i : some->second)
                        part.entries.push_back(look(value).entries[i]);
                    result.entries.emplace_back(key, std::move(part));
                }
            return result;
        }

        /// Whether something of a picture, a form or a font is what the standard knows. Programs add their own, which may lead anywhere.
        [[nodiscard]] static bool isKnown(const Value& part, const std::string& key)
        {
            using Keys = std::set<std::string>;
            static const Keys FORM{"Type", "Subtype", "FormType", "BBox", "Matrix", "Resources", "Group", "OC", "Name", "Filter", "DecodeParms"},
                IMAGE{"Type", "Subtype", "Width", "Height", "ColorSpace", "BitsPerComponent", "Intent", "ImageMask", "Mask", "Decode", "Interpolate", "SMask", "SMaskInData", "Matte", "Name", "OC", "Filter", "DecodeParms"},
                FONT{"Type", "Subtype", "Name", "BaseFont", "FontBBox", "FontMatrix", "CharProcs", "Encoding", "FirstChar", "LastChar", "Widths", "FontDescriptor", "Resources", "ToUnicode"};
            const Value* kind = part.find("Subtype");
            const Keys* known = kind == nullptr ? nullptr : part.stream && kind->isName("Form") ? &FORM : part.stream && kind->isName("Image") ? &IMAGE : kind->isName("Type3") ? &FONT : nullptr;
            return known == nullptr || known->contains(key);
        }

        /// Whether a note is seen on its page.
        [[nodiscard]] bool isShown(const Value& note) const
        {
            constexpr int HIDDEN = 2;
            const Value &kind = look(note, "Subtype"), &flags = look(note, "F");
            if (kind.isName("Widget"))
            {
                // Dots are seen, but what they are drawn with may have the password itself.
                constexpr int PASSWORD = 1 << 13;
                const Value* field = &note;
                for (int depth = 0; depth < DEEPEST && field->kind == Value::Kind::Dictionary && field->find("Ff") == nullptr; ++depth)
                    field = &look(*field, "Parent");
                if ((std::atoi(look(*field, "Ff").text.c_str()) & PASSWORD) != 0)
                    return false;
            }
            return kind.kind == Value::Kind::Name && !kind.isName("Link") && !kind.isName("Popup") && (flags.kind != Value::Kind::Plain || (std::atoi(flags.text.c_str()) & HIDDEN) == 0);
        }
        /// A note, a stamp or a field of a form as it is seen: without what happens when it is clicked, without the file, the sound or
        /// the film that belongs to it, without the notes that answer it and without the rest of the form.
        [[nodiscard]] Value shownNote(Value note) const
        {
            static const std::set<std::string> SEEN{"Type", "Subtype", "Rect", "Contents", "Name", "F", "AP", "AS", "Border", "BS", "BE", "RD", "C", "IC", "CA", "ca", "BM", "OC", "QuadPoints", "Vertices", "InkList", "Path", "L", "LE", "LL", "LLE",
                                                    "LLO", "CL", "Cap", "CP", "CO", "IT", "Sy", "Rotate", "DA", "DS", "RC", "Q", "FT", "Ff", "V", "MaxLen", "Opt", "TI", "I", "MK", "Parent"};
            std::erase_if(note.entries, [](const auto& entry) { return !SEEN.contains(entry.first); });
            const std::string state = look(note, "AS").kind == Value::Kind::Name ? plainName(look(note, "AS").text) : "Off";
            bool hasLook = false;
            for (auto& [key, value] : note.entries)
                if (key == "AP") // how it looks now: not below the mouse, and not if it was ticked
                {
                    Value looks = look(value);
                    std::erase_if(looks.entries, [](const auto& entry) { return entry.first != "N"; });
                    for (auto& [normal, each] : looks.entries)
                        if (const Value& states = look(each); states.kind == Value::Kind::Dictionary)
                        {
                            hasLook = true;
                            if (states.stream)
                                continue;
                            Value one = states;
                            std::erase_if(one.entries, [&](const auto& entry) { return plainName(entry.first) != state; });
                            each = std::move(one);
                        }
                    value = std::move(looks);
                }
            if (!look(note, "Subtype").isName("Widget"))
            {
                std::erase_if(note.entries, [](const auto& entry) { return entry.first == "Parent"; });
                return note;
            }
            const Value* above = &look(note, "Parent");
            for (int depth = 0; depth < DEEPEST && above->kind == Value::Kind::Dictionary; ++depth, above = &look(*above, "Parent"))
                for (const char* key : {"FT", "Ff", "V", "DA", "Q", "MaxLen", "Opt"})
                    if (const Value* value = above->find(key); value != nullptr && note.find(key) == nullptr)
                        note.entries.emplace_back(key, *value);
            std::erase_if(note.entries, [](const auto& entry) { return entry.first == "Parent"; });
            // What is written in a field, if nothing else shows it: not who has signed, and not what else could be chosen.
            if (hasLook)
                std::erase_if(note.entries, [](const auto& entry) { return std::set<std::string>{"V", "Opt", "DA", "DS", "RC", "TI", "I", "MK", "MaxLen"}.contains(entry.first); });
            else if (look(note, "FT").isName("Sig"))
                std::erase_if(note.entries, [](const auto& entry) { return entry.first == "V" || entry.first == "RC"; });
            return note;
        }

        // --- pages ----------------------------------------------------------------------------------------------------------------

        void findPages(const Value& reference, std::vector<std::pair<std::string, Value>> inherited, int depth)
        {
            if (reference.kind != Value::Kind::Reference || depth > DEEPEST || pages.size() >= MOST_PAGES || !tree.insert(reference.number).second)
                return;
            const Value& node = object(reference.number);
            if (node.kind != Value::Kind::Dictionary)
                return;
            for (const char* key : {"Resources", "MediaBox", "CropBox", "Rotate"})
                if (const Value* own = node.find(key))
                {
                    std::erase_if(inherited, [key](const auto& entry) { return entry.first == key; });
                    inherited.emplace_back(key, *own);
                }
            const Value& below = of(node, "Kids");
            if (below.kind != Value::Kind::List)
            {
                pages.push_back({reference.number, std::move(inherited)});
                return;
            }
            for (const auto& each : below.items)
                findPages(each, inherited, depth + 1);
        }
        void findPages()
        {
            pages.clear();
            tree.clear();
            if (const Value* top = of(trailer, "Root").find("Pages"))
                findPages(*top, {}, 0);
            if (pages.empty())
                throw Bad();
        }
    };

    namespace
    {
        /// Writes objects one by one, and the table of their places at the end.
        class Writer
        {
        public:
            /// The number that an object gets here. It has to be written later.
            int numberOf(int old)
            {
                const auto [found, isNew] = numbers_.emplace(old, next_);
                if (isNew)
                {
                    ++next_;
                    waiting_.push_back(old);
                }
                return found->second;
            }
            [[nodiscard]] bool knows(int old) const { return numbers_.contains(old); }
            void begin(int number)
            {
                offsets_[number] = out_.size();
                out_ += std::to_string(number) + " 0 obj\n";
            }
            void end() { out_ += "\nendobj\n"; }
            std::string& out() { return out_; }
            std::optional<int> waiting()
            {
                return done_ < waiting_.size() ? std::optional(waiting_[done_++]) : std::nullopt;
            }
            std::string finish()
            {
                const std::size_t table = out_.size();
                out_ += "xref\n0 " + std::to_string(next_) + "\n0000000000 65535 f \n";
                for (int i = 1; i < next_; ++i)
                {
                    const std::string offset = std::to_string(offsets_[i]);
                    out_ += std::string(offset.size() < 10 ? 10 - offset.size() : 0, '0') + offset + " 00000 n \n";
                }
                out_ += "trailer\n<< /Size " + std::to_string(next_) + " /Root 1 0 R >>\nstartxref\n" + std::to_string(table) + "\n%%EOF\n";
                return std::move(out_);
            }

        private:
            std::string out_ = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
            int next_ = 3; // the catalog and the list of the pages are the first
            std::map<int, int> numbers_;
            std::map<int, std::size_t> offsets_;
            std::vector<int> waiting_;
            std::size_t done_ = 0;
        };
    }

    std::string inflate(const std::string& data, std::size_t most) { return Inflater(data, most).run(); }

    Document::Document(std::string bytes) : file_(std::make_unique<File>())
    {
        file_->bytes = std::move(bytes);
        file_->start = std::string_view(file_->bytes).substr(0, 4096).find("%PDF-");
        if (file_->start == std::string::npos)
            throw std::runtime_error("This is not a PDF.");
        const auto refuseEncrypted = [this] {
            if (const Value* encrypted = file_->trailer.find("Encrypt"); encrypted != nullptr && !encrypted->isNull())
                throw std::runtime_error("The PDF is encrypted, perhaps only to forbid that it is copied or printed, and Claude cannot read such a file. Save it without protection first, with the program that made it or by printing it to a PDF.");
        };
        try
        {
            file_->readTables();
            refuseEncrypted();
            file_->findPages();
        }
        catch (const Bad&)
        {
            file_->searchObjects();
            refuseEncrypted();
            file_->findPages();
        }
    }
    Document::Document() : file_(std::make_unique<File>()) {}
    Document::~Document() = default;
    Document::Document(Document&&) noexcept = default;
    Document& Document::operator=(Document&&) noexcept = default;

    std::size_t Document::pages() const { return file_->pages.size(); }

    std::string Document::pick(const std::vector<std::size_t>& numbers) const
    {
        const File& file = *file_;
        Writer writer;
        file.isIncomplete = file.isUnsure = false;
        file.areAll = std::set(numbers.begin(), numbers.end()).size() == file.pages.size();
        file.shown.clear();
        file.gone.clear();
        file.codes.clear();
        for (const std::size_t each : numbers)
            if (each >= 1 && each <= file.pages.size())
                file.goThrough(file.pages[each - 1]);
        const auto get = [&](int number) -> const Value& {
            Value reference;
            reference.kind = Value::Kind::Reference;
            reference.number = number;
            return file.look(reference);
        };
        std::map<int, Value> changed; // objects that are not written as they are in the file
        std::map<std::pair<int, File::Uses>, int> parts;
        std::function<void(const Value&)> write;
        // A part of a dictionary of which only some is kept. If a reference leads to it, it is an object here, too, one for each
        // choice: a font can be in the very resources that its signs use, and in its place the part would be written without an end.
        const auto writePart = [&](const Value& part, const File::Uses& uses, const auto& chosen) {
            if (part.kind != Value::Kind::Reference)
                return write(chosen());
            constexpr int FIRST = -1'000'000'000; // no object of the file, and none of the pages
            const auto [found, isNew] = parts.emplace(std::pair(part.number, uses), FIRST - static_cast<int>(parts.size()));
            if (isNew)
                changed.emplace(found->second, chosen());
            writer.out() += std::to_string(writer.numberOf(found->second)) + " 0 R";
        };
        write = [&](const Value& value) {
            std::string& out = writer.out();
            switch (value.kind)
            {
            case Value::Kind::Plain: out += value.text; break;
            case Value::Kind::Name: out += '/' + value.text; break;
            case Value::Kind::List:
                out += '[';
                for (const auto& each : value.items)
                {
                    write(each);
                    out += ' ';
                }
                out += ']';
                break;
            case Value::Kind::Dictionary:
                out += "<<";
                for (const auto& [key, each] : value.entries)
                {
                    // Private data of other programs can be larger than all the rest.
                    if ((value.stream && key == "Length") || key == "PieceInfo" || key == "Metadata")
                        continue;
                    if (const Value* type = value.find("Type"); key == "EF" && type != nullptr && (type->isName("Filespec") || type->isName("F")))
                        continue; // the file itself
                    // Files that belong to a picture or a form, and other pictures in its place.
                    if (value.stream && (key == "AF" || key == "Alternates" || key == "OPI" || key == "Ref"))
                        continue;
                    if (!File::isKnown(value, key))
                        continue;
                    out += '/' + key + ' ';
                    if (const Value* kind = value.find("Subtype"); key == "CharProcs" && kind != nullptr && file.look(*kind).isName("Type3"))
                        writePart(each, {}, [&] { return file.shownGlyphs(value); });
                    else if (key == "Resources")
                    {
                        File::Uses uses;
                        file.addUsesOf(uses, value, file.look(each));
                        file.addGlyphs(uses, value, file.look(each));
                        writePart(each, uses, [&] { return file.needed(each, uses); });
                    }
                    else
                        write(each);
                    out += '\n';
                }
                if (value.stream)
                    out += "/Length " + std::to_string(value.stream->size());
                out += ">>";
                if (value.stream)
                {
                    out += "\nstream\n";
                    out += *value.stream;
                    out += "\nendstream";
                }
                break;
            case Value::Kind::Reference: {
                // A link to another page, or into the outline of the whole text, would take all of the file along.
                const Value& target = get(value.number);
                const Value* type = target.find("Type");
                const bool isAway = target.isNull() || file.tree.contains(value.number) || (type != nullptr && (type->isName("Page") || type->isName("Pages") || type->isName("StructElem") || type->isName("StructTreeRoot") || type->isName("Catalog") || type->isName("Filespec") || type->isName("EmbeddedFile")));
                out += isAway ? "null" : std::to_string(writer.numberOf(value.number)) + " 0 R";
                break;
            }
            }
        };

        const auto writeWaiting = [&] {
            while (const auto old = writer.waiting())
            {
                writer.begin(writer.numberOf(*old));
                const auto other = changed.find(*old);
                write(other != changed.end() ? other->second : get(*old));
                writer.end();
            }
        };
        std::vector<int> made;
        for (const std::size_t each : numbers)
        {
            if (each < 1 || each > file.pages.size())
                throw std::runtime_error("There is no page " + std::to_string(each) + ".");
            const File::Page& page = file.pages[each - 1];
            const int number = writer.numberOf(-static_cast<int>(made.size()) - 1); // not the one of the object, so that nothing leads to it
            (void)writer.waiting();
            made.push_back(number);
            // The objects of the page before are written first, so that this one is not among those that wait.
            Value copy;
            copy.kind = Value::Kind::Dictionary;
            const Value& own = get(page.number);
            for (const auto& [key, value] : own.entries)
                if (static const std::set<std::string> TAKEN{"Type", "Contents", "Group", "BleedBox", "TrimBox", "ArtBox", "UserUnit"}; TAKEN.contains(key))
                    copy.entries.emplace_back(key, value);
            for (const auto& [key, value] : page.inherited)
                if (key != "Resources")
                    copy.entries.emplace_back(key, value);
                else
                {
                    File::Uses uses;
                    file.addUses(uses, file.contentOf(own), file.look(value));
                    copy.entries.emplace_back(key, file.needed(value, std::move(uses)));
                }
            Value seen;
            seen.kind = Value::Kind::List;
            for (const auto& note : file.look(own, "Annots").items)
            {
                const Value& target = file.look(note);
                if (!file.isShown(target))
                    continue;
                if (note.kind == Value::Kind::Reference)
                    changed.emplace(note.number, file.shownNote(target));
                seen.items.push_back(note.kind == Value::Kind::Reference ? note : file.shownNote(target));
            }
            if (!seen.items.empty())
                copy.entries.emplace_back("Annots", std::move(seen));
            writer.begin(number);
            writer.out() += "<</Parent 2 0 R\n";
            for (const auto& [key, value] : copy.entries)
            {
                writer.out() += '/' + key + ' ';
                write(value);
                writer.out() += '\n';
            }
            writer.out() += ">>";
            writer.end();
            writeWaiting();
        }
        writer.begin(1);
        writer.out() += "<</Type /Catalog /Pages 2 0 R";
        // Which layers are shown, of those that are on the pages.
        const auto known = [&](const Value& dictionary, const char* key) {
            Value list = file.look(dictionary, key);
            std::erase_if(list.items, [&](const Value& layer) { return layer.kind != Value::Kind::Reference || !writer.knows(layer.number); });
            return list;
        };
        const Value& layers = file.look(file.look(file.trailer, "Root"), "OCProperties");
        if (const Value there = known(layers, "OCGs"); !there.items.empty())
        {
            const Value& state = file.look(layers, "D");
            writer.out() += "\n/OCProperties <</OCGs ";
            write(there);
            writer.out() += " /D <<";
            if (const Value& base = file.look(state, "BaseState"); base.kind == Value::Kind::Name)
                writer.out() += "/BaseState /" + base.text;
            for (const char* key : {"ON", "OFF"})
                if (const Value list = known(state, key); !list.items.empty())
                {
                    writer.out() += std::string(" /") + key + ' ';
                    write(list);
                }
            writer.out() += " /AS [";
            for (const auto& each : file.look(state, "AS").items)
            {
                const Value& use = file.look(each);
                writer.out() += "<</Event ";
                write(file.look(use, "Event"));
                writer.out() += " /Category ";
                write(file.look(use, "Category"));
                writer.out() += " /OCGs ";
                write(known(use, "OCGs"));
                writer.out() += ">> ";
            }
            writer.out() += "]>>>>";
        }
        writer.out() += ">>";
        writer.end();
        writeWaiting();
        writer.begin(2);
        writer.out() += "<</Type /Pages /Count " + std::to_string(made.size()) + " /Kids [";
        for (const int number : made)
            writer.out() += std::to_string(number) + " 0 R ";
        writer.out() += "]>>";
        writer.end();
        if (file.isIncomplete && !file.isSearched)
            try
            {
                // The table was good enough for the pages, but not for what is on them.
                Document other;
                other.file_->bytes = file.bytes;
                other.file_->start = file.start;
                other.file_->searchObjects();
                other.file_->findPages();
                if (other.pages() == pages())
                    return other.pick(numbers);
            }
            catch (const Bad&)
            {
                file.isIncomplete = true; // so it stays as it is
            }
        if (file.isUnsure && !file.areAll)
            throw std::runtime_error("It cannot be told for sure what belongs to these pages and what to others, so nothing was taken out of the PDF. All of its pages together can be chosen.");
        return writer.finish();
    }

    std::vector<std::size_t> pagesIn(const std::string& text, std::size_t count)
    {
        const auto number = [&](const std::string& given) {
            const std::string digits = trim(given);
            std::size_t value = 0;
            const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
            if (digits.empty() || error == std::errc::invalid_argument || end != digits.data() + digits.size())
                throw std::runtime_error("Write the pages like this: 1-10, 15");
            if (error != std::errc() || value < 1 || value > count)
                throw std::runtime_error("There is no page " + digits + "; the PDF has " + std::to_string(count) + ".");
            return value;
        };
        std::string plain = text;
        for (const char* dash : {"–", "—"})
            for (std::size_t at = 0; (at = plain.find(dash)) != std::string::npos;)
                plain.replace(at, std::string_view(dash).size(), "-");
        std::ranges::replace(plain, ';', ',');
        std::set<std::size_t> pages;
        for (const auto& part : split(plain, ','))
        {
            if (trim(part).empty())
                continue;
            const auto dash = part.find('-');
            const std::size_t first = number(part.substr(0, dash));
            const std::size_t last = dash == std::string::npos ? first : trim(part.substr(dash + 1)).empty() ? count : number(part.substr(dash + 1));
            if (last < first)
                throw std::runtime_error("The pages " + trim(part) + " are the wrong way round.");
            for (std::size_t i = first; i <= last; ++i)
                pages.insert(i);
        }
        if (pages.empty())
            throw std::runtime_error("Write the pages like this: 1-10, 15");
        return {pages.begin(), pages.end()};
    }

    std::string pagesText(const std::vector<std::size_t>& pages)
    {
        std::string text;
        for (std::size_t i = 0; i < pages.size();)
        {
            std::size_t last = i;
            while (last + 1 < pages.size() && pages[last + 1] == pages[last] + 1)
                ++last;
            text += (text.empty() ? "" : ", ") + std::to_string(pages[i]) + (last == i ? "" : (last == i + 1 ? ", " : "-") + std::to_string(pages[last]));
            i = last + 1;
        }
        return text;
    }
}
