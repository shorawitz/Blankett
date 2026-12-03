// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fieldcopy.h"

#include "fieldrename.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace FieldCopy
{
QString nextName(const QString &name, const std::function<bool(const QString &)> &taken)
{
    static const QRegularExpression numbered(u"^(.*?)(\\d{1,15})$"_s);
    QString stem;
    qsizetype width = 0;
    qint64 n = 1;
    if (const QRegularExpressionMatch m = numbered.match(name); m.hasMatch()) {
        stem = m.captured(1);
        width = m.capturedLength(2);
        n = m.captured(2).toLongLong();
    } else {
        // In the name's own style: first_name_2, Unit Price 2.
        stem = name + (name.contains(u'_') && !name.contains(u' ') ? u"_"_s : u" "_s);
    }
    for (qint64 k = n + 1;; ++k) {
        const QString candidate = stem + QString::number(k).rightJustified(width, u'0');
        if (!taken(candidate))
            return candidate;
    }
}

QList<FieldSpec> make(const QList<FieldSpec> &originals, const QSet<QString> &wholeGroups, const Target &target)
{
    using Kind = FieldSpec::Kind;
    QSet<QString> given; // names the copies have taken
    QHash<QString, QString> newName; // original name -> the copies' name
    QSet<QString> joining; // radio groups the copies join
    auto isGroup = [](const FieldSpec &f) {
        return f.kind == Kind::Radio;
    };

    // Names still free where the copies go are kept (fields cut and pasted, or copied
    // from another form); the rest count on.
    for (int pass = 0; pass < 2; ++pass) {
        for (const FieldSpec &f : originals) {
            if (newName.contains(f.name))
                continue;
            if (pass == 0) {
                if (isGroup(f) && !target.groupExports(f.name).isEmpty()) {
                    // A group of one button is no choice yet: its copy joins it.
                    const auto buttons = std::count_if(originals.cbegin(), originals.cend(), [&](const FieldSpec &o) {
                        return isGroup(o) && o.name == f.name;
                    });
                    if (wholeGroups.contains(f.name) && buttons > 1)
                        continue;
                    joining.insert(f.name);
                } else if (given.contains(f.name) || !target.nameFree(f.name, isGroup(f) ? Kind::Text : f.kind)) {
                    continue;
                }
                newName.insert(f.name, f.name);
                given.insert(f.name);
                continue;
            }
            const QString name = nextName(f.name, [&](const QString &candidate) {
                return given.contains(candidate) || !target.nameFree(candidate, Kind::Text);
            });
            newName.insert(f.name, name);
            given.insert(name);
        }
    }

    // A calculation among the copied fields uses the copies.
    QHash<QString, QString> renamed;
    for (auto it = newName.cbegin(); it != newName.cend(); ++it)
        if (it.key() != it.value())
            renamed.insert(it.key(), it.value());

    QHash<QString, QStringList> exports; // per group joined: its choices so far
    QList<FieldSpec> out;
    for (const FieldSpec &f : originals) {
        FieldSpec c = f;
        c.origin = {};
        c.customScripts = false;
        c.ownCalculation = false;
        c.name = newName.value(f.name);
        if (joining.contains(f.name)) {
            // Another choice of the same group, not yet chosen.
            if (!exports.contains(f.name))
                exports.insert(f.name, target.groupExports(f.name));
            QStringList &taken = exports[f.name];
            c.exportValue = nextName(f.exportValue, [&](const QString &candidate) {
                return taken.contains(candidate);
            });
            taken << c.exportValue;
            c.checked = false;
        }
        if (!renamed.isEmpty())
            c.calculation = FieldRename::renamed(c.calculation, renamed);
        out << c;
    }
    return out;
}
}
