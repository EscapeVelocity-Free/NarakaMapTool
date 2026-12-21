#pragma once

#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QKeySequence>
#include <QPushButton>
#include <QWidget>

#include <map>
#include <string>
#include <vector>

#include "resource_catalog.h"

class QLabel;
class QGridLayout;
class QEvent;
class QKeySequenceEdit;
class QSlider;

class ControlPanel : public QWidget {
    Q_OBJECT
public:
    explicit ControlPanel(QWidget* parent = nullptr);
    void setQuickPanelEnabled(bool enabled);
    void setQuickPanelHotkey(const QKeySequence& hotkey);
    void setQuickPanelHotkeyStatus(const QString& message, bool isError);

signals:
    // 切换地图信号，参数为 (mapId, mapName)
    void mapChanged(const std::string& mapId, const std::string& mapName);
    // 切换大风歌楼层信号，0 为地表层，1 为地下层
    void layerChanged(int layer);
    // 资源勾选信号
    void selectionChanged(const std::vector<std::string>& selectedKeys);
    void toggleBackground(bool show);
    void backgroundOpacityChanged(int opacityPercent);
    void toggleMapZoom(bool enabled);
    void toggleAlwaysVisible(bool enabled);
    void toggleBorder(bool enabled);
    void quickPanelEnabledChanged(bool enabled);
    void quickPanelHotkeyChanged(const QKeySequence& hotkey);
    void quickPanelHotkeyCaptureChanged(bool active);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct ResourceItem;
    struct ResourceGroup;
    struct ResourceBinding {
        std::string key;
    };
    struct ResourceSectionView {
        QFrame* card;
        QGridLayout* layout;
        std::vector<QPushButton*> buttons;
    };

    static std::vector<ResourceGroup> buildResourceGroups();
    void setupWindow();
    void setupStyle();
    QFrame* createHeaderCard();
    QFrame* createControlSidebar();
    QWidget* createResourcePanel();
    QFrame* createResourceSection(const ResourceGroup& group);
    QPushButton* createResourceChip(const ResourceItem& item, QWidget* parent);
    QPushButton* createCommandButton(const QString& text, const QString& objectName);
    void connectActions(QPushButton* selectAllButton, QPushButton* clearAllButton,
        QCheckBox* showBackgroundBox, QSlider* backgroundOpacitySlider, QLabel* opacityValueLabel,
        QCheckBox* allowMapZoomBox, QCheckBox* alwaysVisibleBox, QCheckBox* showBorderBox,
        QCheckBox* quickPanelEnabledBox, QKeySequenceEdit* quickPanelHotkeyEdit);
    bool isStormchantMapSelected() const;
    bool isResourceAvailable(const ResourceBinding& binding) const;
    int currentLayer() const;
    void refreshResourceVisibility();
    void updateLayerSelectorVisibility();
    void setAllResourcesChecked(bool checked);
    void notifySelectionChanged();

    std::map<QAbstractButton*, ResourceBinding> m_resourceButtons;
    std::vector<ResourceSectionView> m_resourceSections;
    ResourceCatalog m_resourceCatalog;
    QComboBox* m_mapCombo = nullptr;
    QFrame* m_banner = nullptr;
    QWidget* m_layerField = nullptr;
    QLabel* m_layerLabel = nullptr;
    QComboBox* m_layerCombo = nullptr;
    QLabel* m_selectionSummaryLabel = nullptr;
    QGridLayout* m_resourceGrid = nullptr;
    QCheckBox* m_showBackgroundBox = nullptr;
    QSlider* m_backgroundOpacitySlider = nullptr;
    QLabel* m_opacityValueLabel = nullptr;
    QCheckBox* m_allowMapZoomBox = nullptr;
    QCheckBox* m_alwaysVisibleBox = nullptr;
    QCheckBox* m_showBorderBox = nullptr;
    QCheckBox* m_quickPanelEnabledBox = nullptr;
    QKeySequenceEdit* m_quickPanelHotkeyEdit = nullptr;
    QLabel* m_quickPanelHotkeyHint = nullptr;
    QPushButton* m_selectAllButton = nullptr;
    QPushButton* m_clearAllButton = nullptr;
};
