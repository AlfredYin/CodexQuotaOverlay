#include "services/codexappserver.h"
#include "services/resetforecastservice.h"
#include "viewmodels/quotaviewmodel.h"
#include "views/overlay.h"

#include <QApplication>
#include <QSystemTrayIcon>
#include <QTimer>

int main(int argc, char *argv[])
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif
    QApplication app(argc, argv);
    app.setOrganizationName("LocalTools");
    app.setApplicationName("CodexQuotaOverlay");
    app.setQuitOnLastWindowClosed(!QSystemTrayIcon::isSystemTrayAvailable());

    CodexAppServer server;
    ResetForecastService forecast;
    QuotaViewModel viewModel(server, forecast);
    Overlay overlay(viewModel);
    overlay.show();
    QTimer::singleShot(0, &viewModel, &QuotaViewModel::refresh);
    return app.exec();
}
