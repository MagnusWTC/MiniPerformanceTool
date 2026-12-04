#include "FloatingWindow.h"
#include "SettingsManager.h"
#include "ThemeAnimation.h"

#include <QCoreApplication>
#include <QDir>
#include <QGuiApplication>
#include <QImage>
#include <QMouseEvent>
#include <QScreen>
#include <QSignalSpy>
#include <QtTest>

class WidgetBehaviorTest final : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void cleanupTestCase();
    void themeTransitions();
    void themeReversesContinuously();
    void floatingThresholds_data();
    void floatingThresholds();
    void doubleClickOpensMainWindow();
    void edgeDockRequiresHalfCircleAndRestores();
    void renderFloatingStates();

private:
    QPoint m_originalPosition;
};

namespace {
const QColor normalColor(52, 211, 153);
const QColor alertColor(248, 87, 105);

MetricsSnapshot snapshot(double cpu, double memory, bool valid = true,
                         double downloadMBps = 0.0, double uploadMBps = 0.0,
                         bool networkValid = true)
{
    MetricsSnapshot result;
    result.cpuUsagePercent = cpu;
    result.memoryUsagePercent = memory;
    result.valid = valid;
    result.downloadSpeedMBps = downloadMBps;
    result.uploadSpeedMBps = uploadMBps;
    result.networkValid = networkValid;
    return result;
}

QImage renderWidget(QWidget &widget)
{
    QImage image(widget.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    widget.render(&image);
    return image;
}

bool saveRender(QWidget &widget, const QString &fileName)
{
    return renderWidget(widget).save(QDir::current().filePath(fileName));
}

void dragWindowTo(FloatingWindow &window, const QPoint &localPress, const QPoint &targetTopLeft)
{
    const QPoint startGlobal = window.frameGeometry().topLeft() + localPress;
    const QPoint endGlobal = targetTopLeft + localPress;

    QMouseEvent press(QEvent::MouseButtonPress, QPointF(localPress), QPointF(startGlobal),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);

    QMouseEvent move(QEvent::MouseMove, QPointF(localPress), QPointF(endGlobal),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &move);

    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(localPress), QPointF(endGlobal),
                        Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &release);
}
}

void WidgetBehaviorTest::initTestCase()
{
    m_originalPosition = SettingsManager::floatingWindowPosition();
}

void WidgetBehaviorTest::cleanupTestCase()
{
    SettingsManager::setFloatingWindowPosition(m_originalPosition);
}

void WidgetBehaviorTest::themeTransitions()
{
    ThemeAnimation theme;
    QSignalSpy changes(&theme, &ThemeAnimation::colorChanged);
    QCOMPARE(theme.color(), normalColor);
    theme.setAlert(true);
    QTRY_COMPARE_WITH_TIMEOUT(theme.color(), alertColor, 2000);
    QVERIFY(changes.count() > 1);
    theme.setAlert(false);
    QTRY_COMPARE_WITH_TIMEOUT(theme.color(), normalColor, 2000);
}

void WidgetBehaviorTest::themeReversesContinuously()
{
    ThemeAnimation theme;
    theme.setAlert(true);
    QTRY_VERIFY_WITH_TIMEOUT(theme.color() != normalColor, 1000);
    QTest::qWait(180);
    const QColor intermediate = theme.color();
    QVERIFY(intermediate != normalColor);
    QVERIFY(intermediate != alertColor);
    theme.setAlert(false);
    // Reversal must start from the visible color, without jumping to either endpoint.
    QCOMPARE(theme.color(), intermediate);
    QTRY_COMPARE_WITH_TIMEOUT(theme.color(), normalColor, 2000);
    theme.setAlert(true);
    QTRY_COMPARE_WITH_TIMEOUT(theme.color(), alertColor, 2000);
}

void WidgetBehaviorTest::floatingThresholds_data()
{
    QTest::addColumn<double>("cpu");
    QTest::addColumn<double>("memory");
    QTest::addColumn<bool>("valid");
    QTest::addColumn<bool>("alert");
    QTest::newRow("both-below") << 30.0 << 40.0 << true << false;
    QTest::newRow("cpu-above") << 80.1 << 40.0 << true << true;
    QTest::newRow("memory-above") << 30.0 << 70.1 << true << true;
    QTest::newRow("both-above") << 91.0 << 85.0 << true << true;
    QTest::newRow("equal-thresholds") << 80.0 << 70.0 << true << false;
    QTest::newRow("invalid-sample") << 99.0 << 99.0 << false << false;
}

void WidgetBehaviorTest::floatingThresholds()
{
    QFETCH(double, cpu);
    QFETCH(double, memory);
    QFETCH(bool, valid);
    QFETCH(bool, alert);
    FloatingWindow window;
    window.setThresholds(80.0, 70.0);
    auto *theme = window.findChild<ThemeAnimation *>();
    QVERIFY(theme);
    // Begin red so normal/equality rows also verify a real return transition.
    window.setMetrics(snapshot(99.0, 99.0));
    QTRY_COMPARE_WITH_TIMEOUT(theme->color(), alertColor, 2000);
    window.setMetrics(snapshot(cpu, memory, valid));
    QTRY_COMPARE_WITH_TIMEOUT(theme->color(), alert ? alertColor : normalColor, 2000);
}

void WidgetBehaviorTest::doubleClickOpensMainWindow()
{
    FloatingWindow window;
    QSignalSpy opened(&window, &FloatingWindow::openMainWindowRequested);
    window.show();
    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, window.rect().center());
    QCOMPARE(opened.count(), 1);
    QTest::mouseDClick(&window, Qt::RightButton, Qt::NoModifier, window.rect().center());
    QCOMPARE(opened.count(), 1);
}

void WidgetBehaviorTest::edgeDockRequiresHalfCircleAndRestores()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect area = screen->availableGeometry();
    const int safeY = area.top() + qMin(200, qMax(0, area.height() - 120));
    const int safeX = area.left() + qMin(200, qMax(0, area.width() - 120));

    SettingsManager::setFloatingWindowPosition(QPoint(safeX, safeY));
    FloatingWindow window;
    window.show();
    QCOMPARE(window.dockedEdges(), Qt::Edges());

    const QPoint center = window.rect().center();
    const int halfW = window.width() / 2;
    const int halfH = window.height() / 2;

    // Previously 24px inside the edge triggered hiding; now it must remain undocked.
    dragWindowTo(window, center, QPoint(area.left() + 20, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    QCOMPARE(window.x(), area.left() + 20);

    // Just 1px shy of half a circle past the left edge must NOT dock, and clamps back on screen.
    dragWindowTo(window, center, QPoint(area.left() - halfW + 1, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    QCOMPARE(window.x(), area.left());

    // Exactly half a circle past the left edge must dock as a left vertical bar.
    dragWindowTo(window, center, QPoint(area.left() - halfW, safeY));
    QCOMPARE(window.dockedEdges(), Qt::LeftEdge);
    QCOMPARE(window.x(), area.left() - window.width() + 20);

    // Double-clicking the docked bar opens the main window without undocking.
    QSignalSpy opened(&window, &FloatingWindow::openMainWindowRequested);
    const QPoint dockedGrab(window.width() - 10, window.height() / 2);
    QTest::mouseDClick(&window, Qt::LeftButton, Qt::NoModifier, dockedGrab);
    QCOMPARE(opened.count(), 1);
    QCOMPARE(window.dockedEdges(), Qt::LeftEdge);

    // Dragging the docked bar back inside the screen restores the circular state.
    dragWindowTo(window, dockedGrab, QPoint(area.left() + 40, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    QCOMPARE(window.x(), area.left() + 40);

    // Verify right, top, and bottom edges also require at least half a circle.
    dragWindowTo(window, center, QPoint(area.right() - halfW - 1, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    dragWindowTo(window, center, QPoint(area.right() - halfW, safeY));
    QCOMPARE(window.dockedEdges(), Qt::RightEdge);
    QCOMPARE(window.x(), area.right() + 1 - 20);

    dragWindowTo(window, QPoint(10, window.height() / 2), QPoint(safeX, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());

    dragWindowTo(window, center, QPoint(safeX, area.top() - halfH + 1));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    dragWindowTo(window, center, QPoint(safeX, area.top() - halfH));
    QCOMPARE(window.dockedEdges(), Qt::TopEdge);
    QCOMPARE(window.y(), area.top() - window.height() + 20);

    dragWindowTo(window, QPoint(window.width() / 2, window.height() - 10), QPoint(safeX, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());

    dragWindowTo(window, center, QPoint(safeX, area.bottom() - halfH - 1));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    dragWindowTo(window, center, QPoint(safeX, area.bottom() - halfH));
    QCOMPARE(window.dockedEdges(), Qt::BottomEdge);
    QCOMPARE(window.y(), area.bottom() + 1 - 20);

    // Restoring a legacy 18px docked position preserves docking and upgrades to 20px.
    const QPoint legacyDockedPos(area.left() - window.width() + 18, safeY);
    FloatingWindow restored;
    restored.move(legacyDockedPos);
    restored.show();
    QCOMPARE(restored.dockedEdges(), Qt::LeftEdge);
    QCOMPARE(restored.x(), area.left() - restored.width() + 20);

    // When QSettings storage is writable, a new window also restores docked state from settings.
    SettingsManager::setFloatingWindowPosition(legacyDockedPos);
    if (SettingsManager::floatingWindowPosition() == legacyDockedPos) {
        FloatingWindow fromSettings;
        fromSettings.show();
        QCOMPARE(fromSettings.dockedEdges(), Qt::LeftEdge);
        QCOMPARE(fromSettings.x(), area.left() - fromSettings.width() + 20);
    }
}

void WidgetBehaviorTest::renderFloatingStates()
{
    QScreen *screen = QGuiApplication::primaryScreen();
    QVERIFY(screen);
    const QRect area = screen->availableGeometry();
    const int safeY = area.top() + qMin(200, qMax(0, area.height() - 120));
    const int safeX = area.left() + qMin(200, qMax(0, area.width() - 120));
    SettingsManager::setFloatingWindowPosition(QPoint(safeX, safeY));

    FloatingWindow window;
    window.setThresholds(80.0, 80.0);
    auto *theme = window.findChild<ThemeAnimation *>();
    QVERIFY(theme);
    window.setMetrics(snapshot(24.5, 46.8, true, 12.34, 1.56, true));
    window.show();
    QTest::qWait(700);
    QCOMPARE(theme->color(), normalColor);
    QVERIFY(saveRender(window, QStringLiteral("floating-normal.png")));

    // Dock left in normal state and verify vertical bar rendering (off-screen area stays transparent).
    dragWindowTo(window, window.rect().center(), QPoint(area.left() - window.width() / 2, safeY));
    QCOMPARE(window.dockedEdges(), Qt::LeftEdge);
    const QImage dockedLeftNormal = renderWidget(window);
    QCOMPARE(qAlpha(dockedLeftNormal.pixel(window.width() / 2, window.height() / 2)), 0);
    QVERIFY(qAlpha(dockedLeftNormal.pixel(window.width() - 12, window.height() / 2)) > 200);
    QVERIFY(dockedLeftNormal.save(QDir::current().filePath(QStringLiteral("floating-docked-left-normal.png"))));

    // Switch to alert state and dock right.
    window.setMetrics(snapshot(92.4, 86.7, true, 128.6, 18.42, true));
    QTRY_COMPARE_WITH_TIMEOUT(theme->color(), alertColor, 2000);
    dragWindowTo(window, QPoint(window.width() - 10, window.height() / 2), QPoint(safeX, safeY));
    QCOMPARE(window.dockedEdges(), Qt::Edges());
    QVERIFY(saveRender(window, QStringLiteral("floating-alert.png")));

    dragWindowTo(window, window.rect().center(), QPoint(area.right() - window.width() / 2, safeY));
    QCOMPARE(window.dockedEdges(), Qt::RightEdge);
    const QImage dockedRightAlert = renderWidget(window);
    QCOMPARE(qAlpha(dockedRightAlert.pixel(window.width() / 2, window.height() / 2)), 0);
    QVERIFY(qAlpha(dockedRightAlert.pixel(12, window.height() / 2)) > 200);
    QVERIFY(dockedRightAlert.save(QDir::current().filePath(QStringLiteral("floating-docked-right-alert.png"))));
}

QTEST_MAIN(WidgetBehaviorTest)
#include "WidgetBehaviorTest.moc"
