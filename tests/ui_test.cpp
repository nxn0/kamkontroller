#include "media/encoder.h"
#include "ui/mainwindow.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest>

class UiTest : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QCoreApplication::setOrganizationName("KamKontrollerTests");
        QCoreApplication::setApplicationName("UiTest");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, m_dir.path());
    }

    void accessibleControls()
    {
        MainWindow window;
        window.show();
        QStringList names;
        for (auto *box : window.findChildren<QComboBox *>())
            names << box->accessibleName();
        for (auto name : {"Camera", "Pixel format", "Resolution", "Frame rate"})
            QVERIFY2(names.contains(name), name);
        auto *interval = window.findChild<QDoubleSpinBox *>();
        QVERIFY(interval);
        QVERIFY(!interval->accessibleName().isEmpty());
        for (auto *label : window.findChildren<QLabel *>())
            if (label->buddy() == interval)
                return;
        QFAIL("Missing timelapse label buddy");
    }

    void photoQuality_data()
    {
        QTest::addColumn<QVariant>("saved");
        QTest::addColumn<int>("expected");
        QTest::newRow("default") << QVariant() << 95;
        QTest::newRow("saved") << QVariant(40) << 40;
        QTest::newRow("too low") << QVariant(-5) << 1;
        QTest::newRow("too high") << QVariant(500) << 100;
        QTest::newRow("not a number") << QVariant("high") << 95;
    }

    // The next photo is encoded with the saved quality.
    void photoQuality()
    {
        QFETCH(QVariant, saved);
        QFETCH(int, expected);
        QTemporaryDir output;
        QSettings().setValue("capture/defaultLocation", output.path());
        QSettings().remove("capture/jpegQuality");
        if (saved.isValid())
            QSettings().setValue("capture/jpegQuality", saved);

        MainWindow window;
        window.enableTestCamera();
        window.show();
        QPushButton *photo = nullptr;
        QPushButton *shutter = nullptr;
        for (auto *button : window.findChildren<QPushButton *>()) {
            if (button->text() == "Photo")
                photo = button;
        }
        QVERIFY(photo);
        photo->click();
        for (auto *button : window.findChildren<QPushButton *>()) {
            if (button->text() == "Take photo")
                shutter = button;
        }
        QVERIFY(shutter);

        auto *status = window.findChild<QLabel *>("status");
        QVERIFY(status);
        // A click before the first test frame only reports an error, so retry until one is accepted.
        bool accepted = false; // QTRY_VERIFY re-evaluates its argument
        QTRY_VERIFY(accepted || (accepted = (status->clear(), shutter->click(), status->text().isEmpty())));
        QVERIFY(QThreadPool::globalInstance()->waitForDone(5000));
        const QDir dir(output.path());
        QCOMPARE(dir.entryList({"*.jpg"}).size(), 1);
        QFile file(dir.filePath(dir.entryList({"*.jpg"}).first()));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QImage reference(16, 16, QImage::Format_RGB32);
        reference.fill(Qt::gray);
        std::vector<uint8_t> jpeg;
        std::string error;
        QVERIFY(kam::encodeJpeg(reference, expected, &jpeg, &error));
        QCOMPARE(quantTables(file.readAll()),
                 quantTables(QByteArray(reinterpret_cast<const char *>(jpeg.data()), qsizetype(jpeg.size()))));
    }

    void photoQualityDialog()
    {
        QSettings().remove("capture/jpegQuality");
        MainWindow window;
        window.show();
        QAction *action = nullptr;
        for (auto *candidate : window.findChildren<QAction *>()) {
            if (candidate->text() == "JPEG photo quality…")
                action = candidate;
        }
        QVERIFY(action);

        int shown = 0;
        auto answer = [&shown](int value, bool accept) {
            QTimer::singleShot(0, [&shown, value, accept] {
                auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                shown = dialog->intValue();
                dialog->setIntValue(value);
                accept ? dialog->accept() : dialog->reject();
            });
        };
        answer(60, true);
        action->trigger();
        QCOMPARE(shown, 95);
        QCOMPARE(QSettings().value("capture/jpegQuality").toInt(), 60);
        answer(20, false);
        action->trigger();
        QCOMPARE(shown, 60);
        QCOMPARE(QSettings().value("capture/jpegQuality").toInt(), 60);
    }

private:
    // The DQT segments depend only on the encoder quality, not on the picture.
    static QByteArray quantTables(const QByteArray &jpeg)
    {
        QByteArray tables;
        for (qsizetype i = 2; i + 4 <= jpeg.size() && uchar(jpeg[i + 1]) != 0xda;) {
            const qsizetype length = 2 + (uchar(jpeg[i + 2]) << 8 | uchar(jpeg[i + 3]));
            if (uchar(jpeg[i + 1]) == 0xdb)
                tables += jpeg.mid(i, length);
            i += length;
        }
        return tables;
    }

    QTemporaryDir m_dir;
};

QTEST_MAIN(UiTest)
#include "ui_test.moc"
