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
        bool operator==(Root const&) const = default;
    };

    enum class Sort { NameDesc, NameAsc, DateAsc, DateDesc };
    enum class Language { Traditional, Simplified, English };
    enum class Theme { Black, White, Yellow };
    inline constexpr wchar_t const* themeTags[]{L"black", L"white", L"yellow"};
    inline constexpr wchar_t const* languageTags[]{L"zh-Hant", L"zh-Hans", L"en"};
    struct RootPath { std::string id; fs::path path; };
    struct CoverLayout
    {
        static constexpr int minWidth=80, defaultWidth=140, maxWidth=320, widthStep=10;
        static constexpr int defaultPerPage=12, maxPerPage=100;
        int width{defaultWidth};
        int perPage{defaultPerPage};
        bool automatic{true};
        static int heightFor(int width) { return width*3/5; }
        static bool validWidth(double n) {
            return n>=minWidth && n<=maxWidth && n==static_cast<int>(n) && static_cast<int>(n)%widthStep==0;
        }
        static bool validCount(double n) { return n>=1 && n<=maxPerPage && n==static_cast<int>(n); }
    };
    struct Settings
    {
        std::vector<Root> roots;
        Sort sort{Sort::NameDesc};
        int durationMs{3000};
        Language language{Language::Traditional};
        std::optional<int> defaultDurationMs;
        CoverLayout covers;
        Theme theme{Theme::White};
        int playbackDefaultMs() const { return defaultDurationMs.value_or(durationMs); }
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
    bool includesPath(fs::path const& base,fs::path const& child);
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
        Kind kind{Kind::Group};
        bool imageBookmark{}; // Restore a compact album by rank without retaining its file list.
    };

    struct Page
    {
        Id generation{}, lastSuccess{}, total{};
        bool album{}, found{}, restarted{};
        std::vector<Row> entries;
        std::optional<Cursor> next;
        // The current album snapshot remains usable even on the first or last page.
        std::optional<Cursor> imageStart;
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
        static constexpr int currentSchema = 6;
        Settings initialize(int schemaVersion = currentSchema, std::function<void()> const& beforeUpgradeCommit = {}) const;
        Settings settings(std::stop_token stop = {}) const;
        Settings applySettings(Settings const& original, std::vector<RootPath> const& paths,
                               Language language, int defaultDurationMs, std::optional<CoverLayout> covers = {},
                               std::optional<Theme> theme = {}) const;
        Root add(fs::path const& path) const;
        void remove(std::string const& id) const;
        void setSort(Sort sort) const;
        void setDuration(int milliseconds,std::stop_token superseded = {}) const;
        Id generation(std::string const& root) const;
        bool needsFormatScan(std::string const& root) const;
        std::vector<Root> editAlbum(Root const& origin,fs::path const& path,std::string const& fileId,
                                    bool restoring,std::stop_token stop,std::function<void()> const& move) const;
        void refreshFormats(Root const& root,std::stop_token stop={}) const;
        std::vector<fs::path> children(std::string const& root,fs::path const& folder,Sort sort,std::stop_token stop = {}) const;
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
