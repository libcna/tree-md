// The attachments of a Vault: files in <vault>/attachments/<UUID of the note>/ with a record in the database.
#include <fstream>

#include "treemd/core/utils/Utils.hpp"
#include "treemd/core/Vault.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    std::string Vault::freeName(Id noteId, const std::filesystem::path& directory, const std::string& wanted)
    {
        const std::string name = sanitizeFileName(wanted);
        const auto taken = [&](const std::string& candidate) {
            std::error_code error;
            return store_->attachmentByName(noteId, candidate).has_value() ||
                   std::filesystem::symlink_status(directory / candidate, error).type() != std::filesystem::file_type::not_found; // also a link to nothing
        };
        if (!taken(name))
            return name;
        const auto dot = name.rfind('.');
        const std::string stem = dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
        const std::string extension = dot == std::string::npos || dot == 0 ? std::string() : name.substr(dot);
        for (int number = 2;; ++number)
            if (std::string candidate = stem + " (" + std::to_string(number) + ")" + extension; !taken(candidate))
                return candidate;
    }

    Attachment Vault::attach(Id noteId, const std::filesystem::path& source)
    {
        const auto note = store_->info(noteId);
        if (!note)
            throw ModelError("The note does not exist.");
        store_->requireWritable(noteId);
        if (!std::filesystem::is_regular_file(source))
            throw ModelError("'" + source.string() + "' is not a file.");
        const auto directory = ownDirectory(note->uuid);
        std::filesystem::create_directories(directory);
        const std::string name = freeName(noteId, directory, source.filename().string());
        try
        {
            std::filesystem::copy_file(source, directory / name);
            // The copy of a file that is read-only is so, too, and Windows would not let it be removed.
            std::error_code ignored;
            std::filesystem::permissions(directory / name, std::filesystem::perms::owner_write, std::filesystem::perm_options::add, ignored);
            return store_->addAttachment(noteId, name, static_cast<std::int64_t>(std::filesystem::file_size(directory / name)));
        }
        catch (...)
        {
            std::error_code error;
            std::filesystem::remove(directory / name, error);
            throw;
        }
    }

    Attachment Vault::attachData(Id noteId, const std::string& fileName, std::string_view data)
    {
        const auto note = store_->info(noteId);
        if (!note)
            throw ModelError("The note does not exist.");
        store_->requireWritable(noteId);
        const auto directory = ownDirectory(note->uuid);
        std::filesystem::create_directories(directory);
        const std::string name = freeName(noteId, directory, fileName);
        try
        {
            std::ofstream out(directory / name, std::ios::binary);
            out.write(data.data(), static_cast<std::streamsize>(data.size()));
            out.close();
            if (!out)
                throw ModelError("'" + (directory / name).string() + "' could not be written.");
            return store_->addAttachment(noteId, name, static_cast<std::int64_t>(data.size()));
        }
        catch (...)
        {
            std::error_code error;
            std::filesystem::remove(directory / name, error);
            throw;
        }
    }

    std::filesystem::path Vault::attachmentFile(const Attachment& attachment)
    {
        const auto note = store_->info(attachment.noteId);
        return noteDirectory(note && isUuid(note->uuid) ? note->uuid : std::string("missing")) / std::filesystem::path(attachment.fileName).filename(); // never outside of it, whatever a database says
    }

    std::optional<std::filesystem::path> Vault::attachmentFile(Id noteId, const std::string& fileName)
    {
        const auto found = store_->attachmentByName(noteId, fileName);
        if (!found)
            return std::nullopt;
        return attachmentFile(*found);
    }

    void Vault::removeAttachment(Id attachmentId)
    {
        const auto found = store_->attachment(attachmentId);
        if (!found)
            return;
        store_->requireWritable(found->noteId);
        const auto note = store_->info(found->noteId);
        const auto directory = ownDirectory(note ? note->uuid : std::string());
        const auto file = attachmentFile(*found);
        // The file is put aside first, so that it can come back if the record cannot be removed.
        const auto aside = directory / (".removed-" + found->uuid);
        std::error_code error;
        const bool moved = (std::filesystem::rename(file, aside, error), !error);
        if (!moved && std::filesystem::exists(file))
            throw ModelError("The file " + file.string() + " cannot be removed: " + error.message());
        try
        {
            store_->removeAttachment(attachmentId);
        }
        catch (...)
        {
            if (moved)
                std::filesystem::rename(aside, file, error);
            throw;
        }
        std::filesystem::remove(aside, error);
        std::filesystem::remove(directory, error); // if it is empty now
    }
}
