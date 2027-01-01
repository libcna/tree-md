#include "treemd/core/Secrets.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <vector>

#include <monocypher.h>

#include "treemd/core/Platform.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core::secrets
{
    using namespace treemd::core::utils;
    namespace
    {
        constexpr std::uint32_t BLOCKS = 64 * 1024, PASSES = 3; ///< of Argon2id; a block has 1 KiB
        constexpr std::uint32_t MOST_BLOCKS = 1024 * 1024, MOST_PASSES = 32; ///< a damaged box must not stop the computer
        constexpr std::size_t NONCE = 24, MAC = 16, SALT = 16;
        constexpr const char* KEY_OWNER = "tree-md key";
        constexpr const char* LETTERS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

        std::string base64(const std::vector<std::uint8_t>& data)
        {
            std::string text;
            text.reserve((data.size() + 2) / 3 * 4);
            for (std::size_t i = 0; i < data.size(); i += 3)
            {
                const std::size_t count = std::min<std::size_t>(3, data.size() - i);
                std::uint32_t bits = 0;
                for (std::size_t k = 0; k < 3; ++k)
                    bits = bits << 8 | (k < count ? data[i + k] : 0u);
                for (std::size_t k = 0; k < 4; ++k)
                    text += k <= count ? LETTERS[bits >> (18 - 6 * k) & 63] : '=';
            }
            return text;
        }
        std::vector<std::uint8_t> fromBase64(std::string_view text)
        {
            static const auto values = [] {
                std::array<int, 256> table;
                table.fill(-1);
                for (int i = 0; i < 64; ++i)
                    table[static_cast<unsigned char>(LETTERS[i])] = i;
                return table;
            }();
            while (!text.empty() && text.back() == '=')
                text.remove_suffix(1);
            std::vector<std::uint8_t> data;
            data.reserve(text.size() * 3 / 4);
            std::uint32_t bits = 0;
            int count = 0;
            for (const char c : text)
            {
                const int value = values[static_cast<unsigned char>(c)];
                if (value < 0)
                    throw std::runtime_error("An encrypted text is damaged.");
                bits = bits << 6 | static_cast<std::uint32_t>(value);
                if ((count += 6) >= 8)
                    data.push_back(static_cast<std::uint8_t>(bits >> (count -= 8)));
            }
            if ((bits & ((1u << count) - 1)) != 0)
                throw std::runtime_error("An encrypted text is damaged."); // bits that belong to no byte
            return data;
        }

        const std::uint8_t* bytesOf(std::string_view text) { return reinterpret_cast<const std::uint8_t*>(text.data()); }

        std::string sealWith(const std::uint8_t* key, std::string_view owner, std::string_view text)
        {
            std::vector<std::uint8_t> data(NONCE + MAC + text.size());
            platform::randomBytes(data.data(), NONCE); // 24 bytes: chance does not repeat them
            crypto_aead_lock(data.data() + NONCE + MAC, data.data() + NONCE, key, data.data(), bytesOf(owner), owner.size(), bytesOf(text), text.size());
            return base64(data);
        }
        std::optional<std::string> openWith(const std::uint8_t* key, std::string_view owner, std::string_view sealed)
        {
            const auto data = fromBase64(sealed);
            if (data.size() < NONCE + MAC)
                return std::nullopt;
            std::string text(data.size() - NONCE - MAC, '\0');
            if (crypto_aead_unlock(reinterpret_cast<std::uint8_t*>(text.data()), data.data() + NONCE, key, data.data(), bytesOf(owner), owner.size(), data.data() + NONCE + MAC, text.size()) != 0)
                return std::nullopt;
            return text;
        }

        Key derive(std::string_view password, const std::vector<std::uint8_t>& salt, std::uint32_t blocks, std::uint32_t passes)
        {
            // Not a vector, which would fill 64 MiB first for nothing.
            const std::unique_ptr<std::uint64_t[]> work(new std::uint64_t[static_cast<std::size_t>(blocks) * 128]);
            Key key;
            const crypto_argon2_config config{CRYPTO_ARGON2_ID, blocks, passes, 1};
            const crypto_argon2_inputs inputs{bytesOf(password), salt.data(), static_cast<std::uint32_t>(password.size()), static_cast<std::uint32_t>(salt.size())};
            crypto_argon2(key.bytes.data(), static_cast<std::uint32_t>(key.bytes.size()), work.get(), config, inputs, crypto_argon2_no_extras);
            return key;
        }
    }

    Key Key::random()
    {
        Key key;
        platform::randomBytes(key.bytes.data(), key.bytes.size());
        return key;
    }
    Key::~Key() { crypto_wipe(bytes.data(), bytes.size()); }

    std::string base64(std::string_view data) { return base64(std::vector<std::uint8_t>(data.begin(), data.end())); }

    std::string unBase64(std::string_view text)
    {
        const auto data = fromBase64(text);
        return {data.begin(), data.end()};
    }

    std::string textOf(const Key& key) { return base64({reinterpret_cast<const char*>(key.bytes.data()), key.bytes.size()}); }
    std::optional<Key> keyOf(const std::string& text)
    {
        try
        {
            auto bytes = fromBase64(text);
            Key key;
            if (bytes.size() != key.bytes.size())
                return std::nullopt;
            std::ranges::copy(bytes, key.bytes.begin());
            crypto_wipe(bytes.data(), bytes.size());
            return key;
        }
        catch (const std::exception&)
        {
            return std::nullopt;
        }
    }

    struct Fingerprint::State
    {
        crypto_blake2b_ctx context;
    };
    Fingerprint::Fingerprint() : state_(std::make_unique<State>()) { crypto_blake2b_init(&state_->context, 32); }
    Fingerprint::Fingerprint(const Key& key) : state_(std::make_unique<State>()) { crypto_blake2b_keyed_init(&state_->context, 32, key.bytes.data(), key.bytes.size()); }
    Fingerprint::~Fingerprint() { crypto_wipe(state_.get(), sizeof(State)); }
    Fingerprint& Fingerprint::add(std::string_view piece)
    {
        crypto_blake2b_update(&state_->context, bytesOf(piece), piece.size());
        return *this;
    }

    std::string fingerprint(std::string_view text) { return Fingerprint().add(text).finish(); }

    std::string Fingerprint::finish()
    {
        std::array<std::uint8_t, 32> hash;
        crypto_blake2b_final(&state_->context, hash.data());
        std::string digits;
        for (const std::uint8_t byte : hash)
            for (const int half : {byte >> 4, byte & 15})
                digits += "0123456789abcdef"[half];
        return digits;
    }

    void wipe(std::string& text)
    {
        crypto_wipe(text.data(), text.size());
        text.clear();
    }

    std::string lockKey(const Key& key, std::string_view password)
    {
        std::vector<std::uint8_t> salt(SALT);
        platform::randomBytes(salt.data(), salt.size());
        const Key wrapping = derive(password, salt, BLOCKS, PASSES);
        return "1:" + std::to_string(BLOCKS) + ":" + std::to_string(PASSES) + ":" + base64(salt) + ":" +
               sealWith(wrapping.bytes.data(), KEY_OWNER, {reinterpret_cast<const char*>(key.bytes.data()), key.bytes.size()});
    }

    std::optional<Key> unlockKey(const std::string& box, std::string_view password)
    {
        const auto parts = split(box, ':');
        unsigned blocks = 0, passes = 0;
        if (parts.size() != 5 || parts[0] != "1" || std::sscanf(parts[1].c_str(), "%10u", &blocks) != 1 || std::sscanf(parts[2].c_str(), "%10u", &passes) != 1 || blocks < 8 || blocks > MOST_BLOCKS || passes < 1 ||
            passes > MOST_PASSES)
            throw std::runtime_error("The key of the encrypted notes is damaged, or this version of the program does not know it.");
        const auto salt = fromBase64(parts[3]);
        if (salt.size() < 8)
            throw std::runtime_error("The key of the encrypted notes is damaged.");
        const Key wrapping = derive(password, salt, blocks, passes);
        auto opened = openWith(wrapping.bytes.data(), KEY_OWNER, parts[4]);
        if (!opened)
            return std::nullopt;
        Key key;
        if (opened->size() != key.bytes.size())
            throw std::runtime_error("The key of the encrypted notes is damaged.");
        std::copy(opened->begin(), opened->end(), reinterpret_cast<char*>(key.bytes.data()));
        wipe(*opened);
        return key;
    }

    std::string seal(const Key& key, std::string_view owner, std::string_view text) { return "1:" + sealWith(key.bytes.data(), owner, text); }

    std::string open(const Key& key, std::string_view owner, std::string_view sealed)
    {
        if (!startsWith(sealed, "1:"))
            throw std::runtime_error("This version of the program does not know how the note was encrypted.");
        auto text = openWith(key.bytes.data(), owner, sealed.substr(2));
        if (!text)
            throw std::runtime_error("The encrypted text is damaged, or it belongs to another note.");
        return std::move(*text);
    }
}
