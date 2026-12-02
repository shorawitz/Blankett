// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fielditem.h"

#include "pageview.h"

#include <KLocalizedString>

#include <QCursor>
#include <QGraphicsSceneMouseEvent>
#include <QPainter>
#include <QStyleOptionGraphicsItem>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal Handle = 7; // points: the corner square that resizes, on boxes big enough

// A short sign for the kind of field, drawn in its corner.
QString kindSign(FieldSpec::Kind kind)
{
    switch (kind) {
    case FieldSpec::Kind::Text:
        return u"T"_s;
    case FieldSpec::Kind::CheckBox:
        return u"☑"_s;
    case FieldSpec::Kind::Radio:
        return u"◉"_s;
    case FieldSpec::Kind::ComboBox:
        return u"▾"_s;
    case FieldSpec::Kind::ListBox:
        return u"☰"_s;
    case FieldSpec::Kind::Signature:
        return u"✍"_s;
    }
    return {};
}
} // namespace

FieldItem::FieldItem(PageView *view, int id, QGraphicsItem *page)
    : QGraphicsRectItem(page)
    , m_view(view)
    , m_id(id)
{
    setFlag(ItemIsSelectable);
    setFlag(ItemIsFocusable);
    setAcceptHoverEvents(true);
    setZValue(10);
}

void FieldItem::setSpec(const FieldSpec &spec)
{
    m_spec = spec;
    setPos(spec.rect.topLeft());
    setRect(QRectF(QPointF(0, 0), spec.rect.size()));
    setToolTip(spec.name);
    update();
}

void FieldItem::paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *)
{
    const QRectF r = rect();
    const QColor blue(61, 174, 233); // Breeze highlight
    // The field's own background and border, as it will print, under the designer's tint.
    if (m_spec.background.isValid())
        painter->fillRect(r, m_spec.background);
    painter->setPen(QPen(isSelected() ? blue.darker(140) : blue, 0));
    QColor fill = blue;
    fill.setAlphaF(isSelected() ? 0.35 : 0.2);
    painter->setBrush(fill);
    painter->drawRect(r);
    if (m_spec.border.isValid()) {
        painter->setPen(QPen(m_spec.border, 1)); // 1 point, inside the box, as written
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
    }
    if (m_spec.required) {
        painter->setPen(QPen(QColor(218, 68, 83), 0));
        painter->setBrush(Qt::NoBrush);
        painter->drawRect(r.adjusted(1, 1, -1, -1));
    }

    // The name, as small as needed to fit, and the kind's sign.
    painter->setPen(QColor(35, 38, 41));
    QFont font = painter->font();
    font.setPointSizeF(std::clamp(r.height() * 0.45, 3.0, 9.0));
    painter->setFont(font);
    const QString label = kindSign(m_spec.kind) + u' ' + m_spec.name;
    painter->drawText(r.adjusted(2, 0, -2, 0), Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, label);

    if (isSelected()) {
        painter->setPen(Qt::NoPen);
        painter->setBrush(blue.darker(140));
        const qreal h = handleSize();
        painter->drawRect(QRectF(r.bottomRight() - QPointF(h, h), QSizeF(h, h)));
    }
}

bool FieldItem::onHandle(QPointF pos) const
{
    const QRectF r = rect();
    const qreal h = handleSize();
    return isSelected() && QRectF(r.bottomRight() - QPointF(h, h), QSizeF(h, h)).contains(pos);
}

// A third of a small box at most, so a check box can still be grabbed by its middle.
qreal FieldItem::handleSize() const
{
    return std::min({Handle, rect().width() / 3, rect().height() / 3});
}

QRectF FieldItem::boxFromItem() const
{
    return QRectF(pos(), rect().size());
}

void FieldItem::hoverMoveEvent(QGraphicsSceneHoverEvent *event)
{
    setCursor(onHandle(event->pos()) ? Qt::SizeFDiagCursor : Qt::SizeAllCursor);
    QGraphicsRectItem::hoverMoveEvent(event);
}

void FieldItem::mousePressEvent(QGraphicsSceneMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    const bool handle = onHandle(event->pos());
    QGraphicsRectItem::mousePressEvent(event); // selection
    if (!(event->modifiers() & Qt::ControlModifier)) {
        scene()->clearSelection();
        setSelected(true);
    }
    m_resizing = handle;
    m_dragging = true;
    m_pressPos = parentItem()->mapFromScene(event->scenePos());
    m_rectAtPress = boxFromItem();
    event->accept();
}

void FieldItem::mouseMoveEvent(QGraphicsSceneMouseEvent *event)
{
    if (!m_dragging)
        return;
    const QRectF page = parentItem()->boundingRect();
    const QPointF delta = parentItem()->mapFromScene(event->scenePos()) - m_pressPos;
    if (m_resizing) {
        const qreal w = std::clamp(m_rectAtPress.width() + delta.x(), MinimumSize, page.right() - m_rectAtPress.left());
        const qreal h = std::clamp(m_rectAtPress.height() + delta.y(), MinimumSize, page.bottom() - m_rectAtPress.top());
        setRect(QRectF(0, 0, w, h));
    } else {
        // The whole box stays on the page.
        const qreal x = std::clamp(m_rectAtPress.left() + delta.x(), page.left(), page.right() - m_rectAtPress.width());
        const qreal y = std::clamp(m_rectAtPress.top() + delta.y(), page.top(), page.bottom() - m_rectAtPress.height());
        setPos(x, y);
    }
}

void FieldItem::mouseReleaseEvent(QGraphicsSceneMouseEvent *event)
{
    if (!m_dragging) {
        QGraphicsRectItem::mouseReleaseEvent(event);
        return;
    }
    m_dragging = false;
    const QRectF box = boxFromItem();
    if (box != m_spec.rect) {
        FieldSpec changed = m_spec;
        changed.rect = box;
        // The view records it as one undo step, which sets the spec back on this item.
        m_view->changeField(m_id, changed, m_resizing ? i18nc("@action undo", "Resize Field") : i18nc("@action undo", "Move Field"));
    }
    m_resizing = false;
}
