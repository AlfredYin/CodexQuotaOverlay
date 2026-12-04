#include "quotarow.h"
#include "ui_quotarow.h"
#include "viewmodels/quotaviewmodel.h"

QuotaRowWidget::QuotaRowWidget(QWidget *parent)
    : QWidget(parent), m_ui(std::make_unique<Ui::QuotaRow>())
{
    m_ui->setupUi(this);
}

QuotaRowWidget::~QuotaRowWidget() = default;

bool QuotaRowWidget::updateQuota(const QuotaRowState &state)
{
    const bool titleChanged = m_ui->metric->text() != state.title;
    if (titleChanged) {
        m_ui->metric->setText(state.title);
        m_ui->progress->setAccessibleName(state.title);
    }
    if (m_ui->value->text() != state.percent)
        m_ui->value->setText(state.percent);
    if (m_ui->progress->value() != state.progress)
        m_ui->progress->setValue(state.progress);
    if (m_color != state.color) {
        m_ui->value->setStyleSheet(
            QStringLiteral("color:%1;font-size:11pt;font-weight:600;").arg(state.color));
        m_ui->progress->setStyleSheet(
            QStringLiteral("QProgressBar::chunk{background:%1;border-radius:3px;}").arg(state.color));
        m_color = state.color;
    }
    updateCountdown(state.countdown);
    return titleChanged;
}

void QuotaRowWidget::updateCountdown(const QString &text)
{
    if (m_ui->countdown->text() != text)
        m_ui->countdown->setText(text);
}
