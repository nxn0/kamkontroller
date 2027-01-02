#include "ui/mainwindow.h"

#include <QAction>
#include <algorithm>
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

    void openFolderPreference()
    {
        for (bool expected : {false, true}) {
            MainWindow window;
            window.show();
            auto actions = window.findChildren<QAction *>();
            auto it = std::find_if(actions.begin(), actions.end(), [](QAction *action) {
                return action->text() == "Open output folder after capture";
            });
            QVERIFY(it != actions.end());
            QCOMPARE((*it)->isChecked(), expected);
            (*it)->trigger();
            QCOMPARE(QSettings().value("capture/openFolder").toBool(), !expected);
        }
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
