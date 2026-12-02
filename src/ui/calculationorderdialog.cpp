// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "calculationorderdialog.h"

#include <KLocalizedString>

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;

CalculationOrderDialog::CalculationOrderDialog(const QList<QPair<int, QString>> &fields, QWidget *parent)
    : QDialog(parent)
{
    setWindowTitle(i18nc("@title:window", "Calculation Order"));
    auto *layout = new QVBoxLayout(this);
    auto *label = new QLabel(i18nc("@info", "Calculated fields are worked out from the top down. Put a field after the fields it uses."));
    label->setWordWrap(true);
    layout->addWidget(label);

    auto *row = new QHBoxLayout;
    m_list = new QListWidget;
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    for (const auto &[id, name] : fields) {
        auto *item = new QListWidgetItem(name, m_list);
        item->setData(Qt::UserRole, id);
    }
    row->addWidget(m_list, 1);
    auto *buttons = new QVBoxLayout;
    m_up = new QPushButton(QIcon::fromTheme(u"go-up"_s), i18nc("@action:button", "Move Up"));
    m_down = new QPushButton(QIcon::fromTheme(u"go-down"_s), i18nc("@action:button", "Move Down"));
    buttons->addWidget(m_up);
    buttons->addWidget(m_down);
    buttons->addStretch();
    row->addLayout(buttons);
    layout->addLayout(row);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    layout->addWidget(box);

    connect(m_up, &QPushButton::clicked, this, [this] {
        move(-1);
    });
    connect(m_down, &QPushButton::clicked, this, [this] {
        move(1);
    });
    connect(m_list, &QListWidget::currentRowChanged, this, &CalculationOrderDialog::updateButtons);
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, &CalculationOrderDialog::updateButtons);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    if (m_list->count() > 0)
        m_list->setCurrentRow(0);
    updateButtons();
}

QList<int> CalculationOrderDialog::order() const
{
    QList<int> out;
    for (int i = 0; i < m_list->count(); ++i)
        out << m_list->item(i)->data(Qt::UserRole).toInt();
    return out;
}

void CalculationOrderDialog::move(int by)
{
    const int from = m_list->currentRow();
    const int to = from + by;
    if (from < 0 || to < 0 || to >= m_list->count())
        return;
    QListWidgetItem *item = m_list->takeItem(from);
    m_list->insertItem(to, item);
    m_list->setCurrentRow(to);
}

void CalculationOrderDialog::updateButtons()
{
    const int row = m_list->currentRow();
    m_up->setEnabled(row > 0);
    m_down->setEnabled(row >= 0 && row + 1 < m_list->count());
}
