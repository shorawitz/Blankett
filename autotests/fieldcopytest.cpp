// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Copies of fields: the names they get, the calculations among them, and radio buttons
// joining a group or making a new one.

#include "fieldcopy.h"
#include "fieldscripts.h"

#include <QTest>

using namespace Qt::StringLiterals;
using Calc = FieldCalc::Calculation;
using Kind = FieldSpec::Kind;

namespace
{
FieldSpec text(const QString &name, const Calc &calc = {})
{
    FieldSpec f;
    f.name = name;
    f.calculation = calc;
    f.origin = {12, 0, 12, 0};
    return f;
}

FieldSpec radio(const QString &name, const QString &exportValue, bool checked = false)
{
    FieldSpec f;
    f.kind = Kind::Radio;
    f.name = name;
    f.exportValue = exportValue;
    f.checked = checked;
    return f;
}

Calc formula(const QString &expression)
{
    Calc c;
    c.kind = Calc::Kind::Notation;
    c.expression = expression;
    return c;
}

// A form holding `fields`, where the copies go.
FieldCopy::Target formWith(const QList<FieldSpec> &fields)
{
    FieldCopy::Target t;
    t.nameFree = [fields](const QString &name, Kind kind) {
        for (const FieldSpec &f : fields)
            if (f.name == name && !(kind == Kind::Radio && f.kind == Kind::Radio))
                return false;
        return true;
    };
    t.groupExports = [fields](const QString &name) {
        QStringList out;
        for (const FieldSpec &f : fields)
            if (f.kind == Kind::Radio && f.name == name)
                out << f.exportValue;
        return out;
    };
    return t;
}

QStringList names(const QList<FieldSpec> &fields)
{
    QStringList out;
    for (const FieldSpec &f : fields)
        out << f.name;
    return out;
}
}

class FieldCopyTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void nextName_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QStringList>("taken");
        QTest::addColumn<QString>("next");
        QTest::newRow("counts on") << u"Qty 1"_s << QStringList() << u"Qty 2"_s;
        QTest::newRow("past ones taken") << u"Qty 1"_s << QStringList({u"Qty 2"_s, u"Qty 3"_s}) << u"Qty 4"_s;
        QTest::newRow("Acrobat's names") << u"Text1"_s << QStringList() << u"Text2"_s;
        QTest::newRow("leading zeros") << u"Item09"_s << QStringList() << u"Item10"_s;
        QTest::newRow("no number") << u"Total"_s << QStringList() << u"Total 2"_s;
        QTest::newRow("underscores") << u"first_name"_s << QStringList() << u"first_name_2"_s;
        QTest::newRow("in a hierarchy") << u"Row.Qty"_s << QStringList({u"Row.Qty 2"_s}) << u"Row.Qty 3"_s;
    }
    void nextName()
    {
        QFETCH(QString, name);
        QFETCH(QStringList, taken);
        QFETCH(QString, next);
        QCOMPARE(FieldCopy::nextName(name,
                                     [&](const QString &n) {
                                         return n == name || taken.contains(n);
                                     }),
                 next);
    }

    // A row copied below itself: its total works on the copied row, not the first one;
    // what it uses from outside the row stays as it was.
    void rowWithACalculation()
    {
        const QList<FieldSpec> row = {text(u"Qty 1"_s), text(u"Price 1"_s), text(u"Subtotal 1"_s, formula(u"Qty\\ 1 * Price\\ 1 + Shipping"_s))};
        const QList<FieldSpec> form = row + QList<FieldSpec>{text(u"Shipping"_s)};
        const QList<FieldSpec> copies = FieldCopy::make(row, {}, formWith(form));
        QCOMPARE(names(copies), QStringList({u"Qty 2"_s, u"Price 2"_s, u"Subtotal 2"_s}));
        QCOMPARE(copies.at(2).calculation.expression, u"Qty\\ 2 * Price\\ 2 + Shipping"_s);
        // Kachet reads it back the same.
        const Calc back = FieldCalc::parse(FieldScripts::forCalculation(copies.at(2).calculation));
        QCOMPARE(back.expression, copies.at(2).calculation.expression);
        for (const FieldSpec &c : copies)
            QVERIFY(c.origin.isNew());
    }

    // Copying rows 1 and 2 together into rows 3 and 4: each name read once, so row 3's
    // sum isn't turned into row 4's.
    void severalRowsAtOnce()
    {
        Calc sum;
        sum.kind = Calc::Kind::Simple;
        sum.operation = u"SUM"_s;
        sum.fields = {u"A1"_s, u"A2"_s, u"Tax"_s};
        const QList<FieldSpec> copied = {text(u"A1"_s), text(u"A2"_s), text(u"T1"_s, sum)};
        const QList<FieldSpec> copies = FieldCopy::make(copied, {}, formWith(copied + QList<FieldSpec>{text(u"A3"_s)}));
        QCOMPARE(names(copies), QStringList({u"A4"_s, u"A5"_s, u"T2"_s}));
        QCOMPARE(copies.at(2).calculation.fields, QStringList({u"A4"_s, u"A5"_s, u"Tax"_s}));
    }

    // Cut and pasted (or copied from another form): names still free are kept.
    void freeNamesKept()
    {
        const QList<FieldSpec> copied = {text(u"Qty"_s), text(u"Total"_s, formula(u"Qty * 2"_s))};
        const QList<FieldSpec> copies = FieldCopy::make(copied, {}, formWith({text(u"Total"_s)}));
        QCOMPARE(names(copies), QStringList({u"Qty"_s, u"Total 2"_s}));
        QCOMPARE(copies.at(1).calculation.expression, u"Qty * 2"_s);
    }

    // A button copied on its own is another choice of its group, not chosen; a whole
    // group copied is a new group with the same choices.
    void radioButtons()
    {
        const QList<FieldSpec> group = {radio(u"Size"_s, u"Small"_s, true), radio(u"Size"_s, u"Large"_s)};
        QList<FieldSpec> one = FieldCopy::make({group.at(0)}, {}, formWith(group));
        QCOMPARE(one.at(0).name, u"Size"_s);
        QCOMPARE(one.at(0).exportValue, u"Small 2"_s);
        QVERIFY(!one.at(0).checked);

        const QList<FieldSpec> two = FieldCopy::make(group, {u"Size"_s}, formWith(group));
        QCOMPARE(names(two), QStringList({u"Size 2"_s, u"Size 2"_s}));
        QCOMPARE(two.at(0).exportValue, u"Small"_s);
        QCOMPARE(two.at(1).exportValue, u"Large"_s);
        QVERIFY(two.at(0).checked);

        // The only button of its group, copied: a second choice, not a group of its own.
        one = FieldCopy::make({group.at(0)}, {u"Size"_s}, formWith({group.at(0)}));
        QCOMPARE(one.at(0).name, u"Size"_s);

        // Two buttons of three copied: two new choices of the same group.
        const QList<FieldSpec> three = {group.at(0), group.at(1), radio(u"Size"_s, u"Medium"_s)};
        one = FieldCopy::make(group, {}, formWith(three));
        QCOMPARE(one.at(0).exportValue, u"Small 2"_s);
        QCOMPARE(one.at(1).exportValue, u"Large 2"_s);
    }

    // Blankett doesn't hold a field's own JavaScript, so its copy has none.
    void ownScriptsLeftOut()
    {
        FieldSpec f = text(u"Odd"_s);
        f.customScripts = true;
        f.ownCalculation = true;
        const FieldSpec copy = FieldCopy::make({f}, {}, formWith({f})).at(0);
        QVERIFY(!copy.customScripts);
        QVERIFY(!copy.calculates());
    }
};

QTEST_GUILESS_MAIN(FieldCopyTest)
#include "fieldcopytest.moc"
