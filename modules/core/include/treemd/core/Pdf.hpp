#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

/// Takes pages out of a PDF, so that only those of them are sent somewhere that are wanted. Nothing is drawn or changed: what a
/// page needs, such as fonts and pictures, is copied as it is.
namespace treemd::core::pdf
{
    /// "1-10, 15" as numbers, in order and each once; throws std::runtime_error with what is wrong with it. @p count: how many
    /// pages there are. "20-" goes to the last one.
    [[nodiscard]] std::vector<std::size_t> pagesIn(const std::string& text, std::size_t count);
    /// The opposite: "1-10, 15".
    [[nodiscard]] std::string pagesText(const std::vector<std::size_t>& pages);

    /// Unpacks what is compressed by zlib. What can be read of damaged data comes out; it ends at @p most bytes.
    [[nodiscard]] std::string inflate(const std::string& data, std::size_t most);

    class Document
    {
    public:
        /// Reads a file that is in the memory, which may be damaged or made to do harm. Throws std::runtime_error if it is no PDF, is
        /// encrypted or has no pages that can be found.
        explicit Document(std::string bytes);
        ~Document();
        Document(Document&&) noexcept;
        Document& operator=(Document&&) noexcept;

        [[nodiscard]] std::size_t pages() const;
        /// A PDF with only these pages, counted from 1. Throws std::runtime_error if it cannot be told for sure what belongs to them, unless
        /// they are all there are.
        [[nodiscard]] std::string pick(const std::vector<std::size_t>& numbers) const;

    private:
        struct File;
        Document();
        std::unique_ptr<File> file_;
    };
}
