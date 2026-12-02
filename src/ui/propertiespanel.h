// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"

#include <QWidget>

class KMessageWidget;
class PageView;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QGroupBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QSpinBox;
class QStackedWidget;

// The selected field's properties: its name and flags, and by kind its format, checks,
// calculation, list items or export value. Every change is one undo step on the view.
class KColorButton;
class PropertiesPanel : public QWidget
{
    Q_OBJECT
public:
    explicit PropertiesPanel(PageView *view, QWidget *parent = nullptr);

    // Shows the view's selected field again (or the hint when there is none).
    void refresh();

    // For tests.
    QLineEdit *nameEdit() const { return m_name; }
    QComboBox *formatCombo() const { return m_format; }
    QComboBox *calculationCombo() const { return m_calculation; }
    QListWidget *calculationFields() const { return m_calcFields; }
    QLineEdit *calculationFilter() const { return m_calcFilter; }
    QLabel *calculationHint() const { return m_calcHint; }
    QLineEdit *notationEdit() const { return m_notation; }
    QLabel *orderLabel() const { return m_orderLabel; }
    QCheckBox *requiredCheck() const { return m_required; }
    QCheckBox *readOnlyCheck() const { return m_readOnly; }
    QCheckBox *lockResultCheck() const { return m_lockResult; }
    QSpinBox *decimalsSpin() const { return m_decimals; }
    QLineEdit *currencyEdit() const { return m_currency; }
    QPlainTextEdit *optionsEdit() const { return m_options; }
    QCheckBox *borderCheck() const { return m_hasBorder; }
    KColorButton *borderButton() const { return m_border; }
    QCheckBox *backgroundCheck() const { return m_hasBackground; }
    KColorButton *backgroundButton() const { return m_background; }

Q_SIGNALS:
    // "Change…" next to where the field comes in the calculation order.
    void calculationOrderRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QGroupBox *buildText();
    QGroupBox *buildFormat();
    QGroupBox *buildCalculation();
    QGroupBox *buildChoice();
    QGroupBox *buildButton();
    // Puts the spec's values in the widgets, without that counting as a change.
    void load(const FieldSpec &spec);
    // The spec as the widgets now say, and that as an undo step.
    FieldSpec fromWidgets() const;
    void commit();
    void commitName();
    void updateFormatRows();
    void fillCalculationFields(const FieldSpec &spec);
    void setRowVisible(QFormLayout *form, QWidget *field, bool visible);

    PageView *m_view;
    int m_id = 0;
    bool m_loading = false;

    QStackedWidget *m_stack;
    KMessageWidget *m_message;
    QLabel *m_kind;
    QLabel *m_customNote;
    QLineEdit *m_name;
    QLineEdit *m_tooltip;
    QCheckBox *m_required;
    QCheckBox *m_readOnly;
    // Read-only again, where a calculated field's settings are: the result can't be typed over.
    QCheckBox *m_lockResult;
    // A tick for having one, and its colour.
    QCheckBox *m_hasBorder;
    KColorButton *m_border;
    QCheckBox *m_hasBackground;
    KColorButton *m_background;

    QGroupBox *m_textBox;
    QLineEdit *m_value;
    QCheckBox *m_multiline;
    QSpinBox *m_maxLength;
    QCheckBox *m_comb;
    QDoubleSpinBox *m_fontSize;
    QComboBox *m_align;

    QGroupBox *m_formatBox;
    QFormLayout *m_formatForm;
    QComboBox *m_format;
    QSpinBox *m_decimals;
    QComboBox *m_separator;
    QComboBox *m_negative;
    QLineEdit *m_currency;
    QCheckBox *m_currencyAfter;
    QComboBox *m_pattern;
    QLineEdit *m_mask;
    QCheckBox *m_hasMinimum;
    QDoubleSpinBox *m_minimum;
    QCheckBox *m_hasMaximum;
    QDoubleSpinBox *m_maximum;

    QGroupBox *m_calculationBox;
    QFormLayout *m_calculationForm;
    QComboBox *m_calculation;
    QListWidget *m_calcFields;
    QLineEdit *m_notation;
    QLineEdit *m_calcFilter; // narrows the list of fields to pick from
    QLabel *m_calcHint;      // when none is ticked
    // A click on a row's name ticks it too; this tells it from a click on its box.
    Qt::CheckState m_pressedState = Qt::Unchecked;
    QWidget *m_order;
    QLabel *m_orderLabel;

    QGroupBox *m_choiceBox;
    QPlainTextEdit *m_options;
    QCheckBox *m_editable;
    QCheckBox *m_sorted;
    QCheckBox *m_multiSelect;

    QGroupBox *m_buttonBox;
    QLineEdit *m_exportValue;
    QCheckBox *m_checked;
};
