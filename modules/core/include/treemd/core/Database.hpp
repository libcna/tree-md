#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace treemd::core
{
    using Id = std::int64_t;

    /// An error reported by SQLite, with its message.
    class SqlError : public std::runtime_error
    {
    public:
        SqlError(const std::string& message, int code) : std::runtime_error(message), code_(code) {}
        [[nodiscard]] int code() const { return code_; }

    private:
        int code_;
    };

    /// A prepared statement. Parameters are numbered from 1, columns from 0.
    class Statement
    {
    public:
        Statement(sqlite3* database, std::string_view sql);
        ~Statement();
        Statement(Statement&& other) noexcept;
        Statement& operator=(Statement&&) = delete;
        Statement(const Statement&) = delete;
        Statement& operator=(const Statement&) = delete;

        Statement& bind(int index, std::int64_t value);
        Statement& bind(int index, int value) { return bind(index, static_cast<std::int64_t>(value)); }
        Statement& bind(int index, bool value) { return bind(index, static_cast<std::int64_t>(value ? 1 : 0)); }
        Statement& bind(int index, std::string_view value);
        Statement& bind(int index, const std::string& value) { return bind(index, std::string_view(value)); }
        Statement& bind(int index, const char* value) { return bind(index, std::string_view(value)); }
        Statement& bind(int index, std::nullptr_t);
        Statement& bind(int index, const std::optional<std::int64_t>& value) { return value ? bind(index, *value) : bind(index, nullptr); }

        /// Binds the arguments to the parameters 1, 2, ...
        template <typename... Args>
        Statement& bindAll(const Args&... args)
        {
            int index = 0;
            (bind(++index, args), ...);
            return *this;
        }

        /// Goes to the next row; false when there is none.
        bool step();
        /// Runs a statement that returns nothing.
        void run();
        void reset();

        [[nodiscard]] bool isNull(int column) const;
        [[nodiscard]] std::int64_t integer(int column) const;
        [[nodiscard]] int number(int column) const { return static_cast<int>(integer(column)); }
        [[nodiscard]] bool flag(int column) const { return integer(column) != 0; }
        [[nodiscard]] std::string text(int column) const;
        [[nodiscard]] std::optional<std::int64_t> optionalInteger(int column) const { return isNull(column) ? std::nullopt : std::optional(integer(column)); }

    private:
        sqlite3* database_;
        sqlite3_stmt* statement_ = nullptr;
    };

    /// A connection to one database file.
    class Database
    {
    public:
        /// Opens the file and creates it if it does not exist. ":memory:" is a database that is not stored.
        explicit Database(const std::filesystem::path& file);
        ~Database();
        Database(const Database&) = delete;
        Database& operator=(const Database&) = delete;

        [[nodiscard]] Statement prepare(std::string_view sql) { return Statement(handle_, sql); }
        /// Runs statements without parameters, separated by semicolons.
        void execute(const std::string& sql);
        /// Prepares, binds the arguments and runs.
        template <typename... Args>
        void run(std::string_view sql, const Args&... args)
        {
            prepare(sql).bindAll(args...).run();
        }
        /// Prepares and binds; the caller steps.
        template <typename... Args>
        [[nodiscard]] Statement query(std::string_view sql, const Args&... args)
        {
            Statement statement = prepare(sql);
            statement.bindAll(args...);
            return statement;
        }
        [[nodiscard]] Id lastInsertId() const;
        [[nodiscard]] int changes() const;
        /// How many rows were changed since the file was opened. As long as it is the same, nothing was.
        [[nodiscard]] int allChanges() const;
        [[nodiscard]] sqlite3* handle() const { return handle_; }
        /// Does what cannot be rolled back, such as a change of files, as soon as the present transaction is committed: at once if
        /// there is none, and never if it is given up.
        void afterCommit(std::function<void()> action);

    private:
        friend class Transaction;
        sqlite3* handle_ = nullptr;
        int depth_ = 0; ///< of nested transactions
        std::vector<std::function<void()>> waiting_;
    };

    /// Everything between the constructor and commit() happens or does not. Transactions may be nested; the inner ones
    /// are savepoints.
    class Transaction
    {
    public:
        explicit Transaction(Database& database);
        ~Transaction();
        Transaction(const Transaction&) = delete;
        Transaction& operator=(const Transaction&) = delete;
        void commit();

    private:
        Database& database_;
        std::size_t waiting_; ///< how many actions were there before
        bool done_ = false;
    };
}
