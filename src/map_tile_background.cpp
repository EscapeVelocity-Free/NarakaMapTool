#include "map_tile_background.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <system_error>

#include "logger.h"

namespace fs = std::filesystem;
using namespace Gdiplus;

namespace {
// Keep at most 128 MiB of decoded 256x256 tiles, in addition to the base image.
constexpr std::size_t kTileBudget = 128u * 1024 * 1024;
constexpr std::size_t kTileBytes = MapTileBackground::kTileSize * MapTileBackground::kTileSize * 4;

fs::path resolvePath(fs::path path) {
    std::error_code error;
    if (fs::exists(path, error)) return path;
    const auto preferred = path.extension();
    for (const auto* extension : {L".png", L".jpg", L".jpeg"}) {
        if (preferred == extension) continue;
        path.replace_extension(extension);
        if (fs::exists(path, error)) return path;
    }
    return {};
}

// Materialize pixels on the worker. Image::FromFile alone can defer decoding
// until the first DrawImage on the UI thread and keeps the source file open.
MapTileBackground::TileImage decode(const fs::path& path, bool tile) {
    if (path.empty()) return {};
    Image source(path.c_str());
    if (source.GetLastStatus() != Ok) return {};
    const auto width = source.GetWidth();
    const auto height = source.GetHeight();
    if (tile && (width != MapTileBackground::kTileSize || height != MapTileBackground::kTileSize)) {
        Logger::warn("Unexpected tile size: {}x{}", width, height);
        return {};
    }
    auto pixels = std::make_shared<Bitmap>(width, height, PixelFormat32bppPARGB);
    if (pixels->GetLastStatus() != Ok) return {};
    Graphics g(pixels.get());
    g.SetCompositingMode(CompositingModeSourceCopy);
    g.SetInterpolationMode(InterpolationModeNearestNeighbor);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    if (g.DrawImage(&source, 0, 0, static_cast<int>(width), static_cast<int>(height)) != Ok) return {};
    return pixels;
}
}

MapTileBackground::MapTileBackground(std::size_t cacheCapacity)
    : m_cacheCapacity(std::clamp(cacheCapacity, std::size_t{1}, kTileBudget / kTileBytes)) {}

MapTileBackground::~MapTileBackground() {
    stop();
    clearCache();
}

void MapTileBackground::start() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_worker.joinable()) {
        return;
    }

    m_stop = false;
    m_worker = std::thread(&MapTileBackground::workerMain, this);
    Logger::info("Map tile worker started: cache_capacity={}", m_cacheCapacity);
}

void MapTileBackground::stop() {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_worker.joinable()) {
            return;
        }
        m_stop = true;
        m_mapRequest.reset();
        m_pending.clear();
        m_queuedKeys.clear();
        m_inFlightKeys.clear();
    }

    m_cv.notify_all();
    m_worker.join();
    m_notificationPending.store(false, std::memory_order_release);
    Logger::info("Map tile worker stopped.");
}

void MapTileBackground::setNotifyWindow(HWND hwnd) {
    m_notifyWindow.store(hwnd, std::memory_order_release);
}

void MapTileBackground::setRootPath(const fs::path& rootPath) {
    m_rootPath = rootPath;
    Logger::debug("Map tile root configured: {}", m_rootPath.string());
}

void MapTileBackground::setMap(const std::string& mapId, int layer) {
    clearCache();
    m_mapId = mapId;
    m_layer = layer;
}

void MapTileBackground::requestBackground(const fs::path& file) {
    if (m_requested) return;
    const auto base = m_rootPath / "tiles" / m_mapId;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_mapRequest = MapRequest{m_generation, file, base / (m_layer == 1 ? "underground" : "surface"),
            m_layer == 0 ? base : fs::path{}};
    }
    m_requested = true;
    m_cv.notify_one();
}

void MapTileBackground::clearCache() {
    m_cache.clear();
    m_lru.clear();
    m_background.reset();
    m_requested = false;
    m_levels.clear();
    m_maxZoom = -1;
    m_viewportZoom = -1;
    std::lock_guard<std::mutex> lock(m_mutex);
    ++m_generation;
    m_mapRequest.reset();
    m_mapResult.reset();
    m_pending.clear();
    m_inFlightKeys.clear();
    m_queuedKeys.clear();
    m_completed.clear();
}

void MapTileBackground::beginViewportRequest(
    int zoom, int firstX, int lastX, int firstY, int lastY) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_viewportZoom == zoom && m_viewportFirstX == firstX &&
        m_viewportLastX == lastX && m_viewportFirstY == firstY &&
        m_viewportLastY == lastY) {
        return;
    }

    m_viewportZoom = zoom;
    m_viewportFirstX = firstX;
    m_viewportLastX = lastX;
    m_viewportFirstY = firstY;
    m_viewportLastY = lastY;
    m_pending.clear();
    m_queuedKeys.clear();
}

void MapTileBackground::request(const TileKey& key) {
    if (key.zoom < 0 || key.zoom > kMaxSupportedZoom || key.x < 0 || key.y < 0) {
        return;
    }
    const int tileCount = 1 << key.zoom;
    if (key.x >= tileCount || key.y >= tileCount || isCached(key)) {
        return;
    }

    const auto level = std::find_if(m_levels.begin(), m_levels.end(),
        [&](const Level& source) { return source.zoom == key.zoom; });
    if (level == m_levels.end()) return;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        const RequestKey requestKey{m_generation, key};
        if (m_inFlightKeys.count(requestKey) || !m_queuedKeys.insert(requestKey).second) return;
        const auto relative = fs::path(std::to_string(key.x)) /
            (std::to_string(key.y) + level->extension.string());
        m_pending.push_back({key, m_generation, level->directory / relative,
            level->legacyDirectory.empty() ? fs::path{} : level->legacyDirectory / relative});
    }
    m_cv.notify_one();
}

MapTileBackground::TileImage MapTileBackground::find(const TileKey& key) {
    const auto it = m_cache.find(key);
    if (it == m_cache.end()) {
        return nullptr;
    }

    m_lru.splice(m_lru.end(), m_lru, it->second.lruPosition);
    it->second.lruPosition = std::prev(m_lru.end());
    return it->second.image;
}

bool MapTileBackground::isCached(const TileKey& key) const {
    return m_cache.find(key) != m_cache.end();
}

std::size_t MapTileBackground::drainCompleted() {
    std::deque<TileResult> results;
    std::uint64_t currentGeneration = 0;
    std::optional<MapResult> map;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        currentGeneration = m_generation;
        results.swap(m_completed);
        map.swap(m_mapResult);
        for (const auto& result : results) {
            const RequestKey requestKey{result.generation, result.key};
            m_queuedKeys.erase(requestKey);
            m_inFlightKeys.erase(requestKey);
        }
    }

    std::size_t applied = 0;
    if (map && map->generation == currentGeneration) {
        m_background = std::move(map->background);
        m_levels = std::move(map->levels);
        m_maxZoom = m_levels.empty() ? -1 : m_levels.back().zoom;
        ++applied;
    }
    for (const auto& result : results) {
        if (result.generation != currentGeneration) {
            continue;
        }
        cacheResult(result);
        ++applied;
    }

    m_notificationPending.store(false, std::memory_order_release);

    // A worker can finish between the queue swap and the notification reset.
    // Recheck the queue after resetting the flag so that no wake-up is lost.
    bool hasMoreResults = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        hasMoreResults = m_mapResult || !m_completed.empty();
    }
    if (hasMoreResults) {
        notifyMainThread();
    }

    if (applied > 0) {
        m_resultsSinceLastLog += applied;
        const ULONGLONG now = GetTickCount64();
        if (m_lastResultsLogTick == 0 || now - m_lastResultsLogTick >= 1000) {
            Logger::debug("Map background results applied: count={} cache_size={} map_id={} layer={}",
                m_resultsSinceLastLog, m_cache.size(), m_mapId, m_layer);
            m_lastResultsLogTick = now;
            m_resultsSinceLastLog = 0;
        }
    }
    return applied;
}

int MapTileBackground::preferredZoom(double mapScreenSize) const {
    if (m_levels.empty()) {
        return -1;
    }

    // Match source resolution to the displayed full-map size. At the default
    // view this selects z=3; zooming in naturally advances to z=4 and z=5.
    const double safeSize = (std::max)(1.0, mapScreenSize);
    int desiredZoom = static_cast<int>(std::ceil(std::log2(safeSize))) - 8;
    desiredZoom = (std::max)(0, (std::min)(kMaxSupportedZoom, desiredZoom));

    for (const auto& level : m_levels) {
        if (level.zoom >= desiredZoom) {
            return level.zoom;
        }
    }
    return m_maxZoom;
}

int MapTileBackground::maxZoom() const {
    return m_maxZoom;
}

bool MapTileBackground::hasTiles() const {
    return m_maxZoom >= 0;
}

std::size_t MapTileBackground::cachedTileCount() const {
    return m_cache.size();
}

void MapTileBackground::workerMain() {
    for (;;) {
        TileRequest request{};
        std::optional<MapRequest> map;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_cv.wait(lock, [this]() { return m_stop || m_mapRequest || !m_pending.empty(); });
            if (m_stop) return;
            if (m_mapRequest) {
                map.swap(m_mapRequest);
            } else {
                request = std::move(m_pending.front());
                m_pending.pop_front();
                const RequestKey key{request.generation, request.key};
                m_queuedKeys.erase(key);
                m_inFlightKeys.insert(key);
            }
        }

        if (map) {
            auto result = loadMap(*map);
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stop || result.generation != m_generation) continue;
            m_mapResult = std::move(result);
        } else {
            TileImage image;
            try {
                auto path = resolvePath(request.path);
                if (path.empty() && !request.legacyPath.empty()) path = resolvePath(request.legacyPath);
                image = decode(path, true);
            } catch (const std::exception& e) {
                Logger::warn("Map tile decode failed: {}", e.what());
            }
            std::lock_guard<std::mutex> lock(m_mutex);
            if (m_stop || request.generation != m_generation) continue;
            m_completed.push_back({request.key, request.generation, std::move(image)});
        }
        notifyMainThread();
    }
}

void MapTileBackground::notifyMainThread() {
    if (m_notificationPending.exchange(true, std::memory_order_acq_rel)) {
        return;
    }

    const HWND hwnd = m_notifyWindow.load(std::memory_order_acquire);
    if (!hwnd || !PostMessageW(hwnd, WM_APP + 2, 0, 0)) {
        m_notificationPending.store(false, std::memory_order_release);
    }
}

void MapTileBackground::cacheResult(const TileResult& result) {
    const auto existing = m_cache.find(result.key);
    if (existing != m_cache.end()) {
        existing->second.image = result.image;
        m_lru.splice(m_lru.end(), m_lru, existing->second.lruPosition);
        existing->second.lruPosition = std::prev(m_lru.end());
        return;
    }

    m_lru.push_back(result.key);
    m_cache.emplace(result.key, CacheEntry{result.image, std::prev(m_lru.end())});

    while (m_cache.size() > m_cacheCapacity) {
        const TileKey oldest = m_lru.front();
        m_lru.pop_front();
        m_cache.erase(oldest);
    }
}

MapTileBackground::MapResult MapTileBackground::loadMap(const MapRequest& request) {
    MapResult result{request.generation, {}, {}};
    try {
        result.background = decode(request.file, false);
        if (!result.background) Logger::warn("Map base image unavailable.");
        for (int zoom = 0; zoom <= kMaxSupportedZoom; ++zoom) {
            const auto folder = std::to_string(zoom);
            const auto directory = request.directory / folder;
            const auto legacy = request.legacyDirectory.empty() ? fs::path{} : request.legacyDirectory / folder;
            auto first = resolvePath(directory / "0" / "0.png");
            if (first.empty() && !legacy.empty()) first = resolvePath(legacy / "0" / "0.png");
            if (!first.empty()) result.levels.push_back({zoom, directory, legacy, first.extension()});
        }
    } catch (const std::exception& e) {
        Logger::warn("Map background load failed: {}", e.what());
    }
    return result;
}
