// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <QDialog>
#include <QList>
#include <QPair>

class QListWidget;
class QPushButton;

// The order calculated fields are worked out in, as Acrobat's "Set Field Calculation
// Order": a total has to come after the subtotals it adds up, or it adds up old values.
class CalculationOrderDialog : public QDialog
{
    Q_OBJECT
public:
    // `fields`: each calculated field's id and name, in the current order.
    explicit CalculationOrderDialog(const QList<QPair<int, QString>> &fields, QWidget *parent = nullptr);

    // The ids, in the order chosen.
    QList<int> order() const;

    QListWidget *list() const { return m_list; }
    QPushButton *upButton() const { return m_up; }
    QPushButton *downButton() const { return m_down; }

private:
    void move(int by);
    void updateButtons();

    QListWidget *m_list;
    QPushButton *m_up;
    QPushButton *m_down;
};
