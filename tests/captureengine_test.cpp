#include "core/captureengine.h"
#include "core/platform_fourcc.h"
#include "media/recorder.h"

#include <QCamera>
#include <QCameraDevice>
#include <QMediaCaptureSession>
#include <QMediaDevices>
#include <QSignalSpy>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QMediaDevices>
#include <QSignalSpy>
#include <QVideoFrame>
#include <QVideoSink>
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

QVideoFrame colorFrame(int width, int height, qint64 startTimeUs, QRgb color = qRgb(180, 60, 60))
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(color);
    QVideoFrame frame(image);
    frame.setStartTime(startTimeUs);
    return frame;
}

// Starts a real Qt Multimedia camera, then stops its backend stream so the test can feed
// deterministic frames through the sink without competing hardware frames.
QVideoSink *startForSyntheticFrames(CaptureEngine &engine, const StreamRequest &request, std::string *error)
{
    if (!engine.start(request, error))
        return nullptr;
    QCamera *camera = engine.findChild<QCamera *>();
    QVideoSink *sink = engine.findChild<QVideoSink *>();
    if (!camera || !sink)
        return nullptr;
    camera->stop();
    QCoreApplication::processEvents();
    return sink;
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
    void stopReleasesCaptureObjects();
    void repeatedRestartsDoNotAccumulate();
    void reportsDeliveredFormat();
    void measuresDeliveredFrameRate();
    void recordsDeliveredDimensions();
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

void CaptureEngineTest::stopReleasesCaptureObjects()
// Qt Multimedia may deliver frames at a resolution different from the request. The engine must
// report the delivered RGB32 image dimensions and frame metadata, not the requested values.
void CaptureEngineTest::reportsDeliveredFormat()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    std::string error;
    if (!engine.start(requestFor(cameras.first().id()), &error))
        QSKIP("The camera could not be started; the startup failure path is covered separately");

    QCOMPARE(engine.findChildren<QCamera *>().size(), 1);
    QCOMPARE(engine.findChildren<QMediaCaptureSession *>().size(), 1);
    QCOMPARE(engine.findChildren<QVideoSink *>().size(), 1);

    engine.stop();
    QVERIFY(!engine.isRunning());
    QVERIFY2(engine.findChildren<QCamera *>().isEmpty(), "the camera must be destroyed on stop");
    QVERIFY2(engine.findChildren<QMediaCaptureSession *>().isEmpty(), "the capture session must be destroyed on stop");
    QVERIFY2(engine.findChildren<QVideoSink *>().isEmpty(), "the video sink must be destroyed on stop");
    QVERIFY(!engine.peekLatestFrame());

    // Stopping an already stopped engine must stay safe.
    engine.stop();
    QVERIFY(!engine.isRunning());
    QVERIFY(engine.findChildren<QCamera *>().isEmpty());
}

void CaptureEngineTest::repeatedRestartsDoNotAccumulate()
    StreamRequest request = requestFor(cameras.first().id());
    request.width = 1280;
    request.height = 720;
    request.interval = {1, 60};
    CaptureEngine engine;
    std::string error;
    QVideoSink *sink = startForSyntheticFrames(engine, request, &error);
    if (!sink)
        QSKIP("The camera could not be started; the startup failure path is covered separately");

    QSignalSpy formatChanges(&engine, &CaptureEngine::formatChanged);
    const QImage expected(800, 600, QImage::Format_RGB32);
    emit sink->videoFrameChanged(colorFrame(800, 600, 0));
    QTRY_VERIFY_WITH_TIMEOUT(formatChanges.count() >= 1, 1000);

    NegotiatedFormat fmt = engine.format();
    QCOMPARE(fmt.fourcc, V4L2_PIX_FMT_RGB24);
    QCOMPARE(fmt.width, 800u);
    QCOMPARE(fmt.height, 600u);
    QCOMPARE(fmt.bytesPerLine, uint32_t(expected.bytesPerLine()));
    QCOMPARE(fmt.sizeImage, uint32_t(expected.sizeInBytes()));
    QCOMPARE(fmt.interval.num, 1u);
    QCOMPARE(fmt.interval.den, 60u);

    FramePtr frame = engine.peekLatestFrame();
    QVERIFY(frame);
    QCOMPARE(frame->fourcc, V4L2_PIX_FMT_RGB24);
    QCOMPARE(frame->width, 800);
    QCOMPARE(frame->height, 600);
    QCOMPARE(frame->stride, expected.bytesPerLine());
    QCOMPARE(frame->rgb.sizeInBytes(), expected.sizeInBytes());

    formatChanges.clear();
    const QImage changed(1024, 576, QImage::Format_RGB32);
    emit sink->videoFrameChanged(colorFrame(1024, 576, 33334));
    QTRY_VERIFY_WITH_TIMEOUT(formatChanges.count() >= 1, 1000);

    fmt = engine.format();
    QCOMPARE(fmt.fourcc, V4L2_PIX_FMT_RGB24);
    QCOMPARE(fmt.width, 1024u);
    QCOMPARE(fmt.height, 576u);
    QCOMPARE(fmt.bytesPerLine, uint32_t(changed.bytesPerLine()));
    QCOMPARE(fmt.sizeImage, uint32_t(changed.sizeInBytes()));

    frame = engine.peekLatestFrame();
    QVERIFY(frame);
    QCOMPARE(frame->width, 1024);
    QCOMPARE(frame->height, 576);
    QCOMPARE(frame->stride, changed.bytesPerLine());
    engine.stop();
}

// The requested interval stands in until a full measured window is available, then the reported
// interval and live statistics use the measured frame rate.
void CaptureEngineTest::measuresDeliveredFrameRate()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    StreamRequest request = requestFor(cameras.first().id());
    request.interval = {1, 60};
    CaptureEngine engine;
    std::string error;
    QVideoSink *sink = startForSyntheticFrames(engine, request, &error);
    if (!sink)
        QSKIP("The camera could not be started; the startup failure path is covered separately");

    QSignalSpy formatChanges(&engine, &CaptureEngine::formatChanged);
    // A fallback-timestamp frame followed by a synthetic zero timestamp starts a clean window.
    emit sink->videoFrameChanged(colorFrame(640, 480, -1));
    emit sink->videoFrameChanged(colorFrame(640, 480, 0));
    QCOMPARE(engine.format().interval.num, 1u);
    QCOMPARE(engine.format().interval.den, 60u);

    for (int i = 1; i <= 30; ++i)
        emit sink->videoFrameChanged(colorFrame(640, 480, qint64(i) * 33334));

    const NegotiatedFormat fmt = engine.format();
    QVERIFY2(qAbs(fmt.interval.fps() - 30.0) < 0.05,
             qPrintable(QStringLiteral("reported interval fps: %1").arg(fmt.interval.fps())));
    const CaptureStats stats = engine.stats();
    QVERIFY2(qAbs(stats.fps - 30.0) < 0.05,
             qPrintable(QStringLiteral("measured fps: %1").arg(stats.fps)));
    QVERIFY(stats.frames >= 32);
    QVERIFY(formatChanges.count() >= 1);
    engine.stop();
}

void CaptureEngineTest::recordsDeliveredDimensions()
{
    const auto cameras = QMediaDevices::videoInputs();
    if (cameras.isEmpty())
        QSKIP("No Qt Multimedia camera devices are available on this machine");

    CaptureEngine engine;
    for (int cycle = 0; cycle < 3; ++cycle) {
        std::string error;
        if (!engine.start(requestFor(cameras.first().id()), &error))
            QSKIP("The camera could not be started; the startup failure path is covered separately");

        QVERIFY(engine.isRunning());
        QCOMPARE(engine.findChildren<QCamera *>().size(), 1);
        QCOMPARE(engine.findChildren<QMediaCaptureSession *>().size(), 1);
        QCOMPARE(engine.findChildren<QVideoSink *>().size(), 1);

        engine.stop();
        QVERIFY(!engine.isRunning());
        QVERIFY2(engine.findChildren<QCamera *>().isEmpty(), "a restart must not retain a camera");
        QVERIFY2(engine.findChildren<QMediaCaptureSession *>().isEmpty(), "a restart must not retain a capture session");
        QVERIFY2(engine.findChildren<QVideoSink *>().isEmpty(), "a restart must not retain a video sink");
    }
    StreamRequest request = requestFor(cameras.first().id());
    request.width = 1280;
    request.height = 720;
    CaptureEngine engine;
    std::string error;
    QVideoSink *sink = startForSyntheticFrames(engine, request, &error);
    if (!sink)
        QSKIP("The camera could not be started; the startup failure path is covered separately");

    emit sink->videoFrameChanged(colorFrame(801, 601, 0));
    QTRY_VERIFY_WITH_TIMEOUT(engine.peekLatestFrame() != nullptr, 1000);
    const NegotiatedFormat fmt = engine.format();
    const FramePtr latest = engine.peekLatestFrame();
    QVERIFY(latest);
    QCOMPARE(fmt.width, uint32_t(latest->rgb.width()));
    QCOMPARE(fmt.height, uint32_t(latest->rgb.height()));
    QCOMPARE(fmt.width, 801u);
    QCOMPARE(fmt.height, 601u);

    RecordingConfig cfg;
    cfg.mode = RecordingConfig::Mode::Video;
    cfg.codec = Codec::MJPEG;
    cfg.path = QDir::temp().filePath(QStringLiteral("kamkontroller_test_%1.mkv").arg(QCoreApplication::applicationPid())).toStdString();
    cfg.sourceFourcc = fmt.fourcc;
    cfg.width = latest->rgb.width();
    cfg.height = latest->rgb.height();
    cfg.inputFps = 30;
    cfg.quality = 85;

    auto recorder = std::make_shared<Recorder>();
    std::string recordError;
    QVERIFY2(recorder->start(cfg, &recordError), recordError.c_str());
    QCOMPARE(recorder->config().width, 801);
    QCOMPARE(recorder->config().height, 601);
    QSignalSpy finished(recorder.get(), &Recorder::finished);
    engine.setSink(recorder);
    for (int i = 1; i <= 5; ++i)
        emit sink->videoFrameChanged(colorFrame(801, 601, qint64(i) * 33334, qRgb(i * 20, 40, 60)));
    engine.setSink(nullptr);
    recorder->requestStop();
    QTRY_VERIFY_WITH_TIMEOUT(finished.count() >= 1, 5000);
    QVERIFY(finished.first().first().toBool());
    recorder->wait();

    const RecorderStats stats = recorder->stats();
    QCOMPARE(stats.framesWritten, uint64_t(5));
    QCOMPARE(stats.framesSkipped, uint64_t(0));
    const QString path = QString::fromStdString(cfg.path);
    QVERIFY(QFileInfo(path).size() > 0);
    QFile::remove(path);
    engine.stop();
}

QTEST_MAIN(CaptureEngineTest)
#include "captureengine_test.moc"
