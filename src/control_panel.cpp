#include "control_panel.h"

#include <QAbstractButton>
#include <QCheckBox>
#include <QColor>
#include <QDir>
#include <QEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QRect>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSize>
#include <QSizePolicy>
#include <QSlider>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <windows.h>
#include <gdiplus.h>

#include <sstream>
#include <set>
#include <utility>

#include "config_manager.h"
#include "logger.h"

#pragma execution_character_set("utf-8")

// Use the overlay's existing key-to-icon mapping for the panel as well.
std::string GetMappingFileName(std::string type);

struct ControlPanel::ResourceItem {
    const char* name;
    const char* key;
};

struct ControlPanel::ResourceGroup {
    const char* title;
    const char* subtitle;
    std::vector<ResourceItem> items;
};

namespace {
QString resourceFile(const QString& name) {
    return QDir(QString::fromStdString(ConfigManager::resourcePath)).filePath(name);
}

// The static Qt build has no JPEG reader. Use the GDI+ session started by the overlay.
QPixmap bannerArt() {
    const auto path = resourceFile("bg2.jpg").toStdWString();
    Gdiplus::Bitmap image(path.c_str());
    if (image.GetLastStatus() != Gdiplus::Ok) {
        return {};
    }
    QImage art(image.GetWidth(), image.GetHeight(), QImage::Format_RGB32);
    if (art.isNull()) return {};
    const Gdiplus::Rect bounds(0, 0, art.width(), art.height());
    Gdiplus::BitmapData data{};
    data.Scan0 = art.bits();
    data.Stride = static_cast<INT>(art.bytesPerLine());
    if (image.LockBits(&bounds, Gdiplus::ImageLockModeRead | Gdiplus::ImageLockModeUserInputBuf,
                       PixelFormat32bppRGB, &data) != Gdiplus::Ok) {
        return {};
    }
    image.UnlockBits(&data);
    return QPixmap::fromImage(art);
}

// The illustration stays on the right, with an opaque area behind the text.
class PanelBanner final : public QFrame {
public:
    explicit PanelBanner(QWidget* parent)
        : QFrame(parent), m_art(bannerArt()) {
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        setFixedHeight(112);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        QPainterPath clip;
        clip.addRoundedRect(rect(), 12, 12);
        p.setClipPath(clip);
        const QColor ink("#24212a");
        p.fillRect(rect(), ink);
        if (!m_art.isNull()) {
            const int artWidth = qBound(1, width() - 420, 720);
            const int artHeight = artWidth * m_art.height() / m_art.width();
            const int start = width() - artWidth;
            p.drawPixmap(start, height() / 2 - artHeight * 21 / 100, artWidth, artHeight, m_art);
            QLinearGradient wash(start, 0, width(), 0);
            wash.setColorAt(0, ink);
            wash.setColorAt(.23, QColor(36, 33, 42, 145));
            wash.setColorAt(.48, Qt::transparent);
            wash.setColorAt(1, QColor(58, 23, 32, 42));
            p.fillRect(start, 0, artWidth, height(), wash);
        }

        // Fine compass lines and a red north needle.
        p.translate(62, height() / 2.0);
        p.setPen(QPen(QColor("#cfaf81"), 1.2));
        p.drawEllipse(QPointF(), 28, 28);
        for (int i = 0; i < 24; ++i) {
            p.drawLine(QPointF(0, -32), QPointF(0, i % 6 ? -30 : -24));
            p.rotate(15);
        }
        p.rotate(34);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#ff6557"));
        p.drawPolygon(QPolygonF{{0,-35},{9,0},{0,-4},{-9,0}});
        p.setBrush(QColor("#fff1d3"));
        p.drawPolygon(QPolygonF{{0,35},{9,0},{0,4},{-9,0}});
    }

private:
    QPixmap m_art;
};

class PanelSwitch final : public QCheckBox {
public:
    explicit PanelSwitch(QWidget* parent) : QCheckBox(parent) {
        setFixedSize(40, 24);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    bool hitButton(const QPoint& pos) const override { return rect().contains(pos); }

    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QColor rail(isChecked() ? "#b43436" : "#aeb4bd");
        p.setPen(Qt::NoPen);
        p.setBrush(underMouse() ? rail.darker(112) : rail);
        p.drawRoundedRect(QRectF(2, 2, 36, 20), 10, 10);
        p.setBrush(Qt::white);
        p.drawEllipse(QPointF(isChecked() ? 28 : 12, 12), 7, 7);
        if (hasFocus()) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QColor("#99282c"));
            p.drawRoundedRect(QRectF(.5, .5, 39, 23), 12, 12);
        }
    }
};

class PanelSelector final : public QComboBox {
public:
    using QComboBox::QComboBox;

protected:
    void paintEvent(QPaintEvent* event) override {
        QComboBox::paintEvent(event);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(width() - 18, height() / 2);
        p.setPen(QPen(QColor("#625d60"), 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolyline(QPolygonF{{-4,-2}, {0,2}, {4,-2}});
    }
};

class ResourceButton final : public QPushButton {
public:
    using QPushButton::QPushButton;

    QSize sizeHint() const override {
        return {fontMetrics().horizontalAdvance(text()) + 58, 55};
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
        const bool on = isChecked();
        const bool hover = underMouse();
        const QColor outline(on ? "#cf5450" : hover ? "#bd9890" : "#e2dfdb");
        p.setPen(QPen(hasFocus() ? QColor("#922326") : outline, hasFocus() ? 2 : 1));
        p.setBrush(QColor(isDown() ? "#f3dbd5" : on ? (hover ? "#ffe4df" : "#fff0ed")
                                                    : (hover ? "#f5f0eb" : "#fbfaf8")));
        p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 7, 7);
        icon().paint(&p, 10, (height() - 26) / 2, 26, 26);
        p.setPen(on ? "#992729" : "#332f34");
        p.drawText(rect().adjusted(41, 0, -14, 0), Qt::AlignVCenter | Qt::AlignLeft, text());
        if (on) {
            p.translate(width() - 12, 12);
            p.setPen(QPen(QColor("#b43436"), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(QPolygonF{{-4,0}, {-1,3}, {4,-3}});
        }
    }
};

class ResourceSectionFrame final : public QFrame {
public:
    using QFrame::QFrame;

    void setButtons(QGridLayout* grid, std::vector<QPushButton*> buttons) {
        if (m_grid == grid && m_buttons == buttons) return;
        m_grid = grid;
        m_columns = 0;
        m_buttons = std::move(buttons);
        arrangeButtons();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QFrame::resizeEvent(event);
        if (event->oldSize().width() != width() && m_grid) {
            arrangeButtons();
        }
    }

private:
    // Size columns to the longest visible name so every row lines up.
    void arrangeButtons() {
        const auto margins = layout()->contentsMargins();
        const int available = contentsRect().width() - margins.left() - margins.right();
        int cellWidth = (m_buttons.size() == 2 || m_buttons.size() == 3) ? 104 : 132;
        for (const auto* button : m_buttons) {
            cellWidth = qMax(cellWidth, button->sizeHint().width());
        }
        const int gap = m_grid->horizontalSpacing();
        const int columns = qMax(1, (available + gap) / (cellWidth + gap));
        if (columns == m_columns) return;
        m_columns = columns;
        while (auto* item = m_grid->takeAt(0)) {
            delete item;
        }
        for (int i = 0; i < qMax(columns, m_grid->columnCount()); ++i) {
            m_grid->setColumnStretch(i, i < columns ? 1 : 0);
        }
        for (int i = 0; i < static_cast<int>(m_buttons.size()); ++i) {
            m_grid->addWidget(m_buttons[i], i / columns, i % columns);
        }
        layout()->invalidate();
        updateGeometry();
    }

    QGridLayout* m_grid = nullptr;
    int m_columns = 0;
    std::vector<QPushButton*> m_buttons;
};

const std::set<std::string>& DefaultResourceKeys() {
    static const std::set<std::string> keys = {
        "firefly", "wishingWell", "miniShrine", "goldenToad", "flyingTarget", "fireflyCage", "dongPoPork"
    };
    return keys;
}

std::string JoinResourceKeys(const std::vector<std::string>& keys) {
    std::ostringstream stream;
    for (size_t index = 0; index < keys.size(); ++index) {
        if (index > 0) {
            stream << ',';
        }
        stream << keys[index];
    }
    return stream.str();
}

}

ControlPanel::ControlPanel(QWidget* parent)
    : QWidget(parent),
      m_resourceCatalog(ResourceCatalog::shared()) {
    setupWindow();
    setupStyle();

    auto* rootLayout = new QVBoxLayout(this);
    rootLayout->setContentsMargins(18, 16, 18, 16);
    rootLayout->setSpacing(16);
    m_banner = createHeaderCard();
    rootLayout->addWidget(m_banner);

    auto* bodyLayout = new QHBoxLayout();
    bodyLayout->setContentsMargins(0, 0, 0, 0);
    bodyLayout->setSpacing(18);
    auto* settings = new QScrollArea(this);
    settings->setObjectName("settingsScroll");
    settings->setFixedWidth(246);
    settings->setFrameShape(QFrame::NoFrame);
    settings->setWidgetResizable(true);
    settings->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* sidebar = createControlSidebar();
    settings->setWidget(sidebar);
    sidebar->setAutoFillBackground(false);
    bodyLayout->addWidget(settings);
    bodyLayout->addWidget(createResourcePanel(), 1);
    rootLayout->addLayout(bodyLayout, 1);

    connectActions(m_selectAllButton, m_clearAllButton, m_showBackgroundBox,
        m_backgroundOpacitySlider, m_opacityValueLabel, m_allowMapZoomBox, m_alwaysVisibleBox,
        m_showBorderBox, m_quickPanelEnabledBox, m_quickPanelHotkeyEdit);
    updateLayerSelectorVisibility();
    refreshResourceVisibility();
    QTimer::singleShot(0, this, &ControlPanel::notifySelectionChanged);
    Logger::info("Control panel initialized: resource_controls={} sections={} catalog_loaded={} default_map_id={}",
        m_resourceButtons.size(), m_resourceSections.size(), m_resourceCatalog.isLoaded(),
        m_mapCombo->currentData().toString().toStdString());
}

void ControlPanel::setQuickPanelEnabled(bool enabled) {
    if (m_quickPanelEnabledBox) {
        const QSignalBlocker blocker(m_quickPanelEnabledBox);
        m_quickPanelEnabledBox->setChecked(enabled);
    }
    if (m_quickPanelHotkeyEdit) {
        m_quickPanelHotkeyEdit->setEnabled(enabled);
    }
}

void ControlPanel::setQuickPanelHotkey(const QKeySequence& hotkey) {
    if (!m_quickPanelHotkeyEdit) {
        return;
    }
    const QSignalBlocker blocker(m_quickPanelHotkeyEdit);
    m_quickPanelHotkeyEdit->setKeySequence(hotkey);
}

void ControlPanel::setQuickPanelHotkeyStatus(const QString& message, bool isError) {
    if (!m_quickPanelHotkeyHint) {
        return;
    }

    m_quickPanelHotkeyHint->setText(message);
    m_quickPanelHotkeyHint->setProperty("error", isError);
    m_quickPanelHotkeyHint->style()->unpolish(m_quickPanelHotkeyHint);
    m_quickPanelHotkeyHint->style()->polish(m_quickPanelHotkeyHint);
}

bool ControlPanel::eventFilter(QObject* watched, QEvent* event) {
    auto* watchedWidget = qobject_cast<QWidget*>(watched);
    const bool isHotkeyEditor = watched == m_quickPanelHotkeyEdit ||
        (m_quickPanelHotkeyEdit && watchedWidget && m_quickPanelHotkeyEdit->isAncestorOf(watchedWidget));
    if (isHotkeyEditor) {
        if (event->type() == QEvent::FocusIn) {
            setQuickPanelHotkeyStatus(QString::fromUtf8("请按下新的快捷键组合"), false);
            emit quickPanelHotkeyCaptureChanged(true);
        }
        else if (event->type() == QEvent::FocusOut) {
            emit quickPanelHotkeyCaptureChanged(false);
        }
    }
    return QWidget::eventFilter(watched, event);
}

std::vector<ControlPanel::ResourceGroup> ControlPanel::buildResourceGroups() {
    return {
        {
            "常用消耗 · 采集",
            "高频路线点，适合日常跑图",
            {
                {"萤火虫", "firefly"}, {"许愿井", "wishingWell"}, {"迷你土地", "miniShrine"},
                {"金蟾", "goldenToad"}, {"迎春靶", "flyingTarget"}, {"萤火笼", "fireflyCage"},
                {"沙梨圣果", "pear"}, {"刺梨", "pricklyPear"}, {"沙叻", "salak"},
                {"蒲公英", "dandelion"}, {"锦鲤", "koi"}, {"东坡肉", "dongPoPork"}
            }
        },
        {
            "任务 · 挑战",
            "任务卷轴、目标与地脉仪",
            {
                {"连续寻宝任务", "questSerialCache"}, {"寻宝任务", "questCache"}, {"祈福任务", "questShrine"},
                {"礼敬任务", "questBell"}, {"追击任务", "bounty"}, {"叫阵任务", "reverseBounty"}, {"地脉仪", "strongPoint"}
            }
        },
        {
            "重要设施",
            "货郎、返魂台、宝窟与功能设施",
            {
                {"货郎", "riftDealer"}, {"返魂台", "soulAltar"}, {"武器架", "weaponRack"},
                {"宝窟", "treasureCave"}, {"封魔结界", "forbiddenSeal"}, {"回阳境", "gateOfYang"},
                {"食人芋", "carnivorousYam"}, {"雪莲", "snowLotus"}, {"汤泉眼", "springSource"},
                {"贺兰艺", "helanArt"}, {"高资源区", "highResourceZone"}
            }
        },
        {
            "其他",
            "地图上的补充资源点",
            {
                {"金堆", "gold"}, {"绿堆", "green"}, {"漂浮堆", "floatingPile"},
                {"侦察钟", "bell"}, {"攻城弩", "ballista"}, {"滴滴打车", "soaringArm"},
                {"捕兽夹", "bearTrap"}, {"野生动物", "wildlife"}, {"篝火", "bonfire"},
                {"愈柳", "healingTree"}, {"老鼠", "rat"}, {"土地庙", "earthShrine"},
                {"铁海胆", "ironUrchin"}, {"铁背龟", "ironbackTurtle"}, {"灵蚌", "spiritClam"},
                {"雷池铜钱", "treasureCoin"}, {"神仙鱼", "angelfish"}, {"青雀鱼", "azureFinchFish"},
                {"碧波珊瑚", "azureWaveCoralline"}, {"金焰珊瑚", "goldenFlameCoralline"},
                {"巨蜥", "grandLizard"}, {"刺尾鱼", "stingtailFish"}, {"紫霄珊瑚", "violetCoralline"}
            }
        },
        {
            "摸金",
            "裂隙宝箱、任务据点与收藏容器",
            {
                {"神火秘匣·史诗", "riftChestEpic"},
                {"神火秘匣·史诗（必中）", "riftChestEpicGuaranteed"},
                {"神火秘匣·传说", "riftChestLegendary"},
                {"神火秘匣·史诗（沙）", "riftChestEpicSand"},
                {"神火秘匣·史诗（雪）", "riftChestEpicSnow"},
                {"神火秘匣·史诗（雷）", "riftChestEpicThunder"},
                {"神火秘匣·传说（雷）", "riftChestLegendaryThunder"},
                {"暗门", "riftSecret"},
                {"矿车", "riftMinecart"},
                {"守卫", "riftQuestGuard"},
                {"水井", "riftWaterWell"},
                {"闸门", "riftGateOfYang"},
                {"土堆", "riftShovel"},
                {"藤鬼据点", "riftStronghold"},
                {"藤鬼据点（小首领）", "riftStrongholdMiniBoss"},
                {"藤鬼据点（首领）", "riftStrongholdBoss"},
                {"骰子", "riftDice"},
                {"轿子", "riftSedanChair"},
                {"金色遗珍", "riftGoldRelic"},
                {"武器匣", "riftWeaponBox"},
                {"气流带", "riftAirCurrent"},
                {"小杂货箱", "riftSmallHamper"},
                {"大杂货箱", "riftBigHamper"},
                {"存钱罐", "riftPiggyBank"},
                {"显宝碑", "riftSteleDecipher"},
                {"洞窟钥匙", "riftCaveKey"},
                {"黑焰兵", "riftBlackFlameSoldier"},
                {"大药柜", "riftLargeMedicineCabinet"},
                {"信件", "riftLetter"},
                {"小铭文匣", "riftSmallMakeupBox"},
                {"大藏品箱", "riftBigCollectionContainer"},
                {"大藏品柜", "riftLargeCollectionCabinet"},
                {"大杂物柜", "riftBigUtilityCabinet"},
                {"大杂货铺", "riftLargeGroceryStore"},
                {"大藏品铺", "riftLargeCollectionShop"},
                {"断章", "riftSeveredStatutes"},
                {"安魂钟", "riftSoulCalmingBell"},
                {"裂隙出口", "riftSecretExitPortal"}
            }
        }
    };
}

void ControlPanel::setupWindow() {
    setWindowTitle(QString::fromUtf8("永劫无间资源地图控制中心"));
    const QSize available = screen()->availableGeometry().size() - QSize(32, 56);
    setMinimumSize(QSize(1000, 640).boundedTo(available));
    resize(QSize(1280, 820).boundedTo(available));
}

void ControlPanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const bool compact = height() < 750;
    const int bannerHeight = compact ? 84 : 112;
    if (!m_banner || m_banner->height() == bannerHeight) return;
    m_banner->setFixedHeight(bannerHeight);
    for (const auto& section : m_resourceSections) {
        section.layout->setVerticalSpacing(compact ? 6 : 8);
        for (auto* button : section.buttons) {
            button->setFixedHeight(compact ? 42 : 55);
        }
    }
}

void ControlPanel::setupStyle() {
    setObjectName("controlPanel");
    setStyleSheet(R"(
        QWidget {
            color: #2c292e;
            font-family: "Microsoft YaHei UI", "Microsoft YaHei", sans-serif;
            font-size: 14px;
        }
        QWidget#controlPanel { background: #f3f1ee; }
        QScrollArea, QScrollArea > QWidget, QWidget#contentCanvas, QLabel {
            background: transparent;
            border: none;
        }
        QFrame#controlSidebar, QFrame#sectionCard {
            background: #ffffff;
            border: 1px solid #e3dfda;
            border-radius: 10px;
        }
        QLabel#heroKicker {
            color: #e4c49b;
            font: bold 11px "Segoe UI";
            letter-spacing: 3px;
        }
        QLabel#appTitle {
            color: #fffaf3;
            font-size: 26px;
            font-weight: bold;
            letter-spacing: 2px;
        }
        QLabel#appSubtitle { color: #d7d3d6; font-size: 13px; }
        QLabel#sidebarTitle, QLabel#sectionTitle { font-size: 16px; font-weight: bold; }
        QLabel#resourcePanelTitle { font-size: 20px; font-weight: bold; }
        QLabel#sectionDescription, QLabel#quickPanelHotkeyHint, QLabel#sourceLink {
            color: #766f71;
            font-size: 12px;
        }
        QLabel#quickPanelHotkeyHint[error="true"] { color: #af252c; }
        QLabel#selectionSummary {
            font-size: 13px;
            color: #8e3336;
            font-weight: bold;
        }
        QFrame#sectionAccent {
            min-width: 4px;
            max-width: 4px;
            min-height: 16px;
            max-height: 16px;
            background: #b43436;
            border-radius: 2px;
        }
        QFrame#sidebarDivider {
            background: #ece8e4;
            border: none;
            min-height: 1px;
            max-height: 1px;
        }
        QLabel#fieldLabel, QLabel#opacityLabel, QLabel#opacityValueLabel {
            font-size: 13px;
            color: #645d61;
        }
        QLabel#opacityValueLabel:enabled { color: #a62f33; font-weight: bold; }
        QLabel#opacityValueLabel:disabled { color: #827d81; }
        QSlider { min-height: 18px; background: transparent; }
        QSlider::groove:horizontal { height: 4px; border-radius: 2px; background: #e8e3df; }
        QSlider::sub-page:horizontal { border-radius: 2px; background: #b43436; }
        QSlider::handle:horizontal {
            width: 14px;
            margin: -5px 0;
            border-radius: 7px;
            background: #b43436;
        }
        QSlider::handle:horizontal:focus { background: #782229; }
        QSlider::sub-page:horizontal:disabled { background: #e4e1de; }
        QSlider::handle:horizontal:disabled { background: #bcb8b8; }
        QComboBox, QKeySequenceEdit QLineEdit {
            min-height: 36px;
            padding: 1px 10px;
            border: 1px solid #d9d4d0;
            border-radius: 6px;
            background: #fcfbfa;
            color: #302c32;
            selection-background-color: #ad3536;
            selection-color: white;
        }
        QComboBox { padding-right: 27px; font-weight: bold; }
        QComboBox:hover, QKeySequenceEdit QLineEdit:hover { border-color: #af9284; }
        QComboBox:focus, QKeySequenceEdit QLineEdit:focus { border-color: #b43436; }
        QComboBox::drop-down { border: none; width: 25px; }
        QComboBox::down-arrow { image: none; width: 0; height: 0; }
        QComboBox QAbstractItemView {
            background: white;
            border: 1px solid #d9d4d0;
            outline: none;
            selection-background-color: #f8e7e2;
            selection-color: #97282e;
        }
        QComboBox QAbstractItemView::item { min-height: 32px; }
        QKeySequenceEdit QLineEdit:disabled { background: #f4f2f0; color: #807b7d; }
        QPushButton#primaryButton, QPushButton#secondaryButton {
            min-height: 34px;
            padding: 0 12px;
            border-radius: 6px;
            font-weight: bold;
            font-size: 13px;
        }
        QPushButton#primaryButton { color: white; background: #b43436; border: 1px solid #b43436; }
        QPushButton#primaryButton:hover { background: #9d2b30; }
        QPushButton#primaryButton:pressed { background: #842229; }
        QPushButton#primaryButton:focus { border-color: #58131b; }
        QPushButton#secondaryButton { background: #fff; border: 1px solid #d9d4d0; }
        QPushButton#secondaryButton:hover { color: #97282e; border-color: #b97a76; }
        QPushButton#secondaryButton:pressed { background: #f8e7e2; }
        QPushButton#secondaryButton:focus { border-color: #a0292f; }
        QScrollBar:vertical { width: 8px; background: transparent; }
        QScrollBar::handle:vertical { min-height: 42px; border-radius: 4px; background: #cac4bf; }
        QScrollBar::handle:vertical:hover { background: #a09a98; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
    )");
}

QFrame* ControlPanel::createHeaderCard() {
    auto* card = new PanelBanner(this);
    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(118, 4, 12, 4);
    layout->setSpacing(3);
    layout->setAlignment(Qt::AlignVCenter);

    auto* kicker = new QLabel("NARAKA MAP TOOL", card);
    kicker->setObjectName("heroKicker");
    auto* title = new QLabel(QString::fromUtf8("地图资源辅助"), card);
    title->setObjectName("appTitle");
    auto* subtitle = new QLabel(QString::fromUtf8("选择地图与资源类型，覆盖层会随游戏地图自动显示。"), card);
    subtitle->setObjectName("appSubtitle");
    layout->addWidget(kicker);
    layout->addWidget(title);
    layout->addWidget(subtitle);
    return card;
}

QFrame* ControlPanel::createControlSidebar() {
    auto* sidebar = new QFrame(this);
    sidebar->setObjectName("controlSidebar");
    auto* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(18, 17, 18, 16);
    layout->setSpacing(9);

    auto* mapLabel = new QLabel(QString::fromUtf8("当前地图"), sidebar);
    mapLabel->setObjectName("sidebarTitle");
    layout->addWidget(mapLabel);

    m_mapCombo = new PanelSelector(sidebar);
    m_mapCombo->setObjectName("mapCombo");
    m_mapCombo->addItem(QString::fromUtf8("聚窟州"), "0");
    m_mapCombo->addItem(QString::fromUtf8("火罗国"), "1");
    m_mapCombo->addItem(QString::fromUtf8("龙隐洞天"), "2");
    m_mapCombo->addItem(QString::fromUtf8("风起火罗"), "3");
    m_mapCombo->addItem(QString::fromUtf8("满江红"), "4");
    m_mapCombo->addItem(QString::fromUtf8("满江红-征神"), "7");
    m_mapCombo->addItem(QString::fromUtf8("宛渠"), "5");
    m_mapCombo->addItem(QString::fromUtf8("大风歌"), "6");
    m_mapCombo->setCurrentIndex(2);
    layout->addWidget(m_mapCombo);

    m_layerField = new QWidget(sidebar);
    m_layerField->setObjectName("settingGroup");
    auto* layerField = new QVBoxLayout(m_layerField);
    layerField->setSpacing(5);
    layerField->setContentsMargins(0, 0, 0, 0);
    m_layerLabel = new QLabel(QString::fromUtf8("地图楼层"), m_layerField);
    m_layerLabel->setObjectName("fieldLabel");
    layerField->addWidget(m_layerLabel);
    m_layerCombo = new PanelSelector(m_layerField);
    m_layerCombo->setObjectName("layerCombo");
    m_layerCombo->addItem(QString::fromUtf8("地表层"), 0);
    m_layerCombo->addItem(QString::fromUtf8("地下层"), 1);
    m_layerCombo->setCurrentIndex(0);
    layerField->addWidget(m_layerCombo);
    layout->addWidget(m_layerField);
    layout->addSpacing(5);
    auto* divider = new QFrame(sidebar);
    divider->setObjectName("sidebarDivider");
    layout->addWidget(divider, 0, Qt::AlignTop);

    layout->addSpacing(4);
    auto* displayTitle = new QLabel(QString::fromUtf8("显示设置"), sidebar);
    displayTitle->setObjectName("sidebarTitle");
    layout->addWidget(displayTitle);

    auto addSwitchRow = [sidebar, layout](const QString& text) {
        auto* row = new QWidget(sidebar);
        row->setObjectName("settingRow");
        auto* rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(8);
        auto* label = new QLabel(text, row);
        label->setObjectName("settingLabel");
        auto* toggle = new PanelSwitch(row);
        toggle->setAccessibleName(text);
        toggle->setObjectName("switchCheck");
        toggle->setCursor(Qt::PointingHandCursor);
        rowLayout->addWidget(label);
        rowLayout->addStretch();
        rowLayout->addWidget(toggle);
        layout->addWidget(row);
        return toggle;
    };

    m_showBackgroundBox = addSwitchRow(QString::fromUtf8("背景地图"));
    m_showBackgroundBox->setChecked(false);
    m_showBackgroundBox->setToolTip(QString::fromUtf8("显示或隐藏背景地图"));

    auto* opacityLabelRow = new QHBoxLayout();
    opacityLabelRow->setContentsMargins(0, 2, 0, 0);
    auto* opacityLabel = new QLabel(QString::fromUtf8("透明度"), sidebar);
    opacityLabel->setObjectName("opacityLabel");
    m_opacityValueLabel = new QLabel(QString::fromUtf8("100%"), sidebar);
    m_opacityValueLabel->setObjectName("opacityValueLabel");
    opacityLabelRow->addWidget(opacityLabel);
    opacityLabelRow->addStretch();
    opacityLabelRow->addWidget(m_opacityValueLabel);
    layout->addLayout(opacityLabelRow);

    m_backgroundOpacitySlider = new QSlider(Qt::Horizontal, sidebar);
    m_backgroundOpacitySlider->setObjectName("backgroundOpacitySlider");
    m_backgroundOpacitySlider->setRange(0, 100);
    m_backgroundOpacitySlider->setValue(100);
    m_backgroundOpacitySlider->setCursor(Qt::PointingHandCursor);
    m_backgroundOpacitySlider->setEnabled(false);
    m_backgroundOpacitySlider->setAccessibleName(opacityLabel->text());
    m_opacityValueLabel->setEnabled(false);
    layout->addWidget(m_backgroundOpacitySlider);
    layout->addSpacing(4);

    m_allowMapZoomBox = addSwitchRow(QString::fromUtf8("允许缩放"));
    m_allowMapZoomBox->setChecked(false);
    m_allowMapZoomBox->setToolTip(QString::fromUtf8("开启后可使用鼠标滚轮同步缩放地图"));

    m_alwaysVisibleBox = addSwitchRow(QString::fromUtf8("无条件显示"));
    m_alwaysVisibleBox->setChecked(false);
    m_alwaysVisibleBox->setToolTip(QString::fromUtf8("开启后不受游戏地图展开状态影响，始终显示透明图标地图"));

    m_showBorderBox = addSwitchRow(QString::fromUtf8("显示边框"));
    m_showBorderBox->setChecked(true);
    m_showBorderBox->setToolTip(QString::fromUtf8("显示或隐藏透明地图边缘的红色定位边框"));

    layout->addSpacing(8);
    auto* quickPanelDivider = new QFrame(sidebar);
    quickPanelDivider->setObjectName("sidebarDivider");
    layout->addWidget(quickPanelDivider, 0, Qt::AlignTop);

    layout->addSpacing(4);
    auto* quickPanelTitle = new QLabel(QString::fromUtf8("快捷操作"), sidebar);
    quickPanelTitle->setObjectName("sidebarTitle");
    layout->addWidget(quickPanelTitle);

    m_quickPanelEnabledBox = addSwitchRow(QString::fromUtf8("按住呼出面板"));
    m_quickPanelEnabledBox->setChecked(ConfigManager::quickPanelEnabled);
    m_quickPanelEnabledBox->setToolTip(
        QString::fromUtf8("按住全局快捷键临时置顶控制面板，松开后最小化并返回游戏"));

    auto* quickPanelHotkeyLabel = new QLabel(QString::fromUtf8("快捷键"), sidebar);
    quickPanelHotkeyLabel->setObjectName("fieldLabel");

    QKeySequence configuredHotkey = QKeySequence::fromString(
        QString::fromStdString(ConfigManager::quickPanelHotkey), QKeySequence::PortableText);
    if (configuredHotkey.isEmpty()) {
        configuredHotkey = QKeySequence(QStringLiteral("Ctrl+F1"));
    }

    m_quickPanelHotkeyEdit = new QKeySequenceEdit(configuredHotkey, sidebar);
    m_quickPanelHotkeyEdit->setObjectName("quickPanelHotkeyEdit");
    m_quickPanelHotkeyEdit->setMaximumSequenceLength(1);
    m_quickPanelHotkeyEdit->setEnabled(ConfigManager::quickPanelEnabled);
    m_quickPanelHotkeyEdit->setToolTip(QString::fromUtf8(
        "点击后录入一个新组合；Alt 和路线快捷键不可使用"));
    m_quickPanelHotkeyEdit->installEventFilter(this);
    if (auto* lineEdit = m_quickPanelHotkeyEdit->findChild<QLineEdit*>()) {
        lineEdit->installEventFilter(this);
    }
    auto* shortcutRow = new QHBoxLayout();
    shortcutRow->addWidget(quickPanelHotkeyLabel);
    shortcutRow->addWidget(m_quickPanelHotkeyEdit, 1);
    layout->addLayout(shortcutRow);

    m_quickPanelHotkeyHint = new QLabel(
        QString::fromUtf8("按住 %1 呼出，松开后返回游戏")
            .arg(configuredHotkey.toString(QKeySequence::NativeText)),
        sidebar);
    m_quickPanelHotkeyHint->setObjectName("quickPanelHotkeyHint");
    m_quickPanelHotkeyHint->setWordWrap(true);
    layout->addWidget(m_quickPanelHotkeyHint);

    layout->addStretch(1);
    auto* footerDivider = new QFrame(sidebar);
    footerDivider->setObjectName("sidebarDivider");
    layout->addWidget(footerDivider, 0, Qt::AlignTop);
    auto* sourceLink = new QLabel(
        QString::fromUtf8("<a style=\"color:#675857;text-decoration:none\" href=\"https://github.com/EscapeVelocity-Free/NarakaMapTool\">GitHub 开源 ↗</a>"), sidebar);
    sourceLink->setObjectName("sourceLink");
    sourceLink->setTextInteractionFlags(Qt::TextBrowserInteraction);
    sourceLink->setOpenExternalLinks(true);
    sourceLink->setToolTip(QString::fromUtf8("在浏览器中打开 NarakaMapTool 开源仓库"));
    layout->addWidget(sourceLink);
    return sidebar;
}

QWidget* ControlPanel::createResourcePanel() {
    auto* panel = new QWidget(this);
    panel->setObjectName("resourcePanel");
    auto* panelLayout = new QVBoxLayout(panel);
    panelLayout->setContentsMargins(0, 0, 0, 0);
    panelLayout->setSpacing(10);

    auto* header = new QWidget(panel);
    header->setObjectName("resourceHeader");
    auto* headerLayout = new QHBoxLayout(header);
    headerLayout->setContentsMargins(2, 0, 2, 0);
    headerLayout->setSpacing(10);

    auto* title = new QLabel(QString::fromUtf8("资源筛选"), header);
    title->setObjectName("resourcePanelTitle");
    headerLayout->addWidget(title);
    m_selectionSummaryLabel = new QLabel(QString::fromUtf8("已显示 0 / 0"), header);
    m_selectionSummaryLabel->setObjectName("selectionSummary");
    headerLayout->addWidget(m_selectionSummaryLabel);
    headerLayout->addStretch(1);
    m_selectAllButton = createCommandButton(QString::fromUtf8("全选"), "primaryButton");
    m_clearAllButton = createCommandButton(QString::fromUtf8("清空"), "secondaryButton");
    m_selectAllButton->setMinimumWidth(74);
    m_clearAllButton->setMinimumWidth(74);
    headerLayout->addWidget(m_selectAllButton);
    headerLayout->addWidget(m_clearAllButton);
    panelLayout->addWidget(header);

    auto* scrollArea = new QScrollArea(panel);
    scrollArea->setObjectName("contentScroll");
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    auto* content = new QWidget(scrollArea);
    content->setObjectName("contentCanvas");
    auto* contentLayout = new QGridLayout(content);
    contentLayout->setContentsMargins(0, 0, 0, 0);
    contentLayout->setAlignment(Qt::AlignTop);
    contentLayout->setHorizontalSpacing(14);
    contentLayout->setVerticalSpacing(14);
    m_resourceGrid = contentLayout;

    for (const auto& group : buildResourceGroups()) {
        createResourceSection(group);
    }

    scrollArea->setWidget(content);
    panelLayout->addWidget(scrollArea, 1);
    return panel;
}

QFrame* ControlPanel::createResourceSection(const ResourceGroup& group) {
    auto* card = new ResourceSectionFrame(this);
    card->setObjectName("sectionCard");
    card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    auto* layout = new QVBoxLayout(card);
    layout->setContentsMargins(14, 14, 14, 14);

    auto* header = new QVBoxLayout();
    header->setSpacing(4);
    auto* titleRow = new QHBoxLayout();
    titleRow->setSpacing(9);
    auto* accent = new QFrame(card);
    accent->setObjectName("sectionAccent");
    titleRow->addWidget(accent);
    auto* title = new QLabel(QString::fromUtf8(group.title), card);
    title->setObjectName("sectionTitle");
    titleRow->addWidget(title, 1);
    header->addLayout(titleRow);
    auto* subtitle = new QLabel(QString::fromUtf8(group.subtitle), card);
    subtitle->setObjectName("sectionDescription");
    header->addWidget(subtitle);
    layout->setSpacing(14);
    layout->addLayout(header);

    auto* chips = new QGridLayout();
    chips->setSpacing(8);
    chips->setContentsMargins(0, 0, 0, 0);

    ResourceSectionView section{card, chips, {}};
    section.buttons.reserve(group.items.size());
    for (const auto& item : group.items) {
        auto* button = createResourceChip(item, card);
        section.buttons.push_back(button);
    }

    layout->addLayout(chips);
    layout->addStretch(1);
    m_resourceSections.push_back(std::move(section));
    return card;
}

QPushButton* ControlPanel::createResourceChip(const ResourceItem& item, QWidget* parent) {
    auto* button = new ResourceButton(QString::fromUtf8(item.name), parent);
    const auto file = QString::fromStdString(GetMappingFileName(item.key));
    button->setIcon(QIcon(resourceFile("icons/" + file + ".png")));
    button->setObjectName("resourceChip");
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_resourceButtons[button] = ResourceBinding{item.key};

    button->setChecked(DefaultResourceKeys().count(item.key) != 0);
    connect(button, &QPushButton::toggled, this, &ControlPanel::notifySelectionChanged);
    return button;
}

QPushButton* ControlPanel::createCommandButton(const QString& text, const QString& objectName) {
    auto* button = new QPushButton(text, this);
    button->setCursor(Qt::PointingHandCursor);
    button->setObjectName(objectName);
    return button;
}

void ControlPanel::connectActions(QPushButton* selectAllButton, QPushButton* clearAllButton,
    QCheckBox* showBackgroundBox, QSlider* backgroundOpacitySlider, QLabel* opacityValueLabel,
    QCheckBox* allowMapZoomBox, QCheckBox* alwaysVisibleBox, QCheckBox* showBorderBox,
    QCheckBox* quickPanelEnabledBox, QKeySequenceEdit* quickPanelHotkeyEdit) {
    connect(showBackgroundBox, &QCheckBox::stateChanged, [this](int state) {
        if (m_backgroundOpacitySlider) {
            m_backgroundOpacitySlider->setEnabled(state == Qt::Checked);
            m_opacityValueLabel->setEnabled(state == Qt::Checked);
        }
        Logger::info("Control panel background switch changed: show={}", state == Qt::Checked);
        emit toggleBackground(state == Qt::Checked);
    });

    connect(backgroundOpacitySlider, &QSlider::valueChanged, [this, opacityValueLabel](int value) {
        opacityValueLabel->setText(QString::fromUtf8("%1%").arg(value));
        emit backgroundOpacityChanged(value);
    });

    connect(allowMapZoomBox, &QCheckBox::toggled, [this](bool enabled) {
        Logger::info("Control panel map zoom switch changed: enabled={}", enabled);
        emit toggleMapZoom(enabled);
    });

    connect(alwaysVisibleBox, &QCheckBox::toggled, [this](bool enabled) {
        Logger::info("Control panel always-visible switch changed: enabled={}", enabled);
        emit toggleAlwaysVisible(enabled);
    });

    connect(showBorderBox, &QCheckBox::toggled, [this](bool enabled) {
        Logger::info("Control panel border switch changed: enabled={}", enabled);
        emit toggleBorder(enabled);
    });

    connect(quickPanelEnabledBox, &QCheckBox::toggled,
        [this, quickPanelHotkeyEdit](bool enabled) {
            quickPanelHotkeyEdit->setEnabled(enabled);
            Logger::info("Control panel quick-access switch changed: enabled={}", enabled);
            emit quickPanelEnabledChanged(enabled);
        });

    connect(quickPanelHotkeyEdit, &QKeySequenceEdit::editingFinished,
        [this, quickPanelHotkeyEdit]() {
            const QKeySequence hotkey = quickPanelHotkeyEdit->keySequence();
            Logger::info("Control panel quick-access shortcut edit finished: shortcut={}",
                hotkey.toString(QKeySequence::PortableText).toStdString());
            emit quickPanelHotkeyChanged(hotkey);
            quickPanelHotkeyEdit->clearFocus();
        });

    connect(m_mapCombo, &QComboBox::currentIndexChanged, [this](int) {
        if (m_layerCombo) {
            m_layerCombo->blockSignals(true);
            m_layerCombo->setCurrentIndex(0);
            m_layerCombo->blockSignals(false);
        }
        Logger::info("Control panel map selection changed: id={} name={}",
            m_mapCombo->currentData().toString().toStdString(), m_mapCombo->currentText().toStdString());
        updateLayerSelectorVisibility();
        refreshResourceVisibility();
        notifySelectionChanged();
    });

    connect(m_layerCombo, &QComboBox::currentIndexChanged, [this](int index) {
        if (!isStormchantMapSelected()) {
            return;
        }
        const int layer = m_layerCombo->itemData(index).toInt();
        Logger::info("Control panel layer selection changed: map_id={} layer={} name={}",
            m_mapCombo->currentData().toString().toStdString(), layer,
            m_layerCombo->currentText().toStdString());
        refreshResourceVisibility();
        notifySelectionChanged();
    });

    connect(selectAllButton, &QPushButton::clicked, [this]() {
        Logger::info("Control panel requested selection of all available resource types.");
        setAllResourcesChecked(true);
    });

    connect(clearAllButton, &QPushButton::clicked, [this]() {
        Logger::info("Control panel requested clearing all available resource types.");
        setAllResourcesChecked(false);
    });
}

bool ControlPanel::isStormchantMapSelected() const {
    return m_mapCombo && m_mapCombo->currentData().toString() == "6";
}

bool ControlPanel::isResourceAvailable(const ResourceBinding& binding) const {
    if (!m_mapCombo) {
        return false;
    }
    return m_resourceCatalog.isAvailable(
        m_mapCombo->currentData().toString().toStdString(), binding.key, currentLayer());
}

int ControlPanel::currentLayer() const {
    if (!isStormchantMapSelected() || !m_layerCombo) {
        return 0;
    }
    return m_layerCombo->currentData().toInt();
}

void ControlPanel::refreshResourceVisibility() {
    const std::string mapId = m_mapCombo ? m_mapCombo->currentData().toString().toStdString() : "<unset>";
    const int layer = currentLayer();
    std::size_t visibleResourceCount = 0;
    std::size_t visibleSectionCount = 0;

    if (m_resourceGrid) {
        while (auto* item = m_resourceGrid->takeAt(0)) {
            delete item;
        }
    }

    std::vector<std::pair<ResourceSectionView*, std::size_t>> visibleSections;
    for (auto& section : m_resourceSections) {
        std::vector<QPushButton*> buttons;
        for (auto* button : section.buttons) {
            const auto binding = m_resourceButtons.find(button);
            const bool visible = binding != m_resourceButtons.end() && isResourceAvailable(binding->second);
            button->setVisible(visible);
            if (visible) buttons.push_back(button);
        }
        const auto count = buttons.size();
        static_cast<ResourceSectionFrame*>(section.card)->setButtons(section.layout, std::move(buttons));
        section.card->setVisible(count != 0);
        if (!count) continue;
        visibleSections.emplace_back(&section, count);
        visibleResourceCount += count;
        ++visibleSectionCount;
    }

    // On 风起火罗, keep the three small categories together above the full-width loot grid.
    const bool compactRow = visibleSections.size() == 4 && visibleSections.back().second >= 12
        && visibleSections[0].second <= 3 && visibleSections[1].second <= 3 && visibleSections[2].second <= 3;
    const int columns = compactRow ? 3 : 2;
    m_resourceGrid->setRowStretch(1, compactRow ? 1 : 0);
    for (int i = 0; i < 3; ++i) {
        const int weight = compactRow ? qMax(2, static_cast<int>(visibleSections[i].second)) : 1;
        m_resourceGrid->setColumnStretch(i, i < columns ? weight : 0);
    }

    // Stack a sparse category above a large one, as on 满江红.
    const bool stack = visibleSections.size() == 2 && visibleSections.front().second <= 2;
    int row = 0;
    int column = 0;
    for (const auto& [section, count] : visibleSections) {
        const bool wide = stack || (column == 0 && (count >= 12 || section == visibleSections.back().first));
        m_resourceGrid->addWidget(section->card, row, column, 1, wide ? columns : 1,
            wide ? Qt::AlignTop : Qt::Alignment{});
        if (wide || column == columns - 1) {
            ++row;
            column = 0;
        } else {
            ++column;
        }
    }

    Logger::info("Control panel resource visibility refreshed: map_id={} layer={} visible_sections={} visible_resource_types={}",
        mapId, layer, visibleSectionCount, visibleResourceCount);
}

void ControlPanel::updateLayerSelectorVisibility() {
    const bool visible = isStormchantMapSelected();
    Logger::info("Control panel layer selector visibility: visible={} map_id={}",
        visible, m_mapCombo ? m_mapCombo->currentData().toString().toStdString() : "<unset>");
    if (m_layerField) m_layerField->setVisible(visible);
}

void ControlPanel::setAllResourcesChecked(bool checked) {
    size_t updatedCount = 0;
    for (auto const& [button, binding] : m_resourceButtons) {
        if (!isResourceAvailable(binding)) {
            continue;
        }
        ++updatedCount;
        button->blockSignals(true);
        button->setChecked(checked);
        button->blockSignals(false);
    }
    Logger::info("Control panel bulk selection applied: checked={} available_resource_types={}", checked, updatedCount);
    notifySelectionChanged();
}

void ControlPanel::notifySelectionChanged() {
    std::vector<std::string> selected;
    selected.reserve(m_resourceButtons.size());
    std::size_t availableCount = 0;
    for (auto const& [button, binding] : m_resourceButtons) {
        if (!isResourceAvailable(binding)) {
            continue;
        }
        ++availableCount;
        if (button->isChecked()) selected.push_back(binding.key);
    }
    if (m_selectionSummaryLabel) {
        m_selectionSummaryLabel->setText(
            QString::fromUtf8("已显示 %1 / %2").arg(selected.size()).arg(availableCount));
    }
    Logger::info("Control panel resource selection changed: count={} keys=[{}]", selected.size(), JoinResourceKeys(selected));
    emit selectionChanged(selected, m_mapCombo->currentData().toString().toStdString(),
        m_mapCombo->currentText().toStdString(), currentLayer());
}
