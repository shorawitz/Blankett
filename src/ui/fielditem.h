// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"

#include <QGraphicsRectItem>

class PageView;

// A field being designed, drawn over its page. It sits on the page's item, so its
// position and size are in points on the page as shown (origin top left). Drag it to
// move it; drag its bottom-right corner to resize it. The view turns both into undo steps.
class FieldItem : public QGraphicsRectItem
{
public:
    FieldItem(PageView *view, int id, QGraphicsItem *page);

    int id() const { return m_id; }
    // The spec with the box as shown now (spec.rect in page-as-shown points).
    const FieldSpec &spec() const { return m_spec; }
    void setSpec(const FieldSpec &spec);

    static constexpr qreal MinimumSize = 6;

protected:
    void paint(QPainter *painter, const QStyleOptionGraphicsItem *option, QWidget *widget) override;
    void hoverMoveEvent(QGraphicsSceneHoverEvent *event) override;
    void mousePressEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseMoveEvent(QGraphicsSceneMouseEvent *event) override;
    void mouseReleaseEvent(QGraphicsSceneMouseEvent *event) override;

private:
    bool onHandle(QPointF pos) const;
    qreal handleSize() const;
    QRectF boxFromItem() const;

    PageView *m_view;
    int m_id;
    FieldSpec m_spec;
    bool m_resizing = false;
    bool m_dragging = false;
    QPointF m_pressPos;
    QRectF m_rectAtPress;
};
