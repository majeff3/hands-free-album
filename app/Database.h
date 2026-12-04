#pragma once
#include "Catalog.h"
#include <sqlite3.h>
#include <winrt/base.h>
#include <stdexcept>

namespace album::sql
{
    inline constexpr int busyTimeoutMs=15000;

    struct Error : std::runtime_error
    {
        Error(int result, char const* message) : std::runtime_error(message), code(result) {}
        int code;
    };

    class Connection
    {
    public:
        Connection(fs::path const& path, bool write)
        {
            auto utf8 = winrt::to_string(path.native());
            int flags = write ? SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE : SQLITE_OPEN_READONLY;
            int result = sqlite3_open_v2(utf8.c_str(), &handle, flags | SQLITE_OPEN_NOMUTEX, nullptr);
            if (result != SQLITE_OK)
            {
                Error error(result, handle ? sqlite3_errmsg(handle) : "SQLite open failed");
                sqlite3_close(handle);
                throw error;
            }
            sqlite3_busy_timeout(handle, busyTimeoutMs);
            if (write) exec("PRAGMA foreign_keys=ON");
        }
        Connection(Connection const&) = delete;
        ~Connection() { sqlite3_close_v2(handle); }
        void check(int result) const
        {
            if (result != SQLITE_OK) throw Error(result, sqlite3_errmsg(handle));
        }
        void exec(char const* sql) const { check(sqlite3_exec(handle,sql,nullptr,nullptr,nullptr)); }
        sqlite3* handle{};
    };

    class Statement
    {
    public:
        Statement(Connection const& db, char const* sql) : m_db(db)
        {
            db.check(sqlite3_prepare_v2(db.handle, sql, -1, &m_stmt, nullptr));
        }
        Statement(Statement const&) = delete;
        ~Statement() { sqlite3_finalize(m_stmt); }
        void bind(int n, Id x) { m_db.check(sqlite3_bind_int64(m_stmt,n,x)); }
        void bind(int n, std::string const& x) { m_db.check(sqlite3_bind_text(m_stmt,n,x.data(),int(x.size()),SQLITE_TRANSIENT)); }
        void bind(int n, std::wstring const& x) { bind(n,winrt::to_string(x)); }
        void bind(int n, Bytes const& x) { m_db.check(sqlite3_bind_blob(m_stmt,n,x.data(),int(x.size()),SQLITE_TRANSIENT)); }
        void null(int n) { m_db.check(sqlite3_bind_null(m_stmt,n)); }
        bool next()
        {
            int result = sqlite3_step(m_stmt);
            if (result == SQLITE_ROW) return true;
            if (result != SQLITE_DONE) m_db.check(result);
            return false;
        }
        void run()
        {
            next();
            m_db.check(sqlite3_reset(m_stmt));
            m_db.check(sqlite3_clear_bindings(m_stmt));
        }
        Id number(int n) const { return sqlite3_column_int64(m_stmt,n); }
        std::wstring wide(int n) const
        {
            auto text = static_cast<wchar_t const*>(sqlite3_column_text16(m_stmt,n));
            return text ? std::wstring(text,sqlite3_column_bytes16(m_stmt,n)/sizeof(wchar_t)) : std::wstring{};
        }
        Bytes bytes(int n) const
        {
            auto p = static_cast<std::uint8_t const*>(sqlite3_column_blob(m_stmt,n));
            return p ? Bytes(p,p+sqlite3_column_bytes(m_stmt,n)) : Bytes{};
        }
    private:
        Connection const& m_db;
        sqlite3_stmt* m_stmt{};
    };

    class Transaction
    {
    public:
        Transaction(Connection const& db, bool write) : m_db(db) { db.exec(write ? "BEGIN IMMEDIATE" : "BEGIN"); }
        Transaction(Transaction const&) = delete;
        ~Transaction() { if (m_active) sqlite3_exec(m_db.handle,"ROLLBACK",nullptr,nullptr,nullptr); }
        void commit() { m_db.exec("COMMIT"); m_active = false; }
    private:
        Connection const& m_db;
        bool m_active{true};
    };
}
