#include "treemd/core/Database.hpp"

#include <algorithm>
#include <utility>

#include <sqlite3.h>

#include "treemd/core/Query.hpp"
#include "treemd/core/utils/Utils.hpp"

namespace treemd::core
{
    using namespace treemd::core::utils;
    
    namespace
    {
        [[noreturn]] void fail(sqlite3* database, const std::string& what)
        {
            throw SqlError(what + ": " + (database != nullptr ? sqlite3_errmsg(database) : "no database"), database != nullptr ? sqlite3_extended_errcode(database) : SQLITE_ERROR);
        }

        void check(sqlite3* database, int code, const char* what)
        {
            if (code != SQLITE_OK)
                fail(database, what);
        }

        /// SQL functions fold(text) and skey(text): foldCase() and searchKey().
        template <std::string (*Map)(std::string_view)>
        void mapText(sqlite3_context* context, int, sqlite3_value** values)
        {
            const auto* text = sqlite3_value_text(values[0]);
            if (text == nullptr)
            {
                sqlite3_result_null(context);
                return;
            }
            const std::string result = Map(std::string_view(reinterpret_cast<const char*>(text), static_cast<std::size_t>(sqlite3_value_bytes(values[0]))));
            sqlite3_result_text(context, result.data(), static_cast<int>(result.size()), SQLITE_TRANSIENT);
        }

        std::string_view textOf(sqlite3_value* value)
        {
            const auto* text = sqlite3_value_text(value);
            return text == nullptr ? std::string_view() : std::string_view(reinterpret_cast<const char*>(text), static_cast<std::size_t>(sqlite3_value_bytes(value)));
        }

        /// SQL function vcmp(value, wanted): compareValues(), or NULL if there is no value, or a number is wanted and the value is none.
        void compareTexts(sqlite3_context* context, int, sqlite3_value** values)
        {
            const std::string_view value = textOf(values[0]), wanted = textOf(values[1]);
            if (trim(value).empty() || (isNumber(wanted) && !isNumber(value)))
                sqlite3_result_null(context);
            else
                sqlite3_result_int(context, compareValues(value, wanted));
        }
    }

    Statement::Statement(sqlite3* database, std::string_view sql) : database_(database)
    {
        if (sqlite3_prepare_v2(database_, sql.data(), static_cast<int>(sql.size()), &statement_, nullptr) != SQLITE_OK)
            fail(database_, "prepare '" + std::string(sql) + "'");
    }

    Statement::~Statement() { sqlite3_finalize(statement_); }

    Statement::Statement(Statement&& other) noexcept : database_(other.database_), statement_(other.statement_) { other.statement_ = nullptr; }

    Statement& Statement::bind(int index, std::int64_t value)
    {
        check(database_, sqlite3_bind_int64(statement_, index, value), "bind");
        return *this;
    }

    Statement& Statement::bind(int index, std::string_view value)
    {
        check(database_, sqlite3_bind_text(statement_, index, value.data(), static_cast<int>(value.size()), SQLITE_TRANSIENT), "bind");
        return *this;
    }

    Statement& Statement::bind(int index, std::nullptr_t)
    {
        check(database_, sqlite3_bind_null(statement_, index), "bind");
        return *this;
    }

    bool Statement::step()
    {
        const int code = sqlite3_step(statement_);
        if (code == SQLITE_ROW)
            return true;
        if (code != SQLITE_DONE)
            fail(database_, "step");
        return false;
    }

    void Statement::run()
    {
        while (step())
        {
        }
    }

    void Statement::reset()
    {
        sqlite3_reset(statement_);
        sqlite3_clear_bindings(statement_);
    }

    bool Statement::isNull(int column) const { return sqlite3_column_type(statement_, column) == SQLITE_NULL; }
    std::int64_t Statement::integer(int column) const { return sqlite3_column_int64(statement_, column); }
    std::string Statement::text(int column) const
    {
        const auto* text = sqlite3_column_text(statement_, column);
        return text == nullptr ? std::string() : std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(sqlite3_column_bytes(statement_, column)));
    }

    Database::Database(const std::filesystem::path& file)
    {
        if (sqlite3_open_v2(file.string().c_str(), &handle_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK)
        {
            const std::string message = handle_ != nullptr ? sqlite3_errmsg(handle_) : "out of memory";
            sqlite3_close(handle_);
            handle_ = nullptr;
            throw SqlError("open '" + file.string() + "': " + message, SQLITE_CANTOPEN);
        }
        sqlite3_extended_result_codes(handle_, 1);
        sqlite3_busy_timeout(handle_, 3000);
        check(handle_, sqlite3_create_function(handle_, "fold", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, mapText<foldCase>, nullptr, nullptr), "create function");
        check(handle_, sqlite3_create_function(handle_, "skey", 1, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, mapText<searchKey>, nullptr, nullptr), "create function");
        check(handle_, sqlite3_create_function(handle_, "vcmp", 2, SQLITE_UTF8 | SQLITE_DETERMINISTIC, nullptr, compareTexts, nullptr, nullptr), "create function");
    }

    Database::~Database() { sqlite3_close(handle_); }

    void Database::execute(const std::string& sql)
    {
        char* message = nullptr;
        if (sqlite3_exec(handle_, sql.c_str(), nullptr, nullptr, &message) != SQLITE_OK)
        {
            const std::string text = message != nullptr ? message : "error";
            sqlite3_free(message);
            throw SqlError("execute: " + text, sqlite3_extended_errcode(handle_));
        }
    }

    Id Database::lastInsertId() const { return sqlite3_last_insert_rowid(handle_); }
    int Database::changes() const { return sqlite3_changes(handle_); }
    int Database::allChanges() const { return sqlite3_total_changes(handle_); }

    void Database::afterCommit(std::function<void()> action)
    {
        if (depth_ == 0)
            action();
        else
            waiting_.push_back(std::move(action));
    }

    Transaction::Transaction(Database& database) : database_(database), waiting_(database.waiting_.size())
    {
        database_.execute(database_.depth_ == 0 ? "BEGIN IMMEDIATE" : "SAVEPOINT nested" + std::to_string(database_.depth_));
        ++database_.depth_;
    }

    Transaction::~Transaction()
    {
        if (done_)
            return;
        --database_.depth_;
        database_.waiting_.resize(std::min(waiting_, database_.waiting_.size()));
        try
        {
            if (database_.depth_ == 0)
                database_.execute("ROLLBACK");
            else
                database_.execute("ROLLBACK TO nested" + std::to_string(database_.depth_) + "; RELEASE nested" + std::to_string(database_.depth_));
        }
        catch (const SqlError&)
        {
            // Nothing to roll back any more: SQLite has ended the transaction itself.
        }
    }

    void Transaction::commit()
    {
        if (done_)
            return;
        done_ = true;
        --database_.depth_;
        if (database_.depth_ > 0)
        {
            database_.execute("RELEASE nested" + std::to_string(database_.depth_));
            return;
        }
        const auto actions = std::exchange(database_.waiting_, {});
        try
        {
            database_.execute("COMMIT");
        }
        catch (const SqlError&)
        {
            // A deferred constraint was violated: SQLite keeps the transaction open, so it is given up here.
            try
            {
                database_.execute("ROLLBACK");
            }
            catch (const SqlError&)
            {
            }
            throw;
        }
        for (const auto& action : actions)
            action();
    }
}
