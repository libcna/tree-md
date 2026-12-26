#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

/// The encryption of notes, made of the functions of Monocypher. Nothing here is of our own invention: a password becomes a
/// key with Argon2id, which takes 64 MiB of memory and so makes guessing expensive; texts are sealed with
/// XChaCha20-Poly1305, which also notices any change of them.
namespace treemd::secrets
{
    /// Is wiped from the memory at its end.
    class Key
    {
    public:
        [[nodiscard]] static Key random();
        Key() = default;
        ~Key();
        Key(const Key& other) = default;
        Key& operator=(const Key& other) = default;
        std::array<std::uint8_t, 32> bytes{};
    };

    /// 64 hexadecimal digits that tell texts apart (BLAKE2b). Not for passwords, which could be guessed from it.
    [[nodiscard]] std::string fingerprint(std::string_view text);
    [[nodiscard]] std::string base64(std::string_view data);

    /// Overwrites a text before it is given back.
    void wipe(std::string& text);

    /// The key of a vault in a box that only the password opens. Another password means another box for the same key, so the
    /// texts need not be sealed anew.
    [[nodiscard]] std::string lockKey(const Key& key, std::string_view password);
    /// Nothing for a wrong password. Throws std::runtime_error for a box that is damaged or made by a later version.
    [[nodiscard]] std::optional<Key> unlockKey(const std::string& box, std::string_view password);

    /// Seals a text. @p owner is not kept, but the same one is needed for opening: a text cannot be put into another note.
    [[nodiscard]] std::string seal(const Key& key, std::string_view owner, std::string_view text);
    /// Throws std::runtime_error if the text was changed, belongs to another owner or was sealed with another key.
    [[nodiscard]] std::string open(const Key& key, std::string_view owner, std::string_view sealed);
}
