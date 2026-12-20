// Inject a fixed gesture only into the disposable compositor made by kwin-smoke.
// This executable and its test-only .desktop file are never installed.
#include <KWayland/Client/connection_thread.h>
#include <KWayland/Client/fakeinput.h>
#include <KWayland/Client/registry.h>
#include <QGuiApplication>
#include <QTimer>
#include <linux/input-event-codes.h>

int main(int argc, char** argv) {
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (argc != 2 || runtime.isEmpty() || runtime != qEnvironmentVariable("KOL_QUEUE_TEST") ||
        qEnvironmentVariable("WAYLAND_DISPLAY") != "kol-virtual" ||
        qEnvironmentVariableIsSet("WAYLAND_SOCKET") || qEnvironmentVariableIsSet("DISPLAY"))
        return 1;
    QGuiApplication app(argc, argv);
    if (app.applicationDirPath() != runtime || app.platformName() != "wayland")
        return 1;
    using namespace KWayland::Client;
    auto* connection = ConnectionThread::fromApplication(&app);
    if (!connection)
        return 1;
    Registry registry;
    QObject::connect(&registry, &Registry::fakeInputAnnounced, &app, [&](quint32 name, quint32 version) {
        auto* input = registry.createFakeInput(name, version, &registry);
        input->authenticate("Kol isolated input test", "Select a fixture");
        // The virtual seat starts without physical input. Let clients bind
        // pointer and keyboard after KWin announces the new capabilities.
        const bool second = app.arguments().at(1).endsWith("-second");
        input->requestPointerMoveAbsolute({second ? 850. : 50., 100});
        QTimer::singleShot(200, input, [&, input] {
            const auto action = app.arguments().at(1);
            if (action == "activate-second") {
                input->requestPointerButtonClick(Qt::LeftButton);
            } else if (action == "select-second") {
                input->requestPointerMoveAbsolute({900, 180});
                input->requestPointerButtonPress(Qt::LeftButton);
                input->requestPointerMoveAbsolute({1000, 260});
                input->requestPointerButtonRelease(Qt::LeftButton);
            } else if (action == "select") {
                input->requestPointerMoveAbsolute({100, 300});
                input->requestPointerButtonPress(Qt::LeftButton);
                input->requestPointerMoveAbsolute({200, 380});
                input->requestPointerButtonRelease(Qt::LeftButton);
            } else if (action == "escape") {
                input->requestKeyboardKeyPress(KEY_ESC);
                input->requestKeyboardKeyRelease(KEY_ESC);
            } else if (action == "skip") {
                input->requestPointerMoveAbsolute({484, 546});
                QTimer::singleShot(300, input,
                                   [input] { input->requestPointerButtonClick(Qt::LeftButton); });
            } else {
                app.exit(2);
                return;
            }
            QTimer::singleShot(450, &app, &QCoreApplication::quit);
        });
    });
    registry.create(connection);
    registry.setup();
    QTimer::singleShot(2200, &app, [&] { app.exit(3); });
    return app.exec();
}
