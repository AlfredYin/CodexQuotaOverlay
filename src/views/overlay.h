#pragma once

#include <QList>
#include <QSettings>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QWidget>

#include <memory>

namespace Ui {
class Overlay;
}
class QuotaRowWidget;
class QuotaViewModel;
struct QuotaViewState;

class Overlay final : public QWidget
{
public:
    explicit Overlay(QuotaViewModel &viewModel);
    ~Overlay() override;

protected:
    void moveEvent(QMoveEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void initTray();
    void restoreWindowPlacement();
    void saveWindowPlacement();
    void keepOnScreen();
    void fitCard();
    void updateExpandedView();
    void updateQuotaView();
    void updatePoolPicker(const QuotaViewState &state);
    void updateCountdowns();

private:
    static constexpr int MinWidth = 290;

    std::unique_ptr<Ui::Overlay> m_ui;
    QuotaViewModel &m_viewModel;
    QList<QuotaRowWidget *> m_rows;
    QSettings m_settings;
    QSystemTrayIcon m_tray{this};
    QTimer m_saveGeometryTimer;
    int m_preferredWidth = 328;
    int m_compactHeight = 0;
    int m_expandedHeight = 0;
    QPoint m_dragStart;
    QSize m_dragSize;
    bool m_placementReady = false;
    bool m_resizing = false;
    bool m_expanded = false;
};
