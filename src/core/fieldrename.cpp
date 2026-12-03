// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldrename.h"

#include <QList>
#include <QRegularExpression>

using namespace Qt::StringLiterals;

namespace FieldRename
{
namespace
{
struct NameToken {
    qsizetype start;
    qsizetype end;
    QString name; // with the backslashes taken out
};

const QRegularExpression &numberToken()
{
    // As FieldCalc reads numbers: digits, not followed by a letter or backslash.
    static const QRegularExpression number(u"\\G(\\d+\\.?\\d*|\\.\\d+)(?![\\w\\\\])"_s);
    return number;
}

bool isSign(QChar c)
{
    return QStringView(u"+-*/()").contains(c);
}

// The field names in a formula and where they are, read the way FieldCalc reads them.
QList<NameToken> names(const QString &expression)
{
    QList<NameToken> out;
    qsizetype at = 0;
    while (at < expression.size()) {
        const QChar c = expression.at(at);
        if (c.isSpace() || isSign(c)) {
            ++at;
            continue;
        }
        if (const QRegularExpressionMatch n = numberToken().match(expression, at); n.hasMatch()) {
            at = n.capturedEnd();
            continue;
        }
        NameToken token{at, at, {}};
        while (at < expression.size()) {
            const QChar d = expression.at(at);
            if (d == u'\\' && at + 1 < expression.size()) {
                token.name += expression.at(at + 1);
                at += 2;
                continue;
            }
            if (d.isSpace() || isSign(d))
                break;
            token.name += d;
            ++at;
        }
        token.end = at;
        out << token;
    }
    return out;
}
} // namespace

QString inNotation(const QString &name)
{
    QString out;
    for (const QChar c : name) {
        if (c.isSpace() || isSign(c) || c == u'\\')
            out += u'\\';
        out += c;
    }
    // A name that would read as a number ("2024") starts with a backslash.
    if (const QRegularExpressionMatch n = numberToken().match(out, 0); n.hasMatch() && n.capturedEnd() == out.size())
        out.prepend(u'\\');
    return out;
}

bool uses(const FieldCalc::Calculation &calculation, const QString &name)
{
    switch (calculation.kind) {
    case FieldCalc::Calculation::Kind::Simple:
        return calculation.fields.contains(name);
    case FieldCalc::Calculation::Kind::Notation:
        for (const NameToken &t : names(calculation.expression))
            if (t.name == name)
                return true;
        return false;
    case FieldCalc::Calculation::Kind::None:
        break;
    }
    return false;
}

FieldCalc::Calculation renamed(const FieldCalc::Calculation &calculation, const QString &from, const QString &to)
{
    return renamed(calculation, QHash<QString, QString>{{from, to}});
}

FieldCalc::Calculation renamed(const FieldCalc::Calculation &calculation, const QHash<QString, QString> &newNames)
{
    FieldCalc::Calculation c = calculation;
    if (c.kind == FieldCalc::Calculation::Kind::Simple) {
        for (QString &f : c.fields)
            f = newNames.value(f, f);
        c.fields.removeDuplicates();
    } else if (c.kind == FieldCalc::Calculation::Kind::Notation) {
        const QList<NameToken> tokens = names(c.expression);
        // From the end, so the earlier positions still hold.
        for (auto t = tokens.crbegin(); t != tokens.crend(); ++t)
            if (newNames.contains(t->name))
                c.expression.replace(t->start, t->end - t->start, inNotation(newNames.value(t->name)));
    }
    return c;
}
}
