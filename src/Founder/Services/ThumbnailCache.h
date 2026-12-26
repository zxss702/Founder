#pragma once
#include <string>
#include <vector>
#include <list>
#include <deque>
#include <unordered_map>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <functional>
#include <memory>
#include <cstdint>
#include <winrt/Microsoft.UI.Xaml.Media.h>

namespace FounderCore
{
    struct DecodedThumbnail
    {
        int width{ 0 };
        int height{ 0 };
        std::vector<uint8_t> bgraPixels;
    };

    class ThumbnailCache
    {
    public:
        static ThumbnailCache& Instance();

        struct PredecodeItem
        {
            std::wstring path;
            int64_t modifiedTicks{ 0 };
            bool isDirectory{ false };
            uint32_t tagTintArgb{ 0 };
        };

        // Pre-decode a batch of visible items in parallel into the LRU cache (with a tight wall-clock budget)
        // so opening a folder shows items with their icons already ready (zero blank-icon flash!)
        void PredecodeBatch(
            std::vector<PredecodeItem> const& items,
            int sizeBucket,
            std::shared_ptr<std::atomic<uint64_t>> const& activeGen,
            uint64_t generation,
            uint64_t maxBudgetMs = 240);

        // Check thread-safe bounded LRU cache (returns nullptr on miss)
        std::shared_ptr<DecodedThumbnail> TryGetCached(
            std::wstring const& path,
            int sizeBucket,
            int64_t modifiedTicks,
            uint32_t tagTintArgb = 0);

        // O(1) lock-fast per-extension / folder placeholder icon cache (zero disk I/O)
        std::shared_ptr<DecodedThumbnail> TryGetCachedExtIcon(
            std::wstring const& extension,
            bool isDirectory,
            int sizeBucket,
            uint32_t tagTintArgb = 0);

        // Immediately purge queued work from superseded folder generations
        void CancelStaleRequests(
            std::shared_ptr<std::atomic<uint64_t>> const& activeGen,
            uint64_t currentGeneration);

        // Enqueue async decode on bounded 3-thread COM worker pool; skips stale generation jobs automatically
        void RequestThumbnailAsync(
            std::wstring path,
            int sizeBucket,
            int64_t modifiedTicks,
            bool isDirectory,
            uint32_t tagTintArgb,
            uint64_t generation,
            std::shared_ptr<std::atomic<uint64_t>> activeGen,
            std::function<void(std::shared_ptr<DecodedThumbnail>)> onDecoded);

        // True when a callback payload is the "dropped from queue" sentinel (width == 0, empty pixels)
        static bool IsDroppedMarker(std::shared_ptr<DecodedThumbnail> const& d) noexcept
        {
            return d && d->width == 0 && d->height == 0 && d->bgraPixels.empty();
        }

        // Convert decoded premultiplied BGRA buffer into a WinUI WriteableBitmap (fast memcpy on UI thread)
        static winrt::Microsoft::UI::Xaml::Media::ImageSource CreateImageSourceOnUIThread(DecodedThumbnail const& thumb);

        // Decode directly on current COM thread (used by workers)
        static std::shared_ptr<DecodedThumbnail> DecodeShellThumbnail(
            std::wstring const& path,
            int sizePx,
            bool isDirectory = false,
            uint32_t tagTintArgb = 0);

        void Clear();
        void Shutdown();

    private:
        ThumbnailCache();
        ~ThumbnailCache();

        struct Request
        {
            std::wstring path;
            int sizeBucket{ 96 };
            int64_t modifiedTicks{ 0 };
            bool isDirectory{ false };
            uint32_t tagTintArgb{ 0 };
            uint64_t generation{ 0 };
            std::shared_ptr<std::atomic<uint64_t>> activeGen;
            std::function<void(std::shared_ptr<DecodedThumbnail>)> onDecoded;
        };

        struct CacheEntry
        {
            std::wstring key;
            std::shared_ptr<DecodedThumbnail> data;
        };

        static std::wstring MakeKey(std::wstring const& path, int sizeBucket, int64_t modifiedTicks, uint32_t tagTintArgb);
        static std::wstring MakeExtKey(std::wstring const& extension, bool isDirectory, int sizeBucket, uint32_t tagTintArgb);
        void PutCache(std::wstring const& key, std::shared_ptr<DecodedThumbnail> data);
        void PutExtIconIfEligible(std::wstring const& path, bool isDirectory, int sizeBucket, uint32_t tagTintArgb, std::shared_ptr<DecodedThumbnail> const& data);
        void WorkerLoop();

        static constexpr size_t kMaxCacheEntries = 2048;

        std::mutex m_cacheMutex;
        std::list<CacheEntry> m_lruList;
        std::unordered_map<std::wstring, std::list<CacheEntry>::iterator> m_lruMap;
        std::unordered_map<std::wstring, std::shared_ptr<DecodedThumbnail>> m_extIconCache;

        std::mutex m_queueMutex;
        std::condition_variable m_queueCv;
        std::deque<Request> m_queue;
        std::atomic<bool> m_stop{ false };
        std::vector<std::thread> m_workers;
    };
}
