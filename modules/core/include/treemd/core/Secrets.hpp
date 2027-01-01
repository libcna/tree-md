#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

/// The encryption of notes, made of the functions of Monocypher. Nothing here is of our own invention: a password becomes a
/// key with Argon2id, which takes 64 MiB of memory and so makes guessing expensive; texts are sealed with
/// XChaCha20-Poly1305, which also notices any change of them.
namespace treemd::core::secrets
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
    /// The same for something that comes in pieces. With a key nobody else can work it out, not even who has the text.
    class Fingerprint
    {
    public:
        Fingerprint();
        explicit Fingerprint(const Key& key);
        ~Fingerprint();
        Fingerprint(const Fingerprint&) = delete;
        Fingerprint& operator=(const Fingerprint&) = delete;
        Fingerprint& add(std::string_view piece);
        /// To be called once, at the end.
        [[nodiscard]] std::string finish();

    private:
        struct State;
        std::unique_ptr<State> state_;
    };
    [[nodiscard]] std::string base64(std::string_view data);
    /// Throws std::runtime_error if the text is none.
    [[nodiscard]] std::string unBase64(std::string_view text);
    /// The key as a text to be kept, and back. Nothing if the text is none.
    [[nodiscard]] std::string textOf(const Key& key);
    [[nodiscard]] std::optional<Key> keyOf(const std::string& text);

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
