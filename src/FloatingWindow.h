#pragma once

#include "MetricsProvider.h"
#include <QPoint>
#include <Qt>
#include <QWidget>

class ThemeAnimation;
class QVariantAnimation;
class QScreen;
class QPainter;
class QRect;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
class QEnterEvent;
#endif

class FloatingWindow final : public QWidget
{
    Q_OBJECT
public:
    explicit FloatingWindow(QWidget *parent = nullptr);
    ~FloatingWindow() override;

    Qt::Edges dockedEdges() const;

public slots:
    void setMetrics(const MetricsSnapshot &snapshot);
    void setThresholds(double cpuThreshold, double memoryThreshold);

signals:
    void openMainWindowRequested();
    void visibilityChanged(bool visible);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
    void contextMenuEvent(QContextMenuEvent *event) override;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    void enterEvent(QEnterEvent *event) override;
#else
    void enterEvent(QEvent *event) override;
#endif
    void leaveEvent(QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    void paintCircle(QPainter &painter, const QColor &accent) const;
    void paintDockedBar(QPainter &painter, const QColor &accent) const;
    Qt::Edge primaryDockedEdge() const;
    void dockToEdge(Qt::Edge edge, const QRect &area);
    void updateToolTip();
    void updateAlert();
    void keepOnScreen();
    void snapToScreenEdge(const QPoint &cursorPosition);
    QScreen *screenForPosition(const QPoint &position) const;
    ThemeAnimation *m_theme;
    QVariantAnimation *m_valuesAnimation;
    MetricsSnapshot m_metrics;
    double m_displayCpu = 0;
    double m_displayMemory = 0;
    double m_displayDownloadMBps = 0;
    double m_displayUploadMBps = 0;
    double m_cpuThreshold = 80;
    double m_memoryThreshold = 80;
    bool m_alert = false;
    bool m_dragging = false;
    bool m_dragMoved = false;
    bool m_hovered = false;
    Qt::Edges m_dockedEdges;
    QPoint m_dragStartGlobal;
    QPoint m_dragOffset;
};
