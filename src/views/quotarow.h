#pragma once

#include <QString>
#include <QWidget>

#include <memory>

namespace Ui {
class QuotaRow;
}
struct QuotaResetDisplay;
struct QuotaRowState;

class QuotaRowWidget final : public QWidget
{
public:
    struct CompactColumnWidths
    {
        int metric = 0;
        int value = 0;
        int resetTime = 0;
        int countdown = 0;
    };

    explicit QuotaRowWidget(QWidget *parent = nullptr);
    ~QuotaRowWidget() override;

    bool updateQuota(const QuotaRowState &state, bool compact);
    bool updateReset(const QuotaResetDisplay &display);
    int contentMinimumWidth() const;
    CompactColumnWidths compactColumnWidths() const;
    void setCompactColumnWidths(const CompactColumnWidths &widths);

private:
    std::unique_ptr<Ui::QuotaRow> m_ui;
    QString m_color;
};
