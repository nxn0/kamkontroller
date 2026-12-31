#include "ui/mainwindow.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QSettings>
#include <QTemporaryDir>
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

private:
    QTemporaryDir m_dir;
};

QTEST_MAIN(UiTest)
#include "ui_test.moc"
