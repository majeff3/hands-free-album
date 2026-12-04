#pragma once
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace album
{
    namespace fs = std::filesystem;
    using Id = std::int64_t;
    using Bytes = std::vector<std::uint8_t>;

    struct Root
    {
        std::string id;
        fs::path path;
        std::wstring name;
        std::string fileId;
    };

    enum class Sort { NameDesc, NameAsc, DateAsc, DateDesc };
    struct Settings
    {
        std::vector<Root> roots;
        Sort sort{Sort::NameDesc};
        int durationMs{3000};
    };
    struct Playlist
    {
        std::vector<fs::path> paths;
        size_t current{};
        bool move(int direction)
        {
            if (direction<0 && current>0) { --current; return true; }
            if (direction>0 && current+1<paths.size()) { ++current; return true; }
            return false;
        }
    };
    Playlist folderPlaylist(fs::path const& photo,Sort sort);
    bool samePath(fs::path const& a,fs::path const& b);
    enum class Kind { Group, Album, Image };

    struct Row
    {
        Kind kind{};
        fs::path relative;
        std::wstring name;
        Id count{}, imageId{}, rank{}, modified{};
        Bytes cover;
        fs::path coverPath;
    };

    struct AlbumFiles;
    struct Cursor
    {
        Id generation{}, rank{}, modified{};
        std::shared_ptr<AlbumFiles const> files;
    };

    struct Page
    {
        Id generation{}, lastSuccess{}, total{};
        bool album{}, found{}, restarted{};
        std::vector<Row> entries;
        std::optional<Cursor> next;
    };

    struct SourceEntry
    {
        std::wstring name;
        bool directory{};
        Id modified{}, size{};
    };

    struct AlbumFiles
    {
        Root root;
        Id generation{}, albumId{};
        fs::path directory;
        Sort sort;
        std::vector<SourceEntry> entries;
    };

    struct SourceCounters
    {
        inline static std::atomic<unsigned long long> directories{}, originals{}, fullImages{};
#ifdef ALBUM_DESKTOP_TESTS
        inline static std::atomic<unsigned long long> coverWriteAttempts{};
#endif
    };

    bool nameLess(std::wstring_view left, std::wstring_view right);
    std::vector<SourceEntry> listSource(fs::path const& directory, std::stop_token stop = {});
    void orderPhotos(std::vector<SourceEntry>& entries, Sort sort);
    Id directoryTime(fs::path const& directory);
    Root identifyRoot(fs::path const& path);
    Settings readSettings(fs::path const& data);
    void saveSettings(fs::path const& data, Settings const& settings);

    class Catalog
    {
    public:
        explicit Catalog(fs::path data) : m_data(std::move(data)) {}
        Settings initialize(int schemaVersion = 3, std::function<void()> const& beforeUpgradeCommit = {}) const;
        Settings settings(std::stop_token stop = {}) const;
        Root add(fs::path const& path) const;
        void remove(std::string const& id) const;
        void setSort(Sort sort) const;
        void setDuration(int milliseconds,std::stop_token superseded = {}) const;
        Id generation(std::string const& root) const;
        Id rebuild(Root const& root, std::stop_token stop = {},
                   std::function<void()> const& beforePublish = {}) const;
        Page page(std::string const& root, fs::path const& relative, std::optional<Cursor> after = {},
                  int folderLimit = 12, int imageLimit = 50, Sort sort = Sort::NameDesc, std::stop_token stop = {}) const;
        Bytes loadCover(Root const& root, Id gen, fs::path const& folder, Sort sort, std::stop_token stop = {}) const;
        Playlist playlist(fs::path const& photo, Sort sort, std::string const& preferredRoot = {}) const;
        Bytes thumbnail(std::string const& root, Id gen, Id imageId) const;
        fs::path database() const { return m_data / L"library.sqlite3"; }
    private:
        std::shared_ptr<AlbumFiles const> albumFiles(Root const& root, Id gen, Id albumId, fs::path const& folder,
                                                   Sort sort, std::stop_token stop = {},
                                                   std::shared_ptr<AlbumFiles const> retained = {}) const;
        mutable std::mutex m_filesMutex;
        mutable std::shared_ptr<AlbumFiles const> m_files;
        fs::path m_data;
    };
}
