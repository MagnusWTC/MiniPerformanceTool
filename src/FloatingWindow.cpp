#include "FloatingWindow.h"
#include "SettingsManager.h"
#include "ThemeAnimation.h"

#include <QContextMenuEvent>
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QEnterEvent>
#endif
#include <QGuiApplication>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QScreen>
#include <QVariantAnimation>
#include <algorithm>
#include <cmath>

namespace {
constexpr int visibleDockedPixels = 20;
constexpr int minRestorableVisiblePixels = 12;
constexpr int dragStartThreshold = 4;
constexpr qreal dockedTabThickness = 14.0;
constexpr qreal dockedTabLength = 76.0;
constexpr qreal dockedCornerRadius = 7.0;

QPoint globalPosition(QMouseEvent *event)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return event->globalPosition().toPoint();
#else
    return event->globalPos();
#endif
}

QPainterPath dockedTabPath(const QRectF &rect, Qt::Edge edge, qreal radius)
{
    const qreal r = std::clamp(radius, 0.0, std::min(rect.width(), rect.height()) * 0.5);
    QPainterPath path;
    switch (edge) {
    case Qt::LeftEdge:
        path.moveTo(rect.left(), rect.top());
        path.lineTo(rect.right() - r, rect.top());
        path.arcTo(QRectF(rect.right() - 2.0 * r, rect.top(), 2.0 * r, 2.0 * r), 90.0, -90.0);
        path.lineTo(rect.right(), rect.bottom() - r);
        path.arcTo(QRectF(rect.right() - 2.0 * r, rect.bottom() - 2.0 * r, 2.0 * r, 2.0 * r), 0.0, -90.0);
        path.lineTo(rect.left(), rect.bottom());
        path.closeSubpath();
        break;
    case Qt::RightEdge:
        path.moveTo(rect.right(), rect.top());
        path.lineTo(rect.left() + r, rect.top());
        path.arcTo(QRectF(rect.left(), rect.top(), 2.0 * r, 2.0 * r), 90.0, 90.0);
        path.lineTo(rect.left(), rect.bottom() - r);
        path.arcTo(QRectF(rect.left(), rect.bottom() - 2.0 * r, 2.0 * r, 2.0 * r), 180.0, 90.0);
        path.lineTo(rect.right(), rect.bottom());
        path.closeSubpath();
        break;
    case Qt::TopEdge:
        path.moveTo(rect.left(), rect.top());
        path.lineTo(rect.left(), rect.bottom() - r);
        path.arcTo(QRectF(rect.left(), rect.bottom() - 2.0 * r, 2.0 * r, 2.0 * r), 180.0, 90.0);
        path.lineTo(rect.right() - r, rect.bottom());
        path.arcTo(QRectF(rect.right() - 2.0 * r, rect.bottom() - 2.0 * r, 2.0 * r, 2.0 * r), 270.0, 90.0);
        path.lineTo(rect.right(), rect.top());
        path.closeSubpath();
        break;
    case Qt::BottomEdge:
        path.moveTo(rect.left(), rect.bottom());
        path.lineTo(rect.left(), rect.top() + r);
        path.arcTo(QRectF(rect.left(), rect.top(), 2.0 * r, 2.0 * r), 180.0, -90.0);
        path.lineTo(rect.right() - r, rect.top());
        path.arcTo(QRectF(rect.right() - 2.0 * r, rect.top(), 2.0 * r, 2.0 * r), 90.0, -90.0);
        path.lineTo(rect.right(), rect.bottom());
        path.closeSubpath();
        break;
    }
    return path;
}
}

FloatingWindow::FloatingWindow(QWidget *parent)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint),
      m_theme(new ThemeAnimation(this)), m_valuesAnimation(new QVariantAnimation(this))
{
    setAttribute(Qt::WA_TranslucentBackground);
    setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 9));
    setWindowTitle(QStringLiteral("性能悬浮窗"));
    setFixedSize(132, 132);
    setCursor(Qt::OpenHandCursor);
    updateToolTip();
    m_cpuThreshold = SettingsManager::cpuThreshold();
    m_memoryThreshold = SettingsManager::memoryThreshold();
    move(SettingsManager::floatingWindowPosition());
    keepOnScreen();
    connect(m_theme, &ThemeAnimation::colorChanged, this, [this] { update(); });
    m_valuesAnimation->setDuration(550);
    m_valuesAnimation->setEasingCurve(QEasingCurve::OutCubic);
}

FloatingWindow::~FloatingWindow()
{
    SettingsManager::setFloatingWindowPosition(pos());
}

Qt::Edges FloatingWindow::dockedEdges() const
{
    return m_dockedEdges;
}

void FloatingWindow::setMetrics(const MetricsSnapshot &snapshot)
{
    m_metrics = snapshot;
    updateAlert();
    m_valuesAnimation->stop();
    disconnect(m_valuesAnimation, nullptr, this, nullptr);
    const double startCpu = m_displayCpu;
    const double startMemory = m_displayMemory;
    const double startDownload = m_displayDownloadMBps;
    const double startUpload = m_displayUploadMBps;
    const double cpu = std::isfinite(snapshot.cpuUsagePercent)
        ? std::clamp(snapshot.cpuUsagePercent, 0.0, 100.0) : 0.0;
    const double memory = std::isfinite(snapshot.memoryUsagePercent)
        ? std::clamp(snapshot.memoryUsagePercent, 0.0, 100.0) : 0.0;
    const double download = (snapshot.networkValid && std::isfinite(snapshot.downloadSpeedMBps))
        ? std::max(0.0, snapshot.downloadSpeedMBps) : 0.0;
    const double upload = (snapshot.networkValid && std::isfinite(snapshot.uploadSpeedMBps))
        ? std::max(0.0, snapshot.uploadSpeedMBps) : 0.0;
    connect(m_valuesAnimation, &QVariantAnimation::valueChanged, this,
            [this, startCpu, startMemory, startDownload, startUpload, cpu, memory, download, upload](const QVariant &value) {
        const double progress = value.toDouble();
        m_displayCpu = startCpu + (cpu - startCpu) * progress;
        m_displayMemory = startMemory + (memory - startMemory) * progress;
        m_displayDownloadMBps = startDownload + (download - startDownload) * progress;
        m_displayUploadMBps = startUpload + (upload - startUpload) * progress;
        update();
    });
    m_valuesAnimation->setStartValue(0.0);
    m_valuesAnimation->setEndValue(1.0);
    m_valuesAnimation->start();
    update();
}

void FloatingWindow::setThresholds(double cpuThreshold, double memoryThreshold)
{
    m_cpuThreshold = std::clamp(cpuThreshold, 0.0, 100.0);
    m_memoryThreshold = std::clamp(memoryThreshold, 0.0, 100.0);
    updateAlert();
}

void FloatingWindow::updateAlert()
{
    m_alert = m_metrics.valid && (m_metrics.cpuUsagePercent > m_cpuThreshold
                                || m_metrics.memoryUsagePercent > m_memoryThreshold);
    m_theme->setAlert(m_alert);
    update();
}

void FloatingWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QColor accent = m_theme->color();
    if (m_dockedEdges != Qt::Edges()) {
        paintDockedBar(painter, accent);
    } else {
        paintCircle(painter, accent);
    }
}

void FloatingWindow::paintCircle(QPainter &painter, const QColor &accent) const
{
    const QRectF panel(6, 6, width() - 12, height() - 12);
    for (int spread = 4; spread > 0; --spread) {
        QColor glow = accent;
        glow.setAlpha(4 + (6 - spread) * 2);
        painter.setPen(QPen(glow, 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(panel.adjusted(-spread, -spread, spread, spread));
    }
    QRadialGradient background(QPointF(width() * 0.33, height() * 0.26), width() * 0.84);
    background.setColorAt(0, QColor(44, 62, 68, 250));
    QColor tinted = accent.darker(680);
    tinted.setAlpha(248);
    background.setColorAt(1, tinted);
    QColor border = accent;
    border.setAlpha(125);
    painter.setPen(QPen(border, 1));
    painter.setBrush(background);
    painter.drawEllipse(panel);

    const auto formatSpeed = [this](double speedMBps) {
        if (!m_metrics.networkValid || !std::isfinite(speedMBps))
            return QStringLiteral("-- MB/S");
        const double clamped = std::max(0.0, speedMBps);
        const int decimals = clamped >= 100.0 ? 1 : 2;
        return QString::number(clamped, 'f', decimals) + QStringLiteral(" MB/S");
    };

    QFont font = painter.font();
    const auto drawTopMetric = [&](qreal x, qreal w, const QString &name, double value) {
        font.setFamily(QStringLiteral("Microsoft YaHei UI"));
        font.setPixelSize(10);
        font.setBold(false);
        painter.setFont(font);
        painter.setPen(QColor(207, 218, 228));
        painter.drawText(QRectF(x, 25, w, 14), Qt::AlignCenter, name);

        font.setFamily(QStringLiteral("Segoe UI"));
        font.setPixelSize(14);
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(accent);
        painter.drawText(QRectF(x, 39, w, 20), Qt::AlignCenter,
                         m_metrics.valid ? QString::number(value, 'f', 0) + QStringLiteral("%")
                                         : QStringLiteral("--"));
    };

    const qreal centerX = width() * 0.5;
    drawTopMetric(18, 46, QStringLiteral("CPU"), m_displayCpu);
    painter.setPen(QPen(QColor(255, 255, 255, 26), 1));
    painter.drawLine(QPointF(centerX, 29), QPointF(centerX, 56));
    drawTopMetric(centerX + 2, 46, QStringLiteral("内存"), m_displayMemory);

    painter.setPen(QPen(QColor(255, 255, 255, 34), 1));
    painter.drawLine(QPointF(22, 64), QPointF(width() - 22, 64));

    font.setFamily(QStringLiteral("Segoe UI"));
    font.setPixelSize(12);
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(accent);
    painter.drawText(QRectF(14, 70, width() - 28, 18), Qt::AlignCenter,
                     QStringLiteral("↓ ") + formatSpeed(m_displayDownloadMBps));

    font.setPixelSize(11);
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(QColor(207, 222, 232));
    painter.drawText(QRectF(18, 90, width() - 36, 17), Qt::AlignCenter,
                     QStringLiteral("↑ ") + formatSpeed(m_displayUploadMBps));
}

void FloatingWindow::paintDockedBar(QPainter &painter, const QColor &accent) const
{
    const Qt::Edge edge = primaryDockedEdge();
    const bool vertical = (edge == Qt::LeftEdge || edge == Qt::RightEdge);

    QRectF visibleClip;
    QRectF tab;
    QRectF tabForDraw;
    switch (edge) {
    case Qt::LeftEdge:
        visibleClip = QRectF(width() - visibleDockedPixels, 0.0, visibleDockedPixels, height());
        tab = QRectF(width() - visibleDockedPixels, (height() - dockedTabLength) * 0.5,
                     dockedTabThickness, dockedTabLength);
        tabForDraw = tab.adjusted(-1.0, 0.0, 0.0, 0.0);
        break;
    case Qt::RightEdge:
        visibleClip = QRectF(0.0, 0.0, visibleDockedPixels, height());
        tab = QRectF(visibleDockedPixels - dockedTabThickness, (height() - dockedTabLength) * 0.5,
                     dockedTabThickness, dockedTabLength);
        tabForDraw = tab.adjusted(0.0, 0.0, 1.0, 0.0);
        break;
    case Qt::TopEdge:
        visibleClip = QRectF(0.0, height() - visibleDockedPixels, width(), visibleDockedPixels);
        tab = QRectF((width() - dockedTabLength) * 0.5, height() - visibleDockedPixels,
                     dockedTabLength, dockedTabThickness);
        tabForDraw = tab.adjusted(0.0, -1.0, 0.0, 0.0);
        break;
    case Qt::BottomEdge:
        visibleClip = QRectF(0.0, 0.0, width(), visibleDockedPixels);
        tab = QRectF((width() - dockedTabLength) * 0.5, visibleDockedPixels - dockedTabThickness,
                     dockedTabLength, dockedTabThickness);
        tabForDraw = tab.adjusted(0.0, 0.0, 0.0, 1.0);
        break;
    }

    painter.save();
    painter.setClipRect(visibleClip);

    for (int spread = 4; spread > 0; --spread) {
        QColor glow = accent;
        glow.setAlpha((m_hovered ? 8 : 5) + (5 - spread) * (m_hovered ? 4 : 2));
        painter.setPen(QPen(glow, 1.5));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(dockedTabPath(tabForDraw.adjusted(-spread, -spread, spread, spread),
                                       edge, dockedCornerRadius + spread));
    }

    QLinearGradient background(tab.topLeft(), tab.bottomRight());
    background.setColorAt(0.0, QColor(46, 66, 73, 248));
    background.setColorAt(0.55, QColor(30, 44, 50, 248));
    QColor tinted = accent.darker(620);
    tinted.setAlpha(248);
    background.setColorAt(1.0, tinted);

    QColor border = accent;
    border.setAlpha(m_hovered ? 210 : 145);
    painter.setPen(QPen(border, 1.1));
    painter.setBrush(background);
    painter.drawPath(dockedTabPath(tabForDraw, edge, dockedCornerRadius));

    painter.setPen(QPen(QColor(255, 255, 255, m_hovered ? 42 : 26), 0.8));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(dockedTabPath(tabForDraw.adjusted(1.0, 1.0, -1.0, -1.0),
                                   edge, dockedCornerRadius - 1.0));

    const QPointF center = tab.center();
    const QRectF pill = vertical ? QRectF(center.x() - 1.5, center.y() - 15.0, 3.0, 30.0)
                                 : QRectF(center.x() - 15.0, center.y() - 1.5, 30.0, 3.0);
    const QRectF pillHalo = pill.adjusted(-1.5, -1.5, 1.5, 1.5);

    QColor haloColor = accent;
    haloColor.setAlpha(m_hovered ? 78 : 48);
    painter.setPen(Qt::NoPen);
    painter.setBrush(haloColor);
    painter.drawRoundedRect(pillHalo, 3.0, 3.0);

    QLinearGradient pillFill(pill.topLeft(), pill.bottomRight());
    QColor brightAccent = accent.lighter(115);
    brightAccent.setAlpha(248);
    QColor coreAccent = accent;
    coreAccent.setAlpha(235);
    pillFill.setColorAt(0.0, brightAccent);
    pillFill.setColorAt(1.0, coreAccent);
    painter.setBrush(pillFill);
    painter.drawRoundedRect(pill, 1.5, 1.5);

    painter.setBrush(QColor(215, 228, 236, m_hovered ? 175 : 115));
    constexpr qreal dotOffset = 22.5;
    constexpr qreal dotRadius = 1.25;
    if (vertical) {
        painter.drawEllipse(QPointF(center.x(), center.y() - dotOffset), dotRadius, dotRadius);
        painter.drawEllipse(QPointF(center.x(), center.y() + dotOffset), dotRadius, dotRadius);
    } else {
        painter.drawEllipse(QPointF(center.x() - dotOffset, center.y()), dotRadius, dotRadius);
        painter.drawEllipse(QPointF(center.x() + dotOffset, center.y()), dotRadius, dotRadius);
    }

    painter.restore();
}

Qt::Edge FloatingWindow::primaryDockedEdge() const
{
    if (m_dockedEdges.testFlag(Qt::LeftEdge))
        return Qt::LeftEdge;
    if (m_dockedEdges.testFlag(Qt::RightEdge))
        return Qt::RightEdge;
    if (m_dockedEdges.testFlag(Qt::TopEdge))
        return Qt::TopEdge;
    return Qt::BottomEdge;
}

void FloatingWindow::dockToEdge(Qt::Edge edge, const QRect &area)
{
    const int right = area.right() + 1;
    const int bottom = area.bottom() + 1;
    const int clampedX = qBound(area.left(), x(), qMax(area.left(), area.right() - width() + 1));
    const int clampedY = qBound(area.top(), y(), qMax(area.top(), area.bottom() - height() + 1));

    m_dockedEdges = edge;
    switch (edge) {
    case Qt::LeftEdge:
        move(area.left() - width() + visibleDockedPixels, clampedY);
        break;
    case Qt::RightEdge:
        move(right - visibleDockedPixels, clampedY);
        break;
    case Qt::TopEdge:
        move(clampedX, area.top() - height() + visibleDockedPixels);
        break;
    case Qt::BottomEdge:
        move(clampedX, bottom - visibleDockedPixels);
        break;
    }
    updateToolTip();
    update();
}

void FloatingWindow::updateToolTip()
{
    if (m_dockedEdges != Qt::Edges()) {
        setToolTip(QStringLiteral("拖动拉出恢复圆形 · 双击打开主界面 · 右键显示菜单"));
    } else {
        setToolTip(QStringLiteral("拖动移动 · 半圆以上贴边隐藏 · 双击打开主界面 · 右键显示菜单"));
    }
}

void FloatingWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = true;
        m_dragMoved = false;
        m_dragStartGlobal = globalPosition(event);
        m_dragOffset = m_dragStartGlobal - frameGeometry().topLeft();
        setCursor(Qt::ClosedHandCursor);
        event->accept();
    }
}

void FloatingWindow::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && event->buttons().testFlag(Qt::LeftButton)) {
        const QPoint currentGlobal = globalPosition(event);
        if (!m_dragMoved && (currentGlobal - m_dragStartGlobal).manhattanLength() >= dragStartThreshold) {
            m_dragMoved = true;
            if (m_dockedEdges != Qt::Edges()) {
                m_dockedEdges = {};
                updateToolTip();
                update();
            }
        }
        if (m_dragMoved)
            move(currentGlobal - m_dragOffset);
        event->accept();
    }
}

void FloatingWindow::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        const bool moved = m_dragMoved;
        m_dragging = false;
        m_dragMoved = false;
        setCursor(Qt::OpenHandCursor);
        if (moved || m_dockedEdges == Qt::Edges()) {
            snapToScreenEdge(globalPosition(event));
            SettingsManager::setFloatingWindowPosition(pos());
        }
        event->accept();
    }
}

void FloatingWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton) {
        m_dragging = false;
        m_dragMoved = false;
        setCursor(Qt::OpenHandCursor);
        emit openMainWindowRequested();
    }
}

void FloatingWindow::contextMenuEvent(QContextMenuEvent *event)
{
    QMenu menu(this);
    menu.addAction(QStringLiteral("打开主界面"), this, &FloatingWindow::openMainWindowRequested);
    menu.addAction(QStringLiteral("隐藏悬浮窗"), this, &QWidget::hide);
    menu.exec(event->globalPos());
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
void FloatingWindow::enterEvent(QEnterEvent *event)
#else
void FloatingWindow::enterEvent(QEvent *event)
#endif
{
    m_hovered = true;
    if (m_dockedEdges != Qt::Edges())
        update();
    QWidget::enterEvent(event);
}

void FloatingWindow::leaveEvent(QEvent *event)
{
    m_hovered = false;
    if (m_dockedEdges != Qt::Edges())
        update();
    QWidget::leaveEvent(event);
}

void FloatingWindow::keepOnScreen()
{
    const int centerX = x() + width() / 2;
    const int centerY = y() + height() / 2;
    const int windowRight = x() + width();
    const int windowBottom = y() + height();

    // Restore a previously saved docked position when at least half of the
    // circle lies beyond a screen edge while keeping a usable grab strip.
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (QScreen *screen : screens) {
        if (!screen)
            continue;
        const QRect area = screen->availableGeometry();
        const int right = area.right() + 1;
        const int bottom = area.bottom() + 1;

        const bool withinY = centerY >= area.top() && centerY <= area.bottom();
        const bool withinX = centerX >= area.left() && centerX <= area.right();

        if (withinY && centerX <= area.left() && windowRight >= area.left() + minRestorableVisiblePixels) {
            dockToEdge(Qt::LeftEdge, area);
            return;
        }
        if (withinY && centerX >= area.right() && x() <= right - minRestorableVisiblePixels) {
            dockToEdge(Qt::RightEdge, area);
            return;
        }
        if (withinX && centerY <= area.top() && windowBottom >= area.top() + minRestorableVisiblePixels) {
            dockToEdge(Qt::TopEdge, area);
            return;
        }
        if (withinX && centerY >= area.bottom() && y() <= bottom - minRestorableVisiblePixels) {
            dockToEdge(Qt::BottomEdge, area);
            return;
        }
    }

    m_dockedEdges = {};
    updateToolTip();

    QScreen *screen = screenForPosition(QPoint(centerX, centerY));
    if (!screen)
        return;
    const QRect area = screen->availableGeometry();
    move(qBound(area.left(), x(), qMax(area.left(), area.right() - width() + 1)),
         qBound(area.top(), y(), qMax(area.top(), area.bottom() - height() + 1)));
    update();
}

QScreen *FloatingWindow::screenForPosition(const QPoint &position) const
{
    QScreen *screen = QGuiApplication::screenAt(position);
    return screen ? screen : QGuiApplication::primaryScreen();
}

void FloatingWindow::snapToScreenEdge(const QPoint &cursorPosition)
{
    QScreen *screen = screenForPosition(cursorPosition);
    if (!screen) {
        keepOnScreen();
        return;
    }

    const QRect area = screen->availableGeometry();
    const int centerX = x() + width() / 2;
    const int centerY = y() + height() / 2;

    bool foundEdge = false;
    Qt::Edge bestEdge = Qt::LeftEdge;
    int maxOverflow = -1;
    const auto considerEdge = [&](Qt::Edge edge, int overflow) {
        if (overflow >= 0 && overflow > maxOverflow) {
            foundEdge = true;
            maxOverflow = overflow;
            bestEdge = edge;
        }
    };

    // Require at least half the circle to reach/cross the edge before hiding,
    // preferring vertical bars on left/right edges when tied at corners.
    considerEdge(Qt::LeftEdge, area.left() - centerX);
    considerEdge(Qt::RightEdge, centerX - area.right());
    considerEdge(Qt::TopEdge, area.top() - centerY);
    considerEdge(Qt::BottomEdge, centerY - area.bottom());

    if (foundEdge) {
        dockToEdge(bestEdge, area);
        return;
    }

    m_dockedEdges = {};
    updateToolTip();
    keepOnScreen();
}

void FloatingWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    keepOnScreen();
    emit visibilityChanged(true);
}

void FloatingWindow::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    emit visibilityChanged(false);
}
