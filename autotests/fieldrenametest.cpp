// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// A renamed field in the calculations that use it: sums' lists and formulas, with the new
// name written so Kachet's reader still finds it.

#include "fieldcalc.h"
#include "fieldrename.h"
#include "fieldscripts.h"

#include <QTest>

using namespace Qt::StringLiterals;
using Calc = FieldCalc::Calculation;

namespace
{
Calc formula(const QString &expression)
{
    Calc c;
    c.kind = Calc::Kind::Notation;
    c.expression = expression;
    return c;
}

Calc sum(const QStringList &fields)
{
    Calc c;
    c.kind = Calc::Kind::Simple;
    c.operation = u"SUM"_s;
    c.fields = fields;
    return c;
}
}

class FieldRenameTest : public QObject
{
    Q_OBJECT
private Q_SLOTS:
    void inNotation_data()
    {
        QTest::addColumn<QString>("name");
        QTest::addColumn<QString>("written");
        QTest::newRow("plain") << u"Qty"_s << u"Qty"_s;
        QTest::newRow("dotted") << u"Order.Qty"_s << u"Order.Qty"_s;
        QTest::newRow("space") << u"Unit Qty"_s << u"Unit\\ Qty"_s;
        QTest::newRow("signs") << u"A-B(1)"_s << u"A\\-B\\(1\\)"_s;
        QTest::newRow("backslash") << u"A\\B"_s << u"A\\\\B"_s;
        QTest::newRow("number") << u"2024"_s << u"\\2024"_s;
        QTest::newRow("starts with digits") << u"2024a"_s << u"2024a"_s;
    }
    void inNotation()
    {
        QFETCH(QString, name);
        QFETCH(QString, written);
        QCOMPARE(FieldRename::inNotation(name), written);
        // Kachet's reader takes the written name back as the field's name.
        const Calc c = formula(written + u" * 2"_s);
        const auto value = FieldCalc::evaluate(c, [&](const QString &n) { return n == name ? QStringList{u"3"_s} : QStringList{}; });
        QVERIFY(value);
        QCOMPARE(*value, 6.0);
    }

    void formulas_data()
    {
        QTest::addColumn<QString>("expression");
        QTest::addColumn<QString>("from");
        QTest::addColumn<QString>("to");
        QTest::addColumn<QString>("renamed");
        QTest::newRow("simple") << u"Qty * Price"_s << u"Qty"_s << u"Count"_s << u"Count * Price"_s;
        QTest::newRow("whole names only") << u"Qty + Qty2 + xQty"_s << u"Qty"_s << u"N"_s << u"N + Qty2 + xQty"_s;
        QTest::newRow("every use") << u"(Qty+1)*Qty"_s << u"Qty"_s << u"N"_s << u"(N+1)*N"_s;
        QTest::newRow("spacing kept") << u"  Qty   *Price "_s << u"Price"_s << u"Unit Price"_s << u"  Qty   *Unit\\ Price "_s;
        QTest::newRow("escaped old name") << u"Unit\\ Qty * 2"_s << u"Unit Qty"_s << u"Qty"_s << u"Qty * 2"_s;
        QTest::newRow("numbers left") << u"Qty * 1.5 + 10"_s << u"Qty"_s << u"N"_s << u"N * 1.5 + 10"_s;
        QTest::newRow("not used") << u"A + B"_s << u"Qty"_s << u"N"_s << u"A + B"_s;
    }
    void formulas()
    {
        QFETCH(QString, expression);
        QFETCH(QString, from);
        QFETCH(QString, to);
        QFETCH(QString, renamed);
        QCOMPARE(FieldRename::uses(formula(expression), from), expression != renamed);
        const Calc c = FieldRename::renamed(formula(expression), from, to);
        QCOMPARE(c.expression, renamed);
        if (expression != renamed) {
            QVERIFY(FieldRename::uses(c, to));
            QVERIFY(!FieldRename::uses(c, from));
        }
    }

    // Written out and read back through Kachet's reader, the formula means the new field.
    void throughTheScript()
    {
        const Calc c = FieldRename::renamed(formula(u"Qty * Price"_s), u"Qty"_s, u"Unit Qty"_s);
        const QString script = FieldScripts::forCalculation(c);
        QVERIFY(!script.isEmpty());
        const Calc back = FieldCalc::parse(script);
        QCOMPARE(back.kind, Calc::Kind::Notation);
        QCOMPARE(back.expression, u"Unit\\ Qty * Price"_s);
        const auto value = FieldCalc::evaluate(back, [](const QString &n) {
            return n == u"Unit Qty"_s ? QStringList{u"4"_s} : n == u"Price"_s ? QStringList{u"2.5"_s} : QStringList{};
        });
        QVERIFY(value);
        QCOMPARE(*value, 10.0);
    }

    void sums()
    {
        QVERIFY(FieldRename::uses(sum({u"A"_s, u"Qty"_s}), u"Qty"_s));
        QVERIFY(!FieldRename::uses(sum({u"A"_s, u"Qty2"_s}), u"Qty"_s));
        QCOMPARE(FieldRename::renamed(sum({u"A"_s, u"Qty"_s, u"B"_s}), u"Qty"_s, u"Unit Qty"_s).fields, QStringList({u"A"_s, u"Unit Qty"_s, u"B"_s}));
        // Renamed into a name the list already has (a radio button joining a group): once.
        QCOMPARE(FieldRename::renamed(sum({u"A"_s, u"Qty"_s}), u"Qty"_s, u"A"_s).fields, QStringList({u"A"_s}));
        QVERIFY(!FieldRename::uses(Calc{}, u"Qty"_s));
    }
};

QTEST_GUILESS_MAIN(FieldRenameTest)
#include "fieldrenametest.moc"
