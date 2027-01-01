#include "core/platform_fourcc.h"
#include "media/recorder.h"
#include "ui/mainwindow.h"

#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QImage>
#include <QSettings>
#include <QSignalSpy>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

using namespace kam;

namespace {

struct MkvInspection
{
    bool hasDefaultDuration = false;
    uint64_t defaultDurationNs = 0;
    bool hasDuration = false;
    double durationMs = 0.0;
    std::vector<int64_t> blockTimestampsMs;
};

bool readElementId(const QByteArray &data, int &pos, uint32_t &id)
{
    if (pos >= data.size())
        return false;
    const uint8_t first = uint8_t(data[pos]);
    if (first == 0)
        return false;
    int len = 1;
    uint8_t mask = 0x80;
    while (len <= 4 && (first & mask) == 0) {
        mask >>= 1;
        ++len;
    }
    if (len > 4 || pos + len > data.size())
        return false;
    uint32_t value = 0;
    for (int i = 0; i < len; ++i)
        value = (value << 8) | uint8_t(data[pos + i]);
    pos += len;
    id = value;
    return true;
}

bool readVintSize(const QByteArray &data, int &pos, uint64_t &size)
{
    if (pos >= data.size())
        return false;
    const uint8_t first = uint8_t(data[pos]);
    if (first == 0)
        return false;
    int len = 1;
    uint8_t mask = 0x80;
    while (len <= 8 && (first & mask) == 0) {
        mask >>= 1;
        ++len;
    }
    if (len > 8 || pos + len > data.size())
        return false;
    uint64_t value = first & (mask - 1);
    for (int i = 1; i < len; ++i)
        value = (value << 8) | uint8_t(data[pos + i]);
    pos += len;
    size = value;
    return true;
}

uint64_t readBigEndianUint(const QByteArray &data, int pos, int len)
{
    uint64_t v = 0;
    for (int i = 0; i < len; ++i)
        v = (v << 8) | uint8_t(data[pos + i]);
    return v;
}

void parseMkvRange(const QByteArray &data, int start, int end, int64_t clusterTs, MkvInspection &out)
{
    int pos = start;
    while (pos < end) {
        uint32_t id = 0;
        uint64_t size = 0;
        if (!readElementId(data, pos, id) || !readVintSize(data, pos, size))
            return;
        const int payloadStart = pos;
        const int payloadEnd = (size > uint64_t(end - payloadStart)) ? end : payloadStart + int(size);
        switch (id) {
        case 0x18538067u: // Segment
        case 0x1549A966u: // Info
        case 0x1654AE6Bu: // Tracks
        case 0xAEu:       // TrackEntry
            parseMkvRange(data, payloadStart, payloadEnd, clusterTs, out);
            break;
        case 0x1F43B675u: // Cluster
            parseMkvRange(data, payloadStart, payloadEnd, 0, out);
            break;
        case 0xE7u: // Cluster Timestamp
            clusterTs = int64_t(readBigEndianUint(data, payloadStart, payloadEnd - payloadStart));
            break;
        case 0x23E383u: // DefaultDuration
            out.hasDefaultDuration = true;
            out.defaultDurationNs = readBigEndianUint(data, payloadStart, payloadEnd - payloadStart);
            break;
        case 0x4489u: // Duration (float64)
            if (payloadEnd - payloadStart == 8) {
                const uint64_t bits = readBigEndianUint(data, payloadStart, 8);
                double d = 0.0;
                std::memcpy(&d, &bits, sizeof d);
                out.hasDuration = true;
                out.durationMs = d;
            }
            break;
        case 0xA3u: // SimpleBlock
            if (payloadEnd - payloadStart >= 4) {
                int blockPos = payloadStart;
                uint64_t trackNum = 0;
                if (readVintSize(data, blockPos, trackNum) && blockPos + 3 <= payloadEnd) {
                    const int16_t rel = int16_t((uint16_t(uint8_t(data[blockPos])) << 8)
                                                | uint16_t(uint8_t(data[blockPos + 1])));
                    out.blockTimestampsMs.push_back(clusterTs + rel);
                }
            }
            break;
        default:
            break;
        }
        pos = payloadEnd;
    }
}

MkvInspection inspectMkv(const QString &path)
{
    QFile f(path);
    MkvInspection out;
    if (!f.open(QIODevice::ReadOnly))
        return out;
    const QByteArray data = f.readAll();
    parseMkvRange(data, 0, data.size(), 0, out);
    return out;
}

FramePtr makeSyntheticFrame(uint32_t seq, int64_t tsUs)
{
    auto frame = std::make_shared<Frame>();
    frame->sequence = seq;
    frame->timestampUs = tsUs;
    frame->width = 320;
    frame->height = 240;
    frame->fourcc = V4L2_PIX_FMT_RGB24;
    frame->rgb = QImage(320, 240, QImage::Format_RGB32);
    frame->rgb.fill(QColor::fromHsv(int((seq * 40) % 360), 180, 210));
    return frame;
}

bool recordTimelapseFrames(const QString &path, Codec codec, double outputFps, int frameCount,
                           double *effectiveFpsOut = nullptr)
{
    RecordingConfig cfg;
    cfg.mode = RecordingConfig::Mode::Timelapse;
    cfg.codec = codec;
    cfg.path = path.toStdString();
    cfg.sourceFourcc = V4L2_PIX_FMT_RGB24;
    cfg.width = 320;
    cfg.height = 240;
    cfg.inputFps = 30.0;
    cfg.quality = codec == Codec::H264 ? 23 : 85;
    cfg.timelapseIntervalSec = 1.0;
    cfg.timelapseOutputFps = outputFps;

    Recorder recorder;
    std::string err;
    if (!recorder.start(cfg, &err))
        return false;
    if (effectiveFpsOut)
        *effectiveFpsOut = recorder.config().timelapseOutputFps;

    QSignalSpy finished(&recorder, &Recorder::finished);
    for (int i = 0; i < frameCount; ++i) {
        const int64_t tsUs = int64_t(i) * 1'000'000;
        if (recorder.wantsFrame(tsUs))
            recorder.pushFrame(makeSyntheticFrame(uint32_t(i), tsUs));
    }
    recorder.requestStop();
    recorder.wait();
    QCoreApplication::processEvents();
    return finished.count() == 1 && finished.at(0).at(0).toBool();
}

} // namespace

class TimelapseTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase();
    void sanitizesPlaybackFps();
    void recordsTimelapseAtDefaultAndCustomFps();
    void uiPersistsValidatesAndAppliesPlaybackFps();

private:
    QTemporaryDir m_settingsDir;
};

void TimelapseTest::initTestCase()
{
    QVERIFY(m_settingsDir.isValid());
    QCoreApplication::setOrganizationName(QStringLiteral("KamKontrollerTest"));
    QCoreApplication::setApplicationName(QStringLiteral("TimelapseTest"));
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_settingsDir.path());
}

void TimelapseTest::sanitizesPlaybackFps()
{
    const RecordingConfig defaults;
    QCOMPARE(defaults.timelapseOutputFps, 24.0);

    QCOMPARE(sanitizeTimelapseOutputFps(24.0), 24.0);
    QCOMPARE(sanitizeTimelapseOutputFps(1.0), 1.0);
    QCOMPARE(sanitizeTimelapseOutputFps(12.0), 12.0);
    QCOMPARE(sanitizeTimelapseOutputFps(60.0), 60.0);
    QCOMPARE(sanitizeTimelapseOutputFps(120.0), 120.0);

    // Non-positive and non-finite inputs fall back to the 24 fps default.
    QCOMPARE(sanitizeTimelapseOutputFps(0.0), 24.0);
    QCOMPARE(sanitizeTimelapseOutputFps(-10.0), 24.0);
    QCOMPARE(sanitizeTimelapseOutputFps(std::numeric_limits<double>::quiet_NaN()), 24.0);
    QCOMPARE(sanitizeTimelapseOutputFps(std::numeric_limits<double>::infinity()), 24.0);
    QCOMPARE(sanitizeTimelapseOutputFps(-std::numeric_limits<double>::infinity()), 24.0);

    // Positive values outside practical bounds clamp to [1, 120].
    QCOMPARE(sanitizeTimelapseOutputFps(0.25), 1.0);
    QCOMPARE(sanitizeTimelapseOutputFps(500.0), 120.0);
}

void TimelapseTest::recordsTimelapseAtDefaultAndCustomFps()
{
    QTemporaryDir outDir;
    QVERIFY(outDir.isValid());

    // Default 24 fps remains unchanged.
    const QString path24 = outDir.filePath(QStringLiteral("tl_24.mkv"));
    double effective = 0.0;
    QVERIFY(recordTimelapseFrames(path24, Codec::MJPEG, kDefaultTimelapseOutputFps, 5, &effective));
    QCOMPARE(effective, 24.0);
    const MkvInspection mkv24 = inspectMkv(path24);
    QVERIFY(mkv24.hasDefaultDuration);
    QCOMPARE(mkv24.defaultDurationNs, uint64_t(std::llround(1e9 / 24.0)));
    QCOMPARE(mkv24.blockTimestampsMs, (std::vector<int64_t> {0, 42, 83, 125, 167}));
    QVERIFY(mkv24.hasDuration);
    QCOMPARE(mkv24.durationMs, 209.0);

    // Slower playback rate (10 fps) spaces frames 100 ms apart and extends duration.
    const QString path10 = outDir.filePath(QStringLiteral("tl_10.mkv"));
    QVERIFY(recordTimelapseFrames(path10, Codec::MJPEG, 10.0, 5, &effective));
    QCOMPARE(effective, 10.0);
    const MkvInspection mkv10 = inspectMkv(path10);
    QVERIFY(mkv10.hasDefaultDuration);
    QCOMPARE(mkv10.defaultDurationNs, uint64_t(100'000'000));
    QCOMPARE(mkv10.blockTimestampsMs, (std::vector<int64_t> {0, 100, 200, 300, 400}));
    QVERIFY(mkv10.hasDuration);
    QCOMPARE(mkv10.durationMs, 500.0);

    // Faster playback rate (60 fps) compresses timestamps and shortens duration.
    const QString path60 = outDir.filePath(QStringLiteral("tl_60.mkv"));
    QVERIFY(recordTimelapseFrames(path60, Codec::MJPEG, 60.0, 5, &effective));
    QCOMPARE(effective, 60.0);
    const MkvInspection mkv60 = inspectMkv(path60);
    QVERIFY(mkv60.hasDefaultDuration);
    QCOMPARE(mkv60.defaultDurationNs, uint64_t(std::llround(1e9 / 60.0)));
    QCOMPARE(mkv60.blockTimestampsMs, (std::vector<int64_t> {0, 17, 33, 50, 67}));
    QVERIFY(mkv60.hasDuration);
    QCOMPARE(mkv60.durationMs, 84.0);

    // Invalid rate passed directly to Recorder falls back cleanly to 24 fps.
    const QString pathInvalid = outDir.filePath(QStringLiteral("tl_invalid.mkv"));
    QVERIFY(recordTimelapseFrames(pathInvalid, Codec::MJPEG, 0.0, 5, &effective));
    QCOMPARE(effective, 24.0);
    const MkvInspection mkvInvalid = inspectMkv(pathInvalid);
    QCOMPARE(mkvInvalid.defaultDurationNs, mkv24.defaultDurationNs);
    QCOMPARE(mkvInvalid.blockTimestampsMs, mkv24.blockTimestampsMs);

    if (h264Available()) {
        const QString pathH264 = outDir.filePath(QStringLiteral("tl_h264_15.mkv"));
        QVERIFY(recordTimelapseFrames(pathH264, Codec::H264, 15.0, 5, &effective));
        QCOMPARE(effective, 15.0);
        const MkvInspection mkvH264 = inspectMkv(pathH264);
        QVERIFY(mkvH264.hasDefaultDuration);
        QCOMPARE(mkvH264.defaultDurationNs, uint64_t(std::llround(1e9 / 15.0)));
        QCOMPARE(mkvH264.blockTimestampsMs.size(), size_t(5));
    }
}

void TimelapseTest::uiPersistsValidatesAndAppliesPlaybackFps()
{
    QSettings().clear();
    QSettings().sync();

    QTemporaryDir captureDir;
    QVERIFY(captureDir.isValid());
    QSettings().setValue(QStringLiteral("capture/defaultLocation"), captureDir.path());
    QSettings().sync();

    // Launch 1: default value is 24 fps, tooltips explain playback speed, and changes persist.
    {
        MainWindow window;
        auto *fpsSpin = window.findChild<QSpinBox *>(QStringLiteral("timelapseOutputFps"));
        auto *intervalSpin = window.findChild<QDoubleSpinBox *>(QStringLiteral("timelapseInterval"));
        auto *intervalBox = window.findChild<QWidget *>(QStringLiteral("intervalBox"));
        QVERIFY(fpsSpin != nullptr);
        QVERIFY(intervalSpin != nullptr);
        QVERIFY(intervalBox != nullptr);

        QCOMPARE(fpsSpin->value(), 24);
        QCOMPARE(fpsSpin->minimum(), 1);
        QCOMPARE(fpsSpin->maximum(), 120);
        QVERIFY(intervalBox->isHidden()); // default mode is Video

        QVERIFY(fpsSpin->toolTip().contains(QStringLiteral("24 fps")));
        QVERIFY(fpsSpin->toolTip().contains(QStringLiteral("24.0x")));
        QVERIFY(intervalSpin->toolTip().contains(QStringLiteral("24 fps")));
        QVERIFY(intervalSpin->toolTip().contains(QStringLiteral("24.0x")));

        const auto modeButtons = window.findChildren<QAbstractButton *>(QStringLiteral("modeButton"));
        QCOMPARE(modeButtons.size(), 3);
        modeButtons[2]->click(); // Timelapse
        QVERIFY(!intervalBox->isHidden());

        fpsSpin->setValue(12);
        QCOMPARE(QSettings().value(QStringLiteral("timelapse/outputFps")).toInt(), 12);
        QVERIFY(fpsSpin->toolTip().contains(QStringLiteral("12.0x")));
        QVERIFY(intervalSpin->toolTip().contains(QStringLiteral("12 fps")));
    }

    // Launch 2: persisted 12 fps is restored, locked while recording, and written to the MKV.
    {
        MainWindow window;
        auto *fpsSpin = window.findChild<QSpinBox *>(QStringLiteral("timelapseOutputFps"));
        auto *captureButton = window.findChild<QAbstractButton *>(QStringLiteral("captureButton"));
        QVERIFY(fpsSpin != nullptr);
        QVERIFY(captureButton != nullptr);
        QCOMPARE(fpsSpin->value(), 12);

        window.enableTestCamera();
        window.show();
        QTest::qWait(200); // allow scanDevices() + initial synthetic test frames

        captureButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(!fpsSpin->isEnabled(), 2000);
        QTest::qWait(450); // capture several timelapse frames at 0.1 s interval
        captureButton->click();
        QTRY_VERIFY_WITH_TIMEOUT(fpsSpin->isEnabled(), 3000);

        const QStringList files = QDir(captureDir.path()).entryList({QStringLiteral("kamkontroller_*.mkv")}, QDir::Files);
        QCOMPARE(files.size(), 1);
        const MkvInspection mkv = inspectMkv(QDir(captureDir.path()).filePath(files.first()));
        QVERIFY(mkv.hasDefaultDuration);
        QCOMPARE(mkv.defaultDurationNs, uint64_t(std::llround(1e9 / 12.0)));
        QVERIFY(mkv.blockTimestampsMs.size() >= 2);
    }

    // Corrupted or out-of-range persisted values are sanitized cleanly on launch.
    const std::vector<std::pair<QVariant, int>> cases {
        {QStringLiteral("invalid"), 24},
        {0, 24},
        {-15, 24},
        {999, 120},
    };
    for (const auto &[raw, expected] : cases) {
        QSettings().setValue(QStringLiteral("timelapse/outputFps"), raw);
        QSettings().sync();
        MainWindow window;
        auto *fpsSpin = window.findChild<QSpinBox *>(QStringLiteral("timelapseOutputFps"));
        QVERIFY(fpsSpin != nullptr);
        QCOMPARE(fpsSpin->value(), expected);
    }
}

QTEST_MAIN(TimelapseTest)
#include "timelapse_test.moc"
