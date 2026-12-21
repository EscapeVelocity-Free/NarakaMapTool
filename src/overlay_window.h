#ifndef OVERLAY_WINDOW_H
#define OVERLAY_WINDOW_H

#include <windows.h>
#include <gdiplus.h>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <set>
#include <optional>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <QTimer>
#include "map_transform.h"
#include "map_tile_background.h"

// 定义地图在屏幕上的物理位置常量
const int MAP_UI_X = 1413;
const int MAP_UI_Y = 149;
const int MAP_UI_SIZE = 1093;

class OverlayWindow {
public:
    OverlayWindow();
    ~OverlayWindow();

    void init(HINSTANCE hInst);
    void updateSelection(const std::string& mapId, const std::string& mapName, int layer,
        const std::vector<std::string>& keys);
    void handleAltAction();
    void handleMouseWheel(int wheelDelta, int screenX, int screenY, bool injected);
    void toggleRouteVisible();
    void resetRoute();
    void setNearestPointAsRouteStart();
    void toggleNearestPointExcluded();
    void setVisible(bool visible); // 控制窗口显示隐藏
    bool isVisible();              // 获取当前状态
    void setShowBackground(bool show);
    void setBackgroundOpacity(int opacityPercent);
    void setMapZoomEnabled(bool enabled);
    void setAlwaysVisible(bool enabled);
    void setShowBorder(bool show);
private:
    struct Point;

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    void paint();
    void loadData();
    void requestBackground();
    Gdiplus::Image* GetIcon(const std::string& type);
    Gdiplus::Image* GetZoneImage(const std::string& zoneId);
    void clearZoneImageCache();
    void advanceNavigation();
    void cancelNavigation();
    void rebuildRoute();
    void pollRouteResult();
    void pollTileResults();
    void restoreZoomQuality();
    void drawRoute(Gdiplus::Graphics& g);
    void drawRouteMarkerState(Gdiplus::Graphics& g, const Point& pt, int localX, int localY);
    MapScreenPoint pointToScreen(const Point& point) const;
    int findNearestPointToCursor(double maxDistance) const;
    bool ensureRenderSurface();
    bool renderBackgroundFrame();
    void releaseRenderSurface();
    void updateVisibility();
    void invalidate(bool contentDirty = true);

    enum class NavigationStep { Idle, Zoom, Target, Confirm, EscapeDown, EscapeUp };
    QTimer m_navigationTimer;
    NavigationStep m_navigationStep = NavigationStep::Idle;
    HWND m_navigationWindow = nullptr;
    POINT m_navigationTarget{};
    int m_navigationWheels = 0;

    HWND m_hwnd;
    ULONG_PTR m_gdiToken;

    std::string m_currentMapId;
    int m_currentLayer = 0;
    std::vector<std::string> m_activeKeys;

    struct Point {
        std::string id;
        std::string type;
        double mapX; // 2048 地图坐标系中的屏幕方向 X
        double mapY; // 2048 地图坐标系中的屏幕方向 Y
        double radiusMap = 0.0; // 范围圆半径（地图坐标），0 表示不绘制
        Gdiplus::Image* icon = nullptr; // 图标缓存指针（loadData 时解析一次，绘制循环直接使用）
    };
    struct Zone {
        std::string id;      // 稳定ID（区域图片名）
        std::string type;    // "highResourceZone"
        double mapX;         // 区域中心地图坐标 X
        double mapY;         // 区域中心地图坐标 Y
        double halfWMap;     // 区域半宽（地图坐标）
        double halfHMap;     // 区域半高（地图坐标）
    };
    std::vector<Point> m_points;
    std::vector<Zone> m_zones;
    std::vector<size_t> m_routeOrder;
    std::set<std::string> m_excludedPointIds;
    std::string m_routeStartId;
    std::map<std::string, std::unique_ptr<Gdiplus::Image>> m_iconCache;
    std::map<std::string, std::unique_ptr<Gdiplus::Image>> m_zoneImageCache;
    std::map<std::string, std::unique_ptr<Gdiplus::Bitmap>> m_scaledZones;

    int m_winX;
    int m_winY;
    int m_winSize;
    HDC m_renderDC = nullptr;
    HBITMAP m_renderBitmap = nullptr;
    HGDIOBJ m_renderPreviousBitmap = nullptr;
    void* m_renderBits = nullptr;
    HDC m_backgroundDC = nullptr;
    HBITMAP m_backgroundBitmap = nullptr;
    HGDIOBJ m_backgroundPreviousBitmap = nullptr;
    void* m_backgroundBits = nullptr;
    HDC m_overlayDC = nullptr;
    HBITMAP m_overlayBitmap = nullptr;
    HGDIOBJ m_overlayPreviousBitmap = nullptr;
    void* m_overlayBits = nullptr;
    MapTransform m_mapTransform;
    MapTileBackground m_tileBackground;
    bool m_showBackground = false; // 默认不显示
    int m_backgroundOpacity = 100;
    bool m_backgroundFrameDirty = true;
    bool m_overlayFrameDirty = true;
    bool m_mapZoomEnabled = false; // 默认不允许手动缩放
    bool m_mapDetectedVisible = false; // 默认等待游戏地图检测结果
    bool m_alwaysVisible = false; // 默认跟随游戏地图显示状态
    bool m_showBorder = true; // 默认显示红色边框，保持原有行为
    bool m_showRoute = false;
    int m_wheelRemainder = 0;
    bool m_framePending = false;
    // 缩放流畅度优化：滚动期间用低质量插值，静止一段时间后切回高质量重绘
    bool m_lowQualityZoom = false;
    ULONGLONG m_lastWheelTick = 0;
    // 合成节流：内容未变化时（如系统重绘）跳过整帧合成，直接复用 renderDC 提交
    bool m_renderCompositeDirty = true;

    // ---- 路线后台工作线程 ----
    // 常驻线程 + 单槽任务队列：避免每次重建路线时创建/销毁线程，
    // 也避免 std::async future 析构时阻塞等待旧任务（UI 卡顿）。
    struct RouteTask {
        uint64_t revision = 0;
        std::vector<std::pair<double, double>> coords;
        std::vector<std::string> pointIds;
        std::set<std::string> excluded;
        std::string startId;
    };
    void routeWorkerMain();
    std::atomic<uint64_t> m_routeRevision{0};
    std::mutex m_routeMutex;
    std::condition_variable m_routeCv;
    std::optional<RouteTask> m_routePending; // 单槽任务：新任务直接覆盖旧任务（可取消）
    std::vector<std::pair<uint64_t, std::vector<size_t>>> m_routeResults;
    std::thread m_routeThread;
    bool m_routeStop = false;
};

#endif
