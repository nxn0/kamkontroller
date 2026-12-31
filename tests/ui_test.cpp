#include "ui/mainwindow.h"

#include <QAction>
#include <algorithm>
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

private:
    QTemporaryDir m_dir;
};

QTEST_MAIN(UiTest)
#include "ui_test.moc"
