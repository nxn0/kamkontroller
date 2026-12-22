#include "core/captureengine.h"

#include <QCamera>
#include <QCameraDevice>
#include <QMediaDevices>
#include <QSignalSpy>
#include <QtTest>

using namespace kam;

namespace {

StreamRequest requestFor(const QByteArray &id)
{
    StreamRequest request;
    request.device = id.toHex().toStdString();
    request.width = 640;
    request.height = 480;
    request.interval = {1, 30};
    return request;
}

} // namespace

class CaptureEngineTest : public QObject
{
    Q_OBJECT

private slots:
    void rejectsUnknownCamera();
    void startsOrReportsStartupFailure();
    void reportsRuntimeCameraError();
    void ignoresFailureQueuedBeforeStop();
    void restartsAfterStop();
    void notifiesAfterRestartWithPendingFrame();
};

void CaptureEngineTest::rejectsUnknownCamera()
{
    CaptureEngine engine;
    std::string error;
    QVERIFY(!engine.start(requestFor(QByteArrayLiteral("0011223344556677")), &error));
    QCOMPARE(QString::fromStdString(error), QStringLiteral("Selected camera is no longer available"));
    QVERIFY(!engine.isRunning());
    QVERIFY(engine.findChildren<QCamera *>().isEmpty());
}

void CaptureEngineTest::startsOrReportsStartupFailure()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    std::string error;
    const bool started = engine.start(requestFor(cameras.first().id()), &error);
    if (!started) {
        QVERIFY2(!error.empty(), "A failed start must return an actionable error message");
        QVERIFY(!engine.isRunning());
        QVERIFY(engine.findChildren<QCamera *>().isEmpty());
        return;
    }

    QVERIFY(engine.isRunning());
    QCOMPARE(engine.findChildren<QCamera *>().size(), 1);
    engine.stop();
    QVERIFY(!engine.isRunning());
}

void CaptureEngineTest::reportsRuntimeCameraError()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    std::string error;
    if (!engine.start(requestFor(cameras.first().id()), &error))
        QSKIP("The camera could not be started; the startup failure path is covered separately");

    QCamera *camera = engine.findChild<QCamera *>();
    QVERIFY(camera);

    QSignalSpy failures(&engine, &CaptureEngine::streamFailed);
    emit camera->errorOccurred(QCamera::CameraError, QStringLiteral("Simulated camera failure"));

    QTRY_COMPARE_WITH_TIMEOUT(failures.count(), 1, 2000);
    QVERIFY(!engine.isRunning());
    QCOMPARE(failures.first().first().toString(), QStringLiteral("Simulated camera failure"));
}

void CaptureEngineTest::ignoresFailureQueuedBeforeStop()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    std::string error;
    if (!engine.start(requestFor(cameras.first().id()), &error))
        QSKIP("The camera could not be started; the startup failure path is covered separately");

    QCamera *camera = engine.findChild<QCamera *>();
    QVERIFY(camera);

    QSignalSpy failures(&engine, &CaptureEngine::streamFailed);
    emit camera->errorOccurred(QCamera::CameraError, QStringLiteral("Simulated camera failure"));
    engine.stop();
    QCoreApplication::processEvents();

    QCOMPARE(failures.count(), 0);
    QVERIFY(!engine.isRunning());
}

void CaptureEngineTest::restartsAfterStop()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    std::string error;
    if (!engine.start(requestFor(cameras.first().id()), &error))
        QSKIP("The camera could not be started; restart-after-startup-failure is covered by the first start");

    engine.stop();
    QVERIFY(!engine.isRunning());

    std::string restartError;
    const bool restarted = engine.start(requestFor(cameras.first().id()), &restartError);
    if (!restarted)
        QVERIFY2(!restartError.empty(), "A failed restart must return an actionable error message");
    QCOMPARE(engine.isRunning(), restarted);
    engine.stop();
}

// The frame notification is coalesced until takeLatestFrame() runs. A notification that is still
// pending when the camera stops must not survive into the next stream, otherwise the restarted
// camera can deliver frames that never reach the preview.
void CaptureEngineTest::notifiesAfterRestartWithPendingFrame()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    QSignalSpy notifications(&engine, &CaptureEngine::frameAvailable);

    std::string error;
    if (!engine.start(requestFor(cameras.first().id()), &error))
        QSKIP("The camera could not be started; the startup failure path is covered separately");
    QTRY_VERIFY_WITH_TIMEOUT(notifications.count() >= 1, 10000);

    // Keep the notification pending: takeLatestFrame() is deliberately not called.
    engine.stop();
    notifications.clear();

    std::string restartError;
    if (!engine.start(requestFor(cameras.first().id()), &restartError))
        QSKIP("The camera could not be restarted; restart failure is covered by restartsAfterStop()");
    QTRY_VERIFY_WITH_TIMEOUT(notifications.count() >= 1, 10000);
    QVERIFY(engine.takeLatestFrame());
    engine.stop();
}

QTEST_MAIN(CaptureEngineTest)
#include "captureengine_test.moc"
