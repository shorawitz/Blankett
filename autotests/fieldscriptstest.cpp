// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// Every script Blankett writes must read back, with Kachet's reader, as what was designed.

#include "fieldcalc.h"
#include "fieldformat.h"
#include "fieldscripts.h"

#include <QTest>

using namespace Qt::StringLiterals;
using Rule = FieldFormat::Rule;
using Calculation = FieldCalc::Calculation;

class FieldScriptsTest : public QObject
{
    Q_OBJECT

    static Rule roundTrip(const Rule &rule)
    {
        const FieldScripts::Scripts s = FieldScripts::forRule(rule);
        return FieldFormat::parse(s.keystroke, s.format, s.validate);
    }

private Q_SLOTS:
    void money()
    {
        Rule r;
        r.kind = Rule::Kind::Number;
        r.decimals = 2;
        r.separatorStyle = 0;
        r.negativeStyle = 2;
        r.currency = u"$"_s;
        const FieldScripts::Scripts s = FieldScripts::forRule(r);
        QCOMPARE(s.format, u"AFNumber_Format(2, 0, 2, 0, \"$\", true);"_s);
        QCOMPARE(s.keystroke, u"AFNumber_Keystroke(2, 0, 2, 0, \"$\", true);"_s);
        const Rule back = roundTrip(r);
        QCOMPARE(back.kind, Rule::Kind::Number);
        QCOMPARE(back.negativeStyle, 2);
        QCOMPARE(back.currency, u"$"_s);
        QVERIFY(back.currencyFirst);
        QCOMPARE(FieldFormat::shown(back, u"-1234.5"_s), u"($1,234.50)"_s);
    }

    void euroAfter()
    {
        Rule r;
        r.kind = Rule::Kind::Number;
        r.separatorStyle = 2;
        r.currency = u" €"_s;
        r.currencyFirst = false;
        const Rule back = roundTrip(r);
        QCOMPARE(back.separatorStyle, 2);
        QCOMPARE(back.currency, u" €"_s);
        QVERIFY(!back.currencyFirst);
    }

    void percent()
    {
        Rule r;
        r.kind = Rule::Kind::Percent;
        r.decimals = 1;
        const Rule back = roundTrip(r);
        QCOMPARE(back.kind, Rule::Kind::Percent);
        QCOMPARE(back.decimals, 1);
    }

    void dateAndTime()
    {
        Rule d;
        d.kind = Rule::Kind::Date;
        d.pattern = u"dd.mm.yyyy"_s;
        QCOMPARE(FieldScripts::forRule(d).format, u"AFDate_FormatEx(\"dd.mm.yyyy\");"_s);
        QCOMPARE(roundTrip(d).pattern, u"dd.mm.yyyy"_s);

        Rule t;
        t.kind = Rule::Kind::Time;
        t.pattern = u"h:MM tt"_s;
        QCOMPARE(roundTrip(t).kind, Rule::Kind::Time);
        QCOMPARE(roundTrip(t).pattern, u"h:MM tt"_s);
    }

    void specialsAndMask()
    {
        for (int special = 0; special <= 3; ++special) {
            Rule r;
            r.kind = Rule::Kind::Special;
            r.special = special;
            QCOMPARE(roundTrip(r).special, special);
        }
        Rule m;
        m.kind = Rule::Kind::Mask;
        m.mask = u"AA-9999"_s;
        QCOMPARE(roundTrip(m).kind, Rule::Kind::Mask);
        QCOMPARE(roundTrip(m).mask, u"AA-9999"_s);
    }

    void range()
    {
        Rule r;
        r.kind = Rule::Kind::Number;
        r.decimals = 0;
        r.minimum = 18;
        r.maximum = 120.5;
        QCOMPARE(FieldScripts::forRule(r).validate, u"AFRange_Validate(true, 18, true, 120.5);"_s);
        Rule back = roundTrip(r);
        QCOMPARE(back.minimum, std::optional(18.0));
        QCOMPARE(back.maximum, std::optional(120.5));

        Rule low; // at least, no most; a range with no format
        low.minimum = -3;
        back = roundTrip(low);
        QCOMPARE(back.kind, Rule::Kind::None);
        QCOMPARE(back.minimum, std::optional(-3.0));
        QVERIFY(!back.maximum);
    }

    void noneWritesNothing()
    {
        const FieldScripts::Scripts s = FieldScripts::forRule(Rule());
        QVERIFY(s.keystroke.isEmpty() && s.format.isEmpty() && s.validate.isEmpty());
        QVERIFY(FieldScripts::forCalculation(Calculation()).isEmpty());
    }

    void simpleCalculate()
    {
        Calculation c;
        c.kind = Calculation::Kind::Simple;
        c.operation = u"sum"_s;
        c.fields = {u"Line.1"_s, u"Line \"2\""_s};
        const QString script = FieldScripts::forCalculation(c);
        QCOMPARE(script, u"AFSimple_Calculate(\"SUM\", new Array (\"Line.1\", \"Line \\\"2\\\"\"));"_s);
        const Calculation back = FieldCalc::parse(script);
        QCOMPARE(back.kind, Calculation::Kind::Simple);
        QCOMPARE(back.operation, u"SUM"_s);
        QCOMPARE(back.fields, c.fields);
    }

    void notation()
    {
        Calculation c;
        c.kind = Calculation::Kind::Notation;
        c.expression = u"(Qty * Price + Ship\\ ping) / 2 - .5"_s;
        const QString script = FieldScripts::forCalculation(c);
        QCOMPARE(script,
                 u"/** BVCALC (Qty * Price + Ship\\ ping) / 2 - .5 EVCALC **/ event.value = ( AFMakeNumber(getField(\"Qty\").value) * "
                 "AFMakeNumber(getField(\"Price\").value) + AFMakeNumber(getField(\"Ship ping\").value) ) / 2 - .5;"_s);
        const Calculation back = FieldCalc::parse(script);
        QCOMPARE(back.kind, Calculation::Kind::Notation);
        QCOMPARE(back.expression, c.expression);
        // Kachet works it out the same way the JavaScript does.
        const auto v = FieldCalc::evaluate(back, [](const QString &n) {
            if (n == u"Qty"_s)
                return QStringList{u"3"_s};
            if (n == u"Price"_s)
                return QStringList{u"$2.00"_s};
            return QStringList{u"4"_s};
        });
        QCOMPARE(v, std::optional(4.5));
    }

    void badNotationWritesNothing()
    {
        for (const QString &e : {u"Qty *"_s, u"(a + b"_s, u"a EVCALC b"_s, u"a */ b"_s, QString()}) {
            Calculation c;
            c.kind = Calculation::Kind::Notation;
            c.expression = e;
            QVERIFY2(FieldScripts::forCalculation(c).isEmpty(), qPrintable(e));
        }
    }
};

QTEST_GUILESS_MAIN(FieldScriptsTest)
#include "fieldscriptstest.moc"
