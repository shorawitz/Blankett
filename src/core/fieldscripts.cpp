// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldscripts.h"

#include <QLocale>
#include <QRegularExpression>
#include <QStringList>

using namespace Qt::StringLiterals;

namespace FieldScripts
{
namespace
{
QString number(double v)
{
    return QLocale::c().toString(v, 'g', 15);
}

QString boolean(bool b)
{
    return b ? u"true"_s : u"false"_s;
}

QString call(const QString &function, const QStringList &arguments)
{
    return function + u'(' + arguments.join(u", "_s) + u");"_s;
}

// Simplified field notation as JavaScript: each field's name becomes its value as a
// number, as Acrobat writes it. Same grammar as FieldCalc's reader: numbers, names (a
// backslash takes the next character as part of the name), + - * / and brackets.
QString notationAsJavaScript(const QString &expression)
{
    static const QRegularExpression numberToken(u"\\G(\\d+\\.?\\d*|\\.\\d+)(?![\\w\\\\])"_s);
    QStringList out;
    qsizetype at = 0;
    while (at < expression.size()) {
        const QChar c = expression.at(at);
        if (c.isSpace()) {
            ++at;
            continue;
        }
        if (QStringView(u"+-*/()").contains(c)) {
            out << QString(c);
            ++at;
            continue;
        }
        if (const QRegularExpressionMatch n = numberToken.match(expression, at); n.hasMatch()) {
            out << n.captured(1);
            at = n.capturedEnd();
            continue;
        }
        QString name;
        while (at < expression.size()) {
            const QChar d = expression.at(at);
            if (d == u'\\' && at + 1 < expression.size()) {
                name += expression.at(at + 1);
                at += 2;
                continue;
            }
            if (d.isSpace() || QStringView(u"+-*/()").contains(d))
                break;
            name += d;
            ++at;
        }
        out << u"AFMakeNumber(getField(%1).value)"_s.arg(literal(name));
    }
    return out.join(u' ');
}
} // namespace

QString literal(const QString &text)
{
    QString s = text;
    s.replace(u'\\', u"\\\\"_s);
    s.replace(u'"', u"\\\""_s);
    s.replace(u'\n', u"\\n"_s);
    s.replace(u'\r', u"\\r"_s);
    return u'"' + s + u'"';
}

Scripts forRule(const FieldFormat::Rule &rule)
{
    using Kind = FieldFormat::Rule::Kind;
    Scripts s;
    switch (rule.kind) {
    case Kind::None:
        break;
    case Kind::Number: {
        // nDec, sepStyle, negStyle, currStyle (unused, always 0), strCurrency, bCurrencyPrepend
        const QStringList a = {QString::number(rule.decimals), QString::number(rule.separatorStyle), QString::number(rule.negativeStyle), u"0"_s,
                               literal(rule.currency), boolean(rule.currencyFirst)};
        s.keystroke = call(u"AFNumber_Keystroke"_s, a);
        s.format = call(u"AFNumber_Format"_s, a);
        break;
    }
    case Kind::Percent: {
        const QStringList a = {QString::number(rule.decimals), QString::number(rule.separatorStyle)};
        s.keystroke = call(u"AFPercent_Keystroke"_s, a);
        s.format = call(u"AFPercent_Format"_s, a);
        break;
    }
    case Kind::Date:
        s.keystroke = call(u"AFDate_KeystrokeEx"_s, {literal(rule.pattern)});
        s.format = call(u"AFDate_FormatEx"_s, {literal(rule.pattern)});
        break;
    case Kind::Time:
        s.keystroke = call(u"AFTime_KeystrokeEx"_s, {literal(rule.pattern)});
        s.format = call(u"AFTime_FormatEx"_s, {literal(rule.pattern)});
        break;
    case Kind::Special:
        s.keystroke = call(u"AFSpecial_Keystroke"_s, {QString::number(rule.special)});
        s.format = call(u"AFSpecial_Format"_s, {QString::number(rule.special)});
        break;
    case Kind::Mask:
        // An arbitrary mask is only checked as it is typed; the value is shown as typed.
        s.keystroke = call(u"AFSpecial_KeystrokeEx"_s, {literal(rule.mask)});
        break;
    }
    if (rule.minimum || rule.maximum)
        s.validate = call(u"AFRange_Validate"_s,
                          {boolean(rule.minimum.has_value()), number(rule.minimum.value_or(0)), boolean(rule.maximum.has_value()), number(rule.maximum.value_or(0))});
    return s;
}

QString forCalculation(const FieldCalc::Calculation &calculation)
{
    using Kind = FieldCalc::Calculation::Kind;
    switch (calculation.kind) {
    case Kind::None:
        return {};
    case Kind::Simple: {
        if (calculation.fields.isEmpty())
            return {};
        QStringList names;
        for (const QString &f : calculation.fields)
            names << literal(f);
        return u"AFSimple_Calculate(%1, new Array (%2));"_s.arg(literal(calculation.operation.toUpper()), names.join(u", "_s));
    }
    case Kind::Notation: {
        const QString expression = calculation.expression.trimmed();
        // Written only if it reads back as the same calculation.
        const QString comment = u"/** BVCALC %1 EVCALC **/"_s.arg(expression);
        if (expression.contains(u"EVCALC"_s) || expression.contains(u"*/"_s) || FieldCalc::parse(comment).kind != Kind::Notation)
            return {};
        return comment + u" event.value = "_s + notationAsJavaScript(expression) + u';';
    }
    }
    return {};
}
}
