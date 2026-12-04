#pragma once

#include <QString>
#include <QWidget>

#include <memory>

namespace Ui {
class QuotaRow;
}
struct QuotaRowState;

class QuotaRowWidget final : public QWidget
{
public:
    explicit QuotaRowWidget(QWidget *parent = nullptr);
    ~QuotaRowWidget() override;

    bool updateQuota(const QuotaRowState &state);
    void updateCountdown(const QString &text);

private:
    std::unique_ptr<Ui::QuotaRow> m_ui;
    QString m_color;
};
