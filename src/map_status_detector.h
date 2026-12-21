#ifndef MAP_STATUS_DETECTOR_H
#define MAP_STATUS_DETECTOR_H

#include <QObject>
#include <QTimer>
#include <QThread>
#include <atomic>
#include <windows.h>

class MapStatusDetector : public QObject {
    Q_OBJECT
public:
    explicit MapStatusDetector(QObject* parent = nullptr);
    ~MapStatusDetector() override;
    void setShortcutHandlingSuspended(bool suspended);

signals:
    void mapVisibilityChanged(bool visible); // 地图打开/关闭信号
    void altTriggered();                     // Alt 键触发信号
    void routeToggleTriggered();             // ScrollLock: show/hide marker route
    void routeStartTriggered();              // Pause: use nearest marker as route start
    void routeExcludeTriggered();            // Insert: exclude/restore nearest marker
    void routeResetTriggered();              // Home: reset route state

private slots:
    void processTick(); // 定时器触发的检测函数

private:
    void sampleMap(int x, int y);
    bool isKeyPressedOnce(int vk, bool& wasPressed);
    void clearRouteKeyStates();

    QTimer* m_timer;
    QThread* m_sampler;
    std::atomic<bool> m_confirmedOpen{false};
    bool m_isMapOpen = false;
    bool m_altWasPressed = false;
    bool m_routeToggleWasPressed = false;
    bool m_routeStartWasPressed = false;
    bool m_routeExcludeWasPressed = false;
    bool m_routeResetWasPressed = false;
    bool m_shortcutHandlingSuspended = false;

    static constexpr int THRESHOLD = 3;
    static constexpr int kIntervalMs = 30;
};

#endif
