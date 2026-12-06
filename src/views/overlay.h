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
class QDialog;
class QuotaRowWidget;
class QuotaViewModel;
struct QuotaViewState;

class Overlay final : public QWidget
{
public:
    explicit Overlay(QuotaViewModel &viewModel);
    ~Overlay() override;

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void moveEvent(QMoveEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class ViewMode { Compact, Standard, Details };

    void initTray();
    void restoreWindowPlacement();
    void saveWindowPlacement();
    void keepOnScreen();
    void fitCard();
    int &preferredHeight();
    void updateCompactColumns();
    void updateViewMode();
    void updateQuotaView();
    void updatePoolPicker(const QuotaViewState &state);
    void updateCountdowns();
    void updateResetForecast();
    void showResetRadar();

private:
    static constexpr int CompactMinWidth = 240;
    static constexpr int ExpandedMinWidth = 290;
    static constexpr int DefaultWidth = 280;

    std::unique_ptr<Ui::Overlay> m_ui;
    QDialog *m_resetRadarDialog = nullptr;
    QuotaViewModel &m_viewModel;
    QList<QuotaRowWidget *> m_rows;
    QSettings m_settings;
    QSystemTrayIcon m_tray{this};
    QTimer m_saveGeometryTimer;
    int m_preferredWidth = DefaultWidth;
    int m_compactHeight = 0;
    int m_standardHeight = 0;
    int m_detailsHeight = 0;
    QPoint m_dragStart;
    QSize m_dragSize;
    bool m_placementReady = false;
    bool m_resizing = false;
    ViewMode m_viewMode = ViewMode::Compact;
};
