#include "core/log.h"
#include "ui/mainwindow.h"

#include <QAbstractButton>
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QScreen>
#include <QSocketNotifier>
#include <QTimer>

#include <charconv>
#include <cstdio>
#include <limits>
#include <string_view>

#ifdef __linux__
#include <csignal>
#include <sys/signalfd.h>
#include <unistd.h>
#endif

// Leave room for the startup and shutdown delays in the millisecond timer.
static constexpr int maxSeconds = (std::numeric_limits<int>::max() - 1500 - 2500) / 1000;

static bool parseAutoCapture(std::string_view spec, int &seconds)
{
    const auto colon = spec.find(':');
    const auto mode = spec.substr(0, colon);
    if (mode != "video" && mode != "photo" && mode != "timelapse")
        return false;
    if (colon == std::string_view::npos) {
        seconds = 3;
        return true;
    }

    const auto duration = spec.substr(colon + 1);
    const auto end = duration.data() + duration.size();
    const auto result = std::from_chars(duration.data(), end, seconds);
    return result.ec == std::errc{} && result.ptr == end && seconds > 0 && seconds <= maxSeconds;
}

int main(int argc, char *argv[])
{
#ifdef __linux__
    // Turn SIGINT/SIGTERM/SIGHUP into an event-loop event so an active recording is finalised
    // instead of being cut off (logout sends SIGTERM). The signals are blocked before Qt starts
    // any threads, so every thread inherits the mask and only the signalfd receives them.
    sigset_t quitSignals;
    sigemptyset(&quitSignals);
    sigaddset(&quitSignals, SIGINT);
    sigaddset(&quitSignals, SIGTERM);
    sigaddset(&quitSignals, SIGHUP);
    pthread_sigmask(SIG_BLOCK, &quitSignals, nullptr);
    const int signalFd = signalfd(-1, &quitSignals, SFD_CLOEXEC | SFD_NONBLOCK);
#endif

    QApplication application(argc, argv);
    application.setApplicationName("KamKontroller");
    application.setOrganizationName("KamKontroller");
    application.setApplicationVersion(QStringLiteral("2.0"));

    QCommandLineParser parser;
    parser.setApplicationDescription("Cross-platform camera console");
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption debug({"d", "debug"}, "Open the debug console at startup and enable verbose logging.");
    QCommandLineOption verbose("verbose", "Verbose logging to stderr.");
    QCommandLineOption controls("controls", "Open the camera controls panel at startup.");
    QCommandLineOption testCamera("test-camera", "Use a deterministic generated camera (testing).");
    QCommandLineOption screenshot("screenshot", "Save a screenshot of the main window to <file> and exit (testing).", "file");
    QCommandLineOption delay("screenshot-delay", "Milliseconds to wait before --screenshot (default 2500).", "ms", "2500");
    QCommandLineOption autoCapture("auto",
        "Testing: after startup, click the capture button in <mode> (video|photo|timelapse), stop after <seconds>, "
        "then quit. Defaults to 3 seconds. Combine with --screenshot to grab the window mid-capture.", "mode[:seconds]");
    parser.addOptions({debug, verbose, controls, testCamera, screenshot, delay, autoCapture});
    parser.process(application);

    const QString captureSpec = parser.value(autoCapture);
    int seconds = 0;
    if (parser.isSet(autoCapture) && !parseAutoCapture(captureSpec.toStdString(), seconds)) {
        std::fprintf(stderr, "Invalid --auto: use video, photo or timelapse, optionally followed by "
                             ":SECONDS (a whole number from 1 to %d). Example: --auto video:3\n", maxSeconds);
        return 2;
    }

    const bool debugMode = parser.isSet(debug) || qEnvironmentVariableIsSet("KAM_DEBUG");
    kam::LogBus::install(debugMode || parser.isSet(verbose));
    qCInfo(lcUi, "KamKontroller %s starting (Qt %s, platform %s)", "2.0", qVersion(),
           qPrintable(QGuiApplication::platformName()));

    MainWindow window;
    if (parser.isSet(testCamera))
        window.enableTestCamera();
    window.show();

#ifdef __linux__
    if (signalFd >= 0) {
        auto *notifier = new QSocketNotifier(signalFd, QSocketNotifier::Read, &window);
        QObject::connect(notifier, &QSocketNotifier::activated, &window, [&window, signalFd] {
            signalfd_siginfo info {};
            if (read(signalFd, &info, sizeof info) == sizeof info)
                qCInfo(lcUi, "received %s, shutting down", strsignal(int(info.ssi_signo)));
            window.close();          // closeEvent finalises any recording
            QApplication::quit();
        });
    }
#endif
    if (debugMode)
        window.showDebugWindow();
    if (parser.isSet(controls))
        QTimer::singleShot(0, &window, [&window] { window.setControlsVisible(true); });

    if (parser.isSet(autoCapture)) {
        // Drives the real widgets so the exact user code path is exercised.
        const QString mode = captureSpec.section(':', 0, 0);
        const int modeIndex = mode == "photo" ? 1 : (mode == "timelapse" ? 2 : 0);
        auto button = [&window](const char *name, int index) -> QAbstractButton * {
            const auto list = window.findChildren<QAbstractButton *>(QString::fromLatin1(name));
            return index < list.size() ? list[index] : nullptr;
        };
        QTimer::singleShot(1500, &window, [=] {
            if (auto *m = button("modeButton", modeIndex))
                m->click();
            if (auto *c = button("captureButton", 0))
                c->click();
            qCInfo(lcUi, "--auto: started %s", qPrintable(mode));
        });
        if (modeIndex != 1)
            QTimer::singleShot(1500 + seconds * 1000, &window, [=] {
                if (auto *c = button("captureButton", 0))
                    c->click();
                qCInfo(lcUi, "--auto: stop clicked");
            });
        const int quitAfter = std::max(1500 + seconds * 1000 + 2500, parser.value(delay).toInt() + 500);
        QTimer::singleShot(quitAfter, &window, [] { QApplication::exit(0); });
    }

    if (parser.isSet(screenshot)) {
        const QString file = parser.value(screenshot);
        // With --auto the capture sequence decides when to quit.
        const bool autoRunning = parser.isSet(autoCapture);
        QTimer::singleShot(parser.value(delay).toInt(), &window, [&window, file, autoRunning] {
            bool ok = window.grab().save(file);
            // Also capture any visible tool windows (debug console) next to the main shot.
            for (QWidget *top : QApplication::topLevelWidgets()) {
                if (top != &window && top->isVisible() && !top->objectName().isEmpty()) {
                    const QString extra = QFileInfo(file).path() + '/' + QFileInfo(file).completeBaseName() + '-'
                        + top->objectName() + ".png";
                    ok = top->grab().save(extra) && ok;
                }
            }
            qCInfo(lcUi, "screenshot %s: %s", ok ? "saved" : "FAILED", qPrintable(file));
            if (!ok || !autoRunning)
                QApplication::exit(ok ? 0 : 1);
        });
    }
    return application.exec();
}
