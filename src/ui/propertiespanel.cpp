// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "propertiespanel.h"

#include "fielditem.h"
#include "pageview.h"

#include <KColorButton>
#include <KColorScheme>
#include <KLocalizedString>
#include <KMessageWidget>

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QUndoStack>
#include <QVBoxLayout>

using namespace Qt::StringLiterals;
using Rule = FieldFormat::Rule;
using Calculation = FieldCalc::Calculation;

namespace
{
// The Format list, in order.
enum FormatChoice { NoFormat, NumberFormat, PercentFormat, DateFormat, TimeFormat, ZipFormat, Zip4Format, PhoneFormat, SsnFormat, MaskFormat };
// The Calculation list, in order; the operations are Acrobat's names.
const QStringList Operations = {QString(), u"SUM"_s, u"PRD"_s, u"AVG"_s, u"MIN"_s, u"MAX"_s};
constexpr int NotationChoice = 6;

const QStringList DatePatterns = {u"mm/dd/yyyy"_s, u"m/d/yy"_s, u"dd/mm/yyyy"_s, u"dd.mm.yyyy"_s, u"yyyy-mm-dd"_s, u"d-mmm-yyyy"_s, u"mmmm d, yyyy"_s};
const QStringList TimePatterns = {u"h:MM tt"_s, u"HH:MM"_s, u"h:MM:ss tt"_s, u"HH:MM:ss"_s};

QString kindName(FieldSpec::Kind kind)
{
    switch (kind) {
    case FieldSpec::Kind::Text:
        return i18nc("@title field kind", "Text Field");
    case FieldSpec::Kind::CheckBox:
        return i18nc("@title field kind", "Check Box");
    case FieldSpec::Kind::Radio:
        return i18nc("@title field kind", "Radio Button");
    case FieldSpec::Kind::ComboBox:
        return i18nc("@title field kind", "Drop-down List");
    case FieldSpec::Kind::ListBox:
        return i18nc("@title field kind", "List Box");
    case FieldSpec::Kind::Signature:
        return i18nc("@title field kind", "Signature Field");
    }
    return {};
}

QDoubleSpinBox *numberSpin()
{
    auto *spin = new QDoubleSpinBox;
    spin->setRange(-1e12, 1e12);
    spin->setDecimals(4);
    spin->setKeyboardTracking(false);
    return spin;
}
} // namespace

PropertiesPanel::PropertiesPanel(PageView *view, QWidget *parent)
    : QWidget(parent)
    , m_view(view)
{
    m_stack = new QStackedWidget;
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->addWidget(m_stack);

    auto *hint = new QLabel(i18nc("@info", "Pick a kind of field in the toolbar, then drag a box on the page, or click for the usual size.\n\n"
                                           "Click a field to see and change its properties."));
    hint->setWordWrap(true);
    hint->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    hint->setMargin(12);
    m_stack->addWidget(hint);

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *page = new QWidget;
    auto *layout = new QVBoxLayout(page);
    scroll->setWidget(page);
    m_stack->addWidget(scroll);

    m_message = new KMessageWidget;
    m_message->setMessageType(KMessageWidget::Error);
    m_message->setWordWrap(true);
    m_message->setCloseButtonVisible(true);
    m_message->hide();
    layout->addWidget(m_message);

    m_kind = new QLabel;
    QFont bold = m_kind->font();
    bold.setBold(true);
    m_kind->setFont(bold);
    layout->addWidget(m_kind);

    auto *general = new QFormLayout;
    m_name = new QLineEdit;
    m_name->setToolTip(i18nc("@info:tooltip", "What the form’s calculations and the exported data call this field. Dots make groups: Item.1, Item.2."));
    m_tooltip = new QLineEdit;
    m_tooltip->setToolTip(i18nc("@info:tooltip", "Shown when pointing at the field, and read out by screen readers."));
    m_required = new QCheckBox(i18nc("@option:check", "Required"));
    m_readOnly = new QCheckBox(i18nc("@option:check", "Read-only"));
    general->addRow(i18nc("@label:textbox", "Name:"), m_name);
    general->addRow(i18nc("@label:textbox", "Tooltip:"), m_tooltip);
    general->addRow(QString(), m_required);
    general->addRow(QString(), m_readOnly);
    // A printed form has its own lines, so a field has neither unless asked for.
    auto colourRow = [&](const QString &label, const QString &check, const QColor &start, QCheckBox *&tick, KColorButton *&button) {
        auto *row = new QWidget;
        auto *box = new QHBoxLayout(row);
        box->setContentsMargins(0, 0, 0, 0);
        tick = new QCheckBox(check);
        button = new KColorButton(start);
        button->setEnabled(false);
        box->addWidget(tick);
        box->addWidget(button);
        box->addStretch();
        general->addRow(label, row);
        connect(tick, &QCheckBox::toggled, button, &QWidget::setEnabled);
        connect(tick, &QCheckBox::toggled, this, &PropertiesPanel::commit);
        connect(button, &KColorButton::changed, this, &PropertiesPanel::commit);
    };
    colourRow(i18nc("@label", "Border:"), i18nc("@option:check a field's border", "Show"), Qt::black, m_hasBorder, m_border);
    colourRow(i18nc("@label", "Background:"), i18nc("@option:check a field's background", "Fill"), Qt::white, m_hasBackground, m_background);
    // The colour buttons one above the other, whatever the words' lengths.
    const int tickWidth = std::max(m_hasBorder->sizeHint().width(), m_hasBackground->sizeHint().width());
    m_hasBorder->setMinimumWidth(tickWidth);
    m_hasBackground->setMinimumWidth(tickWidth);
    layout->addLayout(general);

    m_customNote = new QLabel(i18nc("@info", "This field has JavaScript of its own for its format, check or calculation. "
                                             "Blankett keeps it exactly as it is, so those settings can’t be changed here."));
    m_customNote->setWordWrap(true);
    layout->addWidget(buildText());
    layout->addWidget(m_customNote);
    layout->addWidget(buildFormat());
    layout->addWidget(buildCalculation());
    layout->addWidget(buildChoice());
    layout->addWidget(buildButton());
    layout->addStretch();

    connect(m_name, &QLineEdit::editingFinished, this, &PropertiesPanel::commitName);
    connect(m_tooltip, &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    connect(m_required, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(m_readOnly, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(view, &PageView::selectedFieldChanged, this, &PropertiesPanel::refresh);
    refresh();
}

QGroupBox *PropertiesPanel::buildText()
{
    m_textBox = new QGroupBox(i18nc("@title:group", "Text"));
    auto *form = new QFormLayout(m_textBox);
    m_value = new QLineEdit;
    m_multiline = new QCheckBox(i18nc("@option:check", "Several lines"));
    m_maxLength = new QSpinBox;
    m_maxLength->setRange(0, 9999);
    m_maxLength->setSpecialValueText(i18nc("@item:inrange no maximum length", "No limit"));
    m_maxLength->setKeyboardTracking(false);
    m_comb = new QCheckBox(i18nc("@option:check", "One box per character"));
    m_comb->setToolTip(i18nc("@info:tooltip", "Spreads the characters evenly over the field, one per box, as on printed forms. Needs a maximum length."));
    m_fontSize = new QDoubleSpinBox;
    m_fontSize->setRange(0, 72);
    m_fontSize->setDecimals(1);
    m_fontSize->setSuffix(i18nc("@item:valuesuffix points", " pt"));
    m_fontSize->setSpecialValueText(i18nc("@item:inrange font size", "Auto"));
    m_fontSize->setKeyboardTracking(false);
    m_align = new QComboBox;
    m_align->addItems({i18nc("@item:inlistbox text alignment", "Left"), i18nc("@item:inlistbox text alignment", "Centre"),
                       i18nc("@item:inlistbox text alignment", "Right")});
    form->addRow(i18nc("@label:textbox", "Default value:"), m_value);
    form->addRow(QString(), m_multiline);
    form->addRow(i18nc("@label:spinbox", "Maximum length:"), m_maxLength);
    form->addRow(QString(), m_comb);
    form->addRow(i18nc("@label:spinbox", "Font size:"), m_fontSize);
    form->addRow(i18nc("@label:listbox", "Alignment:"), m_align);

    connect(m_value, &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    connect(m_multiline, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(m_maxLength, &QSpinBox::valueChanged, this, &PropertiesPanel::commit);
    connect(m_comb, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(m_fontSize, &QDoubleSpinBox::valueChanged, this, &PropertiesPanel::commit);
    connect(m_align, &QComboBox::activated, this, &PropertiesPanel::commit);
    return m_textBox;
}

QGroupBox *PropertiesPanel::buildFormat()
{
    m_formatBox = new QGroupBox(i18nc("@title:group", "Format and Check"));
    m_formatForm = new QFormLayout(m_formatBox);
    m_format = new QComboBox;
    m_format->addItems({i18nc("@item:inlistbox field format", "None"), i18nc("@item:inlistbox field format", "Number"),
                        i18nc("@item:inlistbox field format", "Percentage"), i18nc("@item:inlistbox field format", "Date"),
                        i18nc("@item:inlistbox field format", "Time"), i18nc("@item:inlistbox field format", "ZIP code"),
                        i18nc("@item:inlistbox field format", "ZIP+4"), i18nc("@item:inlistbox field format", "Phone number"),
                        i18nc("@item:inlistbox field format", "Social security number"), i18nc("@item:inlistbox field format", "Pattern")});
    m_decimals = new QSpinBox;
    m_decimals->setRange(0, 10);
    m_decimals->setKeyboardTracking(false);
    m_separator = new QComboBox;
    m_separator->addItems({u"1,234.56"_s, u"1234.56"_s, u"1.234,56"_s, u"1234,56"_s});
    m_negative = new QComboBox;
    m_negative->addItems({u"-1,234.56"_s, i18nc("@item:inlistbox negative number style", "-1,234.56 in red"), u"(1,234.56)"_s,
                          i18nc("@item:inlistbox negative number style", "(1,234.56) in red")});
    m_currency = new QLineEdit;
    m_currency->setPlaceholderText(i18nc("@info:placeholder", "None, or $, €, kr…"));
    m_currencyAfter = new QCheckBox(i18nc("@option:check", "Symbol after the number"));
    m_pattern = new QComboBox;
    m_pattern->setEditable(true);
    m_pattern->setInsertPolicy(QComboBox::NoInsert);
    m_mask = new QLineEdit;
    m_mask->setToolTip(i18nc("@info:tooltip", "9 a digit, A a letter, O a letter or digit, X any character; anything else stands as it is. Such as AA-9999."));
    m_hasMinimum = new QCheckBox(i18nc("@option:check", "At least"));
    m_minimum = numberSpin();
    m_hasMaximum = new QCheckBox(i18nc("@option:check", "At most"));
    m_maximum = numberSpin();
    m_formatForm->addRow(i18nc("@label:listbox", "Format:"), m_format);
    m_formatForm->addRow(i18nc("@label:spinbox", "Decimal places:"), m_decimals);
    m_formatForm->addRow(i18nc("@label:listbox", "Separators:"), m_separator);
    m_formatForm->addRow(i18nc("@label:listbox", "Negative numbers:"), m_negative);
    m_formatForm->addRow(i18nc("@label:textbox", "Currency symbol:"), m_currency);
    m_formatForm->addRow(QString(), m_currencyAfter);
    m_formatForm->addRow(i18nc("@label:listbox", "Pattern:"), m_pattern);
    m_formatForm->addRow(i18nc("@label:textbox", "Pattern:"), m_mask);
    m_formatForm->addRow(m_hasMinimum, m_minimum);
    m_formatForm->addRow(m_hasMaximum, m_maximum);

    connect(m_format, &QComboBox::activated, this, [this] {
        // A new date or time format starts from its first pattern.
        const int f = m_format->currentIndex();
        if (f == DateFormat || f == TimeFormat) {
            m_loading = true;
            m_pattern->clear();
            m_pattern->addItems(f == DateFormat ? DatePatterns : TimePatterns);
            m_loading = false;
        }
        updateFormatRows();
        commit();
    });
    connect(m_decimals, &QSpinBox::valueChanged, this, &PropertiesPanel::commit);
    connect(m_separator, &QComboBox::activated, this, &PropertiesPanel::commit);
    connect(m_negative, &QComboBox::activated, this, &PropertiesPanel::commit);
    connect(m_currency, &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    connect(m_currencyAfter, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(m_pattern, &QComboBox::currentTextChanged, this, [this] {
        if (!m_pattern->lineEdit() || !m_pattern->lineEdit()->hasFocus())
            commit();
    });
    connect(m_pattern->lineEdit(), &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    connect(m_mask, &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    for (QCheckBox *c : {m_hasMinimum, m_hasMaximum})
        connect(c, &QCheckBox::toggled, this, [this] {
            m_minimum->setEnabled(m_hasMinimum->isChecked());
            m_maximum->setEnabled(m_hasMaximum->isChecked());
            commit();
        });
    connect(m_minimum, &QDoubleSpinBox::valueChanged, this, &PropertiesPanel::commit);
    connect(m_maximum, &QDoubleSpinBox::valueChanged, this, &PropertiesPanel::commit);
    return m_formatBox;
}

QGroupBox *PropertiesPanel::buildCalculation()
{
    m_calculationBox = new QGroupBox(i18nc("@title:group", "Calculation"));
    m_calculationForm = new QFormLayout(m_calculationBox);
    m_calculation = new QComboBox;
    m_calculation->addItems({i18nc("@item:inlistbox calculation", "None"), i18nc("@item:inlistbox calculation", "Sum of"),
                             i18nc("@item:inlistbox calculation", "Product of"), i18nc("@item:inlistbox calculation", "Average of"),
                             i18nc("@item:inlistbox calculation", "Smallest of"), i18nc("@item:inlistbox calculation", "Largest of"),
                             i18nc("@item:inlistbox calculation", "Formula")});
    m_calcFilter = new QLineEdit;
    m_calcFilter->setPlaceholderText(i18nc("@info:placeholder", "Find a field…"));
    m_calcFilter->setClearButtonEnabled(true);
    m_calcFields = new QListWidget;
    m_calcFields->setMaximumHeight(180);
    m_calcFields->viewport()->installEventFilter(this);
    m_calcHint = new QLabel(i18nc("@info", "Tick the fields to use."));
    m_calcHint->setWordWrap(true);
    QPalette warn = m_calcHint->palette();
    warn.setColor(QPalette::WindowText, KColorScheme().foreground(KColorScheme::NegativeText).color());
    m_calcHint->setPalette(warn);
    m_notation = new QLineEdit;
    m_notation->setPlaceholderText(u"Qty * Price + Shipping"_s);
    m_notation->setToolTip(i18nc("@info:tooltip", "Field names, numbers, + − × ÷ and brackets: Acrobat’s simplified field notation. "
                                                  "Put a backslash before a space or sign in a name: Unit\\ Price."));
    m_calculationForm->addRow(i18nc("@label:listbox", "Value:"), m_calculation);
    m_calculationForm->addRow(i18nc("@label:listbox", "Fields:"), m_calcFilter);
    m_calculationForm->addRow(QString(), m_calcFields);
    m_calculationForm->addRow(QString(), m_calcHint);
    m_calculationForm->addRow(i18nc("@label:textbox", "Formula:"), m_notation);
    m_lockResult = new QCheckBox(i18nc("@option:check", "Lock the result so it can’t be typed over"));
    m_lockResult->setToolTip(i18nc("@info:tooltip", "Makes the field read-only, so only the calculation fills it in."));
    m_calculationForm->addRow(QString(), m_lockResult);
    // Where it comes in the calculation order: a total must come after what it adds up.
    m_order = new QWidget;
    auto *orderRow = new QHBoxLayout(m_order);
    orderRow->setContentsMargins(0, 0, 0, 0);
    m_orderLabel = new QLabel;
    auto *change = new QPushButton(i18nc("@action:button", "Change Order…"));
    change->setToolTip(i18nc("@info:tooltip", "The order calculated fields are worked out in: a total goes after the fields it adds up."));
    orderRow->addWidget(m_orderLabel, 1);
    orderRow->addWidget(change);
    m_calculationForm->addRow(i18nc("@label", "Order:"), m_order);
    connect(change, &QPushButton::clicked, this, &PropertiesPanel::calculationOrderRequested);

    connect(m_calculation, &QComboBox::activated, this, [this](int choice) {
        // A field that starts calculating is locked, so what's typed can't replace the
        // result (untick it to let people type over it); one that stops is unlocked, or
        // trying a calculation and taking it back would leave a field nobody can fill in.
        const FieldItem *f = m_view->field(m_id);
        const bool calculated = f && f->spec().calculation.kind != Calculation::Kind::None;
        if (f && calculated != (choice > 0)) {
            const QSignalBlocker blockGeneral(m_readOnly);
            const QSignalBlocker blockLock(m_lockResult);
            m_readOnly->setChecked(choice > 0);
            m_lockResult->setChecked(choice > 0);
        }
        updateFormatRows();
        commit();
    });
    // The two read-only boxes are one setting.
    connect(m_lockResult, &QCheckBox::toggled, this, [this](bool on) {
        if (!m_loading)
            m_readOnly->setChecked(on); // which commits
    });
    connect(m_calcFields, &QListWidget::itemChanged, this, [this] {
        if (m_loading)
            return;
        updateFormatRows();
        commit();
    });
    // Ticked by a click anywhere on the row, not only on its box.
    connect(m_calcFields, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (item->checkState() == m_pressedState)
            item->setCheckState(item->checkState() == Qt::Checked ? Qt::Unchecked : Qt::Checked);
    });
    connect(m_calcFilter, &QLineEdit::textChanged, this, [this](const QString &text) {
        for (int i = 0; i < m_calcFields->count(); ++i)
            m_calcFields->item(i)->setHidden(!m_calcFields->item(i)->text().contains(text.trimmed(), Qt::CaseInsensitive));
    });
    connect(m_notation, &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    return m_calculationBox;
}

QGroupBox *PropertiesPanel::buildChoice()
{
    m_choiceBox = new QGroupBox(i18nc("@title:group", "Items"));
    auto *form = new QFormLayout(m_choiceBox);
    m_options = new QPlainTextEdit;
    m_options->setPlaceholderText(i18nc("@info:placeholder", "One item per line"));
    m_options->setMaximumHeight(120);
    m_options->installEventFilter(this);
    m_editable = new QCheckBox(i18nc("@option:check", "Allow typing something else"));
    m_sorted = new QCheckBox(i18nc("@option:check", "Sort items"));
    m_multiSelect = new QCheckBox(i18nc("@option:check", "Allow choosing several"));
    form->addRow(m_options);
    form->addRow(m_editable);
    form->addRow(m_sorted);
    form->addRow(m_multiSelect);
    connect(m_editable, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(m_sorted, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    connect(m_multiSelect, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    return m_choiceBox;
}

QGroupBox *PropertiesPanel::buildButton()
{
    m_buttonBox = new QGroupBox(i18nc("@title:group", "Choice"));
    auto *form = new QFormLayout(m_buttonBox);
    m_exportValue = new QLineEdit;
    m_exportValue->setToolTip(i18nc("@info:tooltip", "What the field holds when ticked. Radio buttons with the same name are one group; give each its own value."));
    m_checked = new QCheckBox(i18nc("@option:check", "Ticked to begin with"));
    form->addRow(i18nc("@label:textbox", "Value when ticked:"), m_exportValue);
    form->addRow(QString(), m_checked);
    connect(m_exportValue, &QLineEdit::editingFinished, this, &PropertiesPanel::commit);
    connect(m_checked, &QCheckBox::toggled, this, &PropertiesPanel::commit);
    return m_buttonBox;
}

bool PropertiesPanel::eventFilter(QObject *watched, QEvent *event)
{
    // The items are kept when leaving the box, not on every key.
    if (watched == m_options && event->type() == QEvent::FocusOut)
        commit();
    if (watched == m_calcFields->viewport() && event->type() == QEvent::MouseButtonPress) {
        const QListWidgetItem *item = m_calcFields->itemAt(static_cast<QMouseEvent *>(event)->position().toPoint());
        m_pressedState = item ? item->checkState() : Qt::Unchecked;
    }
    return QWidget::eventFilter(watched, event);
}

void PropertiesPanel::refresh()
{
    FieldItem *f = m_view->selectedField();
    if (!f) {
        m_id = 0;
        m_message->hide();
        m_stack->setCurrentIndex(0);
        return;
    }
    if (f->id() != m_id)
        m_message->hide();
    m_id = f->id();
    load(f->spec());
    m_stack->setCurrentIndex(1);
}

void PropertiesPanel::setRowVisible(QFormLayout *form, QWidget *field, bool visible)
{
    form->setRowVisible(field, visible);
}

void PropertiesPanel::updateFormatRows()
{
    const int f = m_format->currentIndex();
    const bool number = f == NumberFormat || f == PercentFormat;
    setRowVisible(m_formatForm, m_decimals, number);
    setRowVisible(m_formatForm, m_separator, number);
    setRowVisible(m_formatForm, m_negative, f == NumberFormat);
    setRowVisible(m_formatForm, m_currency, f == NumberFormat);
    setRowVisible(m_formatForm, m_currencyAfter, f == NumberFormat);
    setRowVisible(m_formatForm, m_pattern, f == DateFormat || f == TimeFormat);
    setRowVisible(m_formatForm, m_mask, f == MaskFormat);
    // A range only makes sense for numbers (or a field with no format).
    setRowVisible(m_formatForm, m_minimum, number || f == NoFormat);
    setRowVisible(m_formatForm, m_maximum, number || f == NoFormat);

    const int c = m_calculation->currentIndex();
    const bool picked = c > 0 && c < NotationChoice;
    setRowVisible(m_calculationForm, m_calcFilter, picked);
    setRowVisible(m_calculationForm, m_calcFields, picked);
    bool anyTicked = false;
    for (int i = 0; i < m_calcFields->count(); ++i)
        anyTicked = anyTicked || m_calcFields->item(i)->checkState() == Qt::Checked;
    setRowVisible(m_calculationForm, m_calcHint, picked && !anyTicked);
    setRowVisible(m_calculationForm, m_notation, c == NotationChoice);
    setRowVisible(m_calculationForm, m_lockResult, c > 0);
}

void PropertiesPanel::fillCalculationFields(const FieldSpec &spec)
{
    // Every other text field, designed here or already in the form; ticked if used, in
    // the calculation's order first.
    QStringList names;
    for (const FieldItem *f : m_view->fields())
        if (f->id() != m_id && f->spec().kind == FieldSpec::Kind::Text && !names.contains(f->spec().name))
            names << f->spec().name;
    QStringList existing = m_view->lockedFieldNames().values();
    existing.sort();
    for (const QString &n : std::as_const(existing))
        if (!names.contains(n))
            names << n;
    const QStringList used = spec.calculation.kind == Calculation::Kind::Simple ? spec.calculation.fields : QStringList();
    // The same fields as shown (a box just ticked): only the ticks change, so the list
    // keeps its order and where it is scrolled to. This also keeps the list from being
    // rebuilt inside its own click, which would delete the item being clicked.
    QStringList shown;
    for (int i = 0; i < m_calcFields->count(); ++i)
        shown << m_calcFields->item(i)->text();
    QStringList everyName = names;
    for (const QString &u : used)
        if (!everyName.contains(u))
            everyName << u;
    if (QSet<QString>(shown.begin(), shown.end()) == QSet<QString>(everyName.begin(), everyName.end()) && shown.size() == everyName.size()) {
        for (int i = 0; i < m_calcFields->count(); ++i)
            m_calcFields->item(i)->setCheckState(used.contains(m_calcFields->item(i)->text()) ? Qt::Checked : Qt::Unchecked);
        return;
    }
    QStringList ordered = used;
    for (const QString &n : std::as_const(names))
        if (!ordered.contains(n))
            ordered << n;
    m_calcFields->clear();
    for (const QString &n : std::as_const(ordered)) {
        auto *item = new QListWidgetItem(n, m_calcFields);
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        item->setCheckState(used.contains(n) ? Qt::Checked : Qt::Unchecked);
        item->setHidden(!n.contains(m_calcFilter->text().trimmed(), Qt::CaseInsensitive));
    }
}

void PropertiesPanel::load(const FieldSpec &spec)
{
    m_loading = true;
    using Kind = FieldSpec::Kind;
    m_kind->setText(kindName(spec.kind));
    m_name->setText(spec.name);
    m_tooltip->setText(spec.tooltip);
    m_required->setChecked(spec.required);
    m_readOnly->setChecked(spec.readOnly);
    m_lockResult->setChecked(spec.readOnly);
    m_required->setVisible(spec.kind != Kind::Signature);
    m_hasBorder->setChecked(spec.border.isValid());
    m_border->setEnabled(spec.border.isValid());
    if (spec.border.isValid())
        m_border->setColor(spec.border);
    m_hasBackground->setChecked(spec.background.isValid());
    m_background->setEnabled(spec.background.isValid());
    if (spec.background.isValid())
        m_background->setColor(spec.background);

    m_textBox->setVisible(spec.kind == Kind::Text);
    m_formatBox->setVisible(spec.kind == Kind::Text);
    m_calculationBox->setVisible(spec.kind == Kind::Text);
    m_formatBox->setEnabled(!spec.customScripts);
    m_calculationBox->setEnabled(!spec.customScripts);
    m_customNote->setVisible(spec.kind == Kind::Text && spec.customScripts);
    m_choiceBox->setVisible(spec.kind == Kind::ComboBox || spec.kind == Kind::ListBox);
    m_buttonBox->setVisible(spec.kind == Kind::CheckBox || spec.kind == Kind::Radio);

    m_value->setText(spec.value);
    m_multiline->setChecked(spec.multiline);
    m_maxLength->setValue(spec.maxLength);
    m_comb->setChecked(spec.comb);
    m_fontSize->setValue(spec.fontSize);
    m_align->setCurrentIndex(int(spec.align));

    const Rule &r = spec.format;
    int format = NoFormat;
    switch (r.kind) {
    case Rule::Kind::None:
        break;
    case Rule::Kind::Number:
        format = NumberFormat;
        break;
    case Rule::Kind::Percent:
        format = PercentFormat;
        break;
    case Rule::Kind::Date:
        format = DateFormat;
        break;
    case Rule::Kind::Time:
        format = TimeFormat;
        break;
    case Rule::Kind::Special:
        format = ZipFormat + std::clamp(r.special, 0, 3);
        break;
    case Rule::Kind::Mask:
        format = MaskFormat;
        break;
    }
    m_format->setCurrentIndex(format);
    m_decimals->setValue(r.decimals);
    m_separator->setCurrentIndex(std::clamp(r.separatorStyle, 0, 3));
    m_negative->setCurrentIndex(std::clamp(r.negativeStyle, 0, 3));
    m_currency->setText(r.currency);
    m_currencyAfter->setChecked(!r.currencyFirst);
    m_pattern->clear();
    m_pattern->addItems(format == TimeFormat ? TimePatterns : DatePatterns);
    m_pattern->setCurrentText(r.pattern);
    m_mask->setText(r.mask);
    m_hasMinimum->setChecked(r.minimum.has_value());
    m_minimum->setValue(r.minimum.value_or(0));
    m_minimum->setEnabled(r.minimum.has_value());
    m_hasMaximum->setChecked(r.maximum.has_value());
    m_maximum->setValue(r.maximum.value_or(0));
    m_maximum->setEnabled(r.maximum.has_value());

    const Calculation &c = spec.calculation;
    int calc = 0;
    if (c.kind == Calculation::Kind::Simple)
        calc = std::max(0, int(Operations.indexOf(c.operation)));
    else if (c.kind == Calculation::Kind::Notation)
        calc = NotationChoice;
    m_calculation->setCurrentIndex(calc);
    fillCalculationFields(spec);
    m_notation->setText(c.kind == Calculation::Kind::Notation ? c.expression : QString());
    const QList<int> order = m_view->calculationOrder();
    if (const qsizetype at = order.indexOf(m_id); spec.calculates() && at >= 0)
        m_orderLabel->setText(i18nc("@info where a field comes in the calculation order", "%1 of %2", at + 1, order.size()));

    m_options->setPlainText(spec.options.join(u'\n'));
    m_editable->setChecked(spec.editable);
    m_editable->setVisible(spec.kind == Kind::ComboBox);
    m_multiSelect->setChecked(spec.multiSelect);
    m_multiSelect->setVisible(spec.kind == Kind::ListBox);
    m_sorted->setChecked(spec.sorted);

    m_exportValue->setText(spec.exportValue);
    m_checked->setChecked(spec.checked);

    updateFormatRows();
    setRowVisible(m_calculationForm, m_order, spec.calculates());
    m_loading = false;
}

FieldSpec PropertiesPanel::fromWidgets() const
{
    FieldItem *f = m_view->field(m_id);
    FieldSpec s = f ? f->spec() : FieldSpec();
    s.tooltip = m_tooltip->text().trimmed();
    s.required = m_required->isChecked() && s.kind != FieldSpec::Kind::Signature;
    s.readOnly = m_readOnly->isChecked();
    s.border = m_hasBorder->isChecked() ? m_border->color() : QColor();
    s.background = m_hasBackground->isChecked() ? m_background->color() : QColor();

    if (s.kind == FieldSpec::Kind::Text) {
        s.value = m_value->text();
        s.multiline = m_multiline->isChecked();
        s.maxLength = m_maxLength->value();
        s.comb = m_comb->isChecked();
        s.fontSize = m_fontSize->value();
        s.align = FieldSpec::Align(m_align->currentIndex());

        Rule r;
        switch (m_format->currentIndex()) {
        case NumberFormat:
            r.kind = Rule::Kind::Number;
            r.negativeStyle = m_negative->currentIndex();
            r.currency = m_currency->text();
            r.currencyFirst = !m_currencyAfter->isChecked();
            break;
        case PercentFormat:
            r.kind = Rule::Kind::Percent;
            break;
        case DateFormat:
            r.kind = Rule::Kind::Date;
            r.pattern = m_pattern->currentText().trimmed();
            break;
        case TimeFormat:
            r.kind = Rule::Kind::Time;
            r.pattern = m_pattern->currentText().trimmed();
            break;
        case ZipFormat:
        case Zip4Format:
        case PhoneFormat:
        case SsnFormat:
            r.kind = Rule::Kind::Special;
            r.special = m_format->currentIndex() - ZipFormat;
            break;
        case MaskFormat:
            r.kind = Rule::Kind::Mask;
            r.mask = m_mask->text();
            break;
        default:
            break;
        }
        if (r.kind == Rule::Kind::Number || r.kind == Rule::Kind::Percent) {
            r.decimals = m_decimals->value();
            r.separatorStyle = m_separator->currentIndex();
        }
        if (r.kind == Rule::Kind::None || r.kind == Rule::Kind::Number || r.kind == Rule::Kind::Percent) {
            if (m_hasMinimum->isChecked())
                r.minimum = m_minimum->value();
            if (m_hasMaximum->isChecked())
                r.maximum = m_maximum->value();
        }
        // A date or time with no pattern, or a pattern format with none, is no format.
        if ((r.kind == Rule::Kind::Date || r.kind == Rule::Kind::Time) && r.pattern.isEmpty())
            r.kind = Rule::Kind::None;
        if (r.kind == Rule::Kind::Mask && r.mask.isEmpty())
            r.kind = Rule::Kind::None;
        s.format = r;

        Calculation c;
        const int calc = m_calculation->currentIndex();
        if (calc > 0 && calc < NotationChoice) {
            c.kind = Calculation::Kind::Simple;
            c.operation = Operations.at(calc);
            for (int i = 0; i < m_calcFields->count(); ++i)
                if (m_calcFields->item(i)->checkState() == Qt::Checked)
                    c.fields << m_calcFields->item(i)->text();
        } else if (calc == NotationChoice) {
            c.kind = Calculation::Kind::Notation;
            c.expression = m_notation->text().trimmed();
        }
        s.calculation = c;
    }
    if (s.kind == FieldSpec::Kind::ComboBox || s.kind == FieldSpec::Kind::ListBox) {
        QStringList options;
        for (const QString &line : m_options->toPlainText().split(u'\n'))
            if (!line.trimmed().isEmpty())
                options << line.trimmed();
        s.options = options;
        s.editable = m_editable->isChecked();
        s.sorted = m_sorted->isChecked();
        s.multiSelect = m_multiSelect->isChecked();
    }
    if (s.kind == FieldSpec::Kind::CheckBox || s.kind == FieldSpec::Kind::Radio) {
        const QString value = m_exportValue->text().trimmed();
        if (!value.isEmpty() && value != u"Off"_s)
            s.exportValue = value;
        s.checked = m_checked->isChecked();
    }
    return s;
}

void PropertiesPanel::commit()
{
    if (m_loading || !m_view->field(m_id))
        return;
    const FieldSpec s = fromWidgets();
    m_view->changeField(m_id, s, i18nc("@action undo", "Change Field Properties"));
}

void PropertiesPanel::commitName()
{
    FieldItem *f = m_view->field(m_id);
    if (m_loading || !f)
        return;
    const QString name = m_name->text().trimmed();
    if (name == f->spec().name)
        return;
    if (!m_view->nameAvailable(name, m_id, f->spec().kind)) {
        m_message->setMessageType(KMessageWidget::Error);
        m_message->setText(name.isEmpty() ? i18nc("@info", "A field needs a name.")
                                          : i18nc("@info", "“%1” can’t be used: another field has that name or is part of it.", name));
        m_message->animatedShow();
        m_loading = true;
        m_name->setText(f->spec().name);
        m_loading = false;
        return;
    }
    const QString oldName = f->spec().name;
    const PageView::Renamed renamed = m_view->renameField(m_id, name);
    if (renamed.unchecked) {
        m_message->setMessageType(KMessageWidget::Information);
        m_message->setText(i18nc("@info", "Some fields have JavaScript of their own, or can’t be changed in Blankett. "
                                          "If they use “%1”, they still look for that name.", oldName));
        m_message->animatedShow();
    } else {
        m_message->animatedHide();
    }
}
