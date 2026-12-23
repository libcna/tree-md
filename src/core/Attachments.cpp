// The attachments of a Vault: files in <vault>/attachments/<UUID of the note>/ with a record in the database.
#include <fstream>

#include "core/Util.hpp"
#include "core/Vault.hpp"

namespace treemd
{
    std::string Vault::freeName(Id noteId, const std::filesystem::path& directory, const std::string& wanted)
    {
        const std::string name = sanitizeFileName(wanted);
        const auto taken = [&](const std::string& candidate) {
            std::error_code error;
            return store_->attachmentByName(noteId, candidate).has_value() || std::filesystem::exists(directory / candidate, error);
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
        const auto directory = noteDirectory(note->uuid);
        std::filesystem::create_directories(directory);
        const std::string name = freeName(noteId, directory, source.filename().string());
        std::filesystem::copy_file(source, directory / name);
        try
        {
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
        const auto directory = noteDirectory(note->uuid);
        std::filesystem::create_directories(directory);
        const std::string name = freeName(noteId, directory, fileName);
        {
            std::ofstream out(directory / name, std::ios::binary);
            out.write(data.data(), static_cast<std::streamsize>(data.size()));
            out.close();
            if (!out)
                throw ModelError("'" + (directory / name).string() + "' could not be written.");
        }
        return store_->addAttachment(noteId, name, static_cast<std::int64_t>(data.size()));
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

    std::string Vault::renameAttachment(Id attachmentId, const std::string& fileName)
    {
        const auto found = store_->attachment(attachmentId);
        if (!found)
            throw ModelError("The attachment does not exist.");
        if (sanitizeFileName(fileName) == found->fileName)
            return found->fileName;
        store_->requireWritable(found->noteId);
        const auto file = attachmentFile(*found);
        const std::string name = freeName(found->noteId, file.parent_path(), fileName);
        std::filesystem::rename(file, file.parent_path() / name);
        store_->renameAttachment(attachmentId, name);
        return name;
    }

    void Vault::removeAttachment(Id attachmentId)
    {
        const auto found = store_->attachment(attachmentId);
        if (!found)
            return;
        const auto file = attachmentFile(*found);
        store_->removeAttachment(attachmentId);
        std::error_code error;
        std::filesystem::remove(file, error);
        std::filesystem::remove(file.parent_path(), error); // the directory of the note, if it is empty now
    }
}
