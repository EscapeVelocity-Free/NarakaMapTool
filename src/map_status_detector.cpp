#include "map_status_detector.h"
#include <chrono>
#include <thread>
#include "config_manager.h"
#include "logger.h"

MapStatusDetector::MapStatusDetector(QObject* parent) : QObject(parent) {
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, &MapStatusDetector::processTick);
    m_sampler = QThread::create([this, x = ConfigManager::detectorX, y = ConfigManager::detectorY]() {
        sampleMap(x, y);
    });
    m_sampler->start();
    m_timer->start(kIntervalMs);
    Logger::info("Map status detector started: interval_ms={} threshold={} detector=({}, {})",
        kIntervalMs, THRESHOLD, ConfigManager::detectorX, ConfigManager::detectorY);
}

MapStatusDetector::~MapStatusDetector() {
    m_timer->stop();
    m_sampler->requestInterruption();
    m_sampler->wait();
    delete m_sampler;
}

void MapStatusDetector::setShortcutHandlingSuspended(bool suspended) {
    if (m_shortcutHandlingSuspended == suspended) {
        return;
    }

    m_shortcutHandlingSuspended = suspended;
    clearRouteKeyStates();
    Logger::info("Map shortcut handling suspended: suspended={}", suspended);
}

void MapStatusDetector::processTick() {
    // Only deliver the latest confirmed state after a busy UI frame.
    const bool open = m_confirmedOpen.load(std::memory_order_relaxed);
    if (open != m_isMapOpen) {
        m_isMapOpen = open;
        Logger::info("Map visibility confirmed: open={}", open);
        emit mapVisibilityChanged(open);
    }

    if (m_isMapOpen && !m_shortcutHandlingSuspended) {
        if (isKeyPressedOnce(VK_LMENU, m_altWasPressed)) {
            Logger::info("Detected Alt navigation shortcut while map is open.");
            emit altTriggered();
        }

        if (isKeyPressedOnce(VK_SCROLL, m_routeToggleWasPressed)) {
            Logger::info("Detected ScrollLock route visibility shortcut while map is open.");
            emit routeToggleTriggered();
        }
        if (isKeyPressedOnce(VK_PAUSE, m_routeStartWasPressed)) {
            Logger::info("Detected Pause route start shortcut while map is open.");
            emit routeStartTriggered();
        }
        if (isKeyPressedOnce(VK_INSERT, m_routeExcludeWasPressed)) {
            Logger::info("Detected Insert route exclusion shortcut while map is open.");
            emit routeExcludeTriggered();
        }
        if (isKeyPressedOnce(VK_HOME, m_routeResetWasPressed)) {
            Logger::info("Detected Home route reset shortcut while map is open.");
            emit routeResetTriggered();
        }
    }
    else {
        clearRouteKeyStates();
    }
}

bool MapStatusDetector::isKeyPressedOnce(int vk, bool& wasPressed) {
    SHORT state = GetAsyncKeyState(vk);
    bool down = (state & 0x8000) != 0;
    bool pressedSinceLastCall = (state & 0x0001) != 0;
    bool triggered = pressedSinceLastCall || (down && !wasPressed);
    wasPressed = down;
    return triggered;
}

void MapStatusDetector::clearRouteKeyStates() {
    m_altWasPressed = (GetAsyncKeyState(VK_LMENU) & 0x8000) != 0;
    m_routeToggleWasPressed = (GetAsyncKeyState(VK_SCROLL) & 0x8000) != 0;
    m_routeStartWasPressed = (GetAsyncKeyState(VK_PAUSE) & 0x8000) != 0;
    m_routeExcludeWasPressed = (GetAsyncKeyState(VK_INSERT) & 0x8000) != 0;
    m_routeResetWasPressed = (GetAsyncKeyState(VK_HOME) & 0x8000) != 0;
}

void MapStatusDetector::sampleMap(int x, int y) {
    // One capture covers the original 13-pixel disk. The buffer belongs to this thread.
    constexpr int radius = 2;
    constexpr int side = 2 * radius + 1;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = side;
    info.bmiHeader.biHeight = -side;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC memory = CreateCompatibleDC(nullptr);
    HBITMAP bitmap = CreateDIBSection(memory, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ previous = memory && bitmap ? SelectObject(memory, bitmap) : nullptr;
    if (!previous || !bits) {
        Logger::error("Cannot allocate map detector surface.");
    } else {
        const auto* pixels = static_cast<const DWORD*>(bits);
        int consecutive = 0;
        bool open = false;
        while (!QThread::currentThread()->isInterruptionRequested()) {
            const auto next = std::chrono::steady_clock::now() + std::chrono::milliseconds(kIntervalMs);
            HDC screen = GetDC(nullptr);
            bool white = screen && BitBlt(memory, 0, 0, side, side, screen,
                x - radius, y - radius, SRCCOPY) && GdiFlush();
            if (screen) ReleaseDC(nullptr, screen);
            for (int dy = -radius; white && dy <= radius; ++dy) {
                for (int dx = -radius; dx <= radius; ++dx) {
                    if (dx * dx + dy * dy > radius * radius) continue;
                    if ((pixels[(dy + radius) * side + dx + radius] & 0xffffff) != 0xffffff) {
                        white = false;
                        break;
                    }
                }
            }
            consecutive = white == open ? 0 : consecutive + 1;
            if (consecutive == THRESHOLD) {
                open = white;
                consecutive = 0;
                m_confirmedOpen.store(open, std::memory_order_relaxed);
            }
            std::this_thread::sleep_until(next);
        }
    }
    if (previous) SelectObject(memory, previous);
    if (bitmap) DeleteObject(bitmap);
    if (memory) DeleteDC(memory);
}
