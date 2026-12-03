// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"

#include <QGraphicsView>
#include <QHash>
#include <QImage>
#include <QList>
#include <QSet>
#include <QTimer>

#include <memory>
#include <optional>

namespace Poppler
{
class Document;
}
class FieldItem;
class QGraphicsPixmapItem;
class QGraphicsRectItem;
class QUndoStack;

// Shows the PDF's pages one under the other, with the fields being designed on top.
// Scene units are points; each page's items are in points on the page as shown (origin
// top left, y down), the way the field specs hold them until saving.
//
// The pages are only drawn on screen (Poppler); nothing here changes the PDF.
class PageView : public QGraphicsView
{
    Q_OBJECT
public:
    explicit PageView(QWidget *parent = nullptr);
    ~PageView() override;

    bool load(const QByteArray &pdf, QString *error);

    // A field of the form Blankett can't change: shown in grey, its name kept.
    struct LockedBox {
        QString name;
        int page = 0;
        QRectF rect; // points on the page as shown
        QString reason;
    };
    // The form's own fields, as opened: `fields` become editable like new ones (rects in
    // points on the page as shown), `locked` are only shown, and `calculationOrder` (indexes
    // into `fields`) is the form's own. Not an undo step.
    void setForm(const QList<FieldSpec> &fields, const QList<LockedBox> &locked, const QList<int> &calculationOrder = {});
    void clear();
    bool isEmpty() const { return m_pages.isEmpty(); }
    int pageCount() const { return int(m_pages.size()); }
    QSizeF pageSize(int page) const;
    // Where a point of a page (in points, as shown) is in the view's widget, for tests.
    QPoint viewPosOf(int page, QPointF pagePos) const;
    // The picture of a page as last rendered (empty if it isn't), for tests.
    QImage pagePicture(int page) const;

    // The page being looked at: the one a third of the way down the window.
    int currentPage() const { return m_currentPage; }
    // Scrolls so the page's top is at the top of the window.
    void goToPage(int page);
    // A small picture of a page `width` pixels wide, with the fields on it, for the Pages
    // panel. The page itself is rendered once per width and kept.
    QImage thumbnail(int page, int width) const;

    // The kind of field the next drag (or click) on a page draws; nothing for selecting.
    void setTool(std::optional<FieldSpec::Kind> kind);
    std::optional<FieldSpec::Kind> tool() const { return m_tool; }

    // The designed fields, in the order they were added.
    QList<FieldItem *> fields() const;

    // The fields that calculate, in the order they are worked out: the order set (or the
    // form's own), then any others in the order they were added.
    QList<int> calculationOrder() const;
    // Sets the order as one undo step (nothing if it's the same).
    void setCalculationOrder(const QList<int> &ids);
    // For the undo command.
    void applyCalculationOrder(const QList<int> &ids);
    FieldItem *field(int id) const { return m_fields.value(id); }
    // The one selected field, if exactly one is.
    FieldItem *selectedField() const;
    // Every selected field, in the order they were added.
    QList<FieldItem *> selectedFields() const;
    void selectField(int id);
    // Selects these fields only, and scrolls to the first.
    void selectFields(const QList<int> &ids);

    // Copies the selected fields, for pasting here or into another PDF opened later. How
    // many of them have their own JavaScript, which isn't copied.
    int copySelected();
    // Copies the selected fields, then removes them as one undo step.
    int cutSelected();
    // Whether fields copied in Blankett are what the clipboard holds now.
    bool canPaste() const;
    // Pastes the copied fields on the page being looked at, where they were on theirs (a
    // little down and right if that's on top of fields already there), as one undo step.
    // Their names count on from the originals'. The new fields' ids; they are selected.
    QList<int> paste();
    // Copies the selected fields just below themselves, as one undo step. Duplicating
    // the copies again, once they have been moved, moves the next copies as far again: a
    // row moved to the next line makes the next row on the line after. The new ids.
    QList<int> duplicateSelected();

    // Adds a field as one undo step; its id.
    int addField(const FieldSpec &spec, const QString &undoText);
    // Changes a field as one undo step (nothing if `spec` is the same).
    void changeField(int id, const FieldSpec &spec, const QString &undoText);
    void removeSelected();

    struct Renamed {
        int calculations = 0; // other fields whose calculation now uses the new name
        bool unchecked = false; // fields Blankett can't read may still use the old name
    };
    // Renames field `id` as one undo step: a radio button of the form's own group renames
    // the whole group, and calculations using the old name use the new one (once no field
    // is left with the old name).
    Renamed renameField(int id, const QString &name);
    // Draws a field of `kind` at its usual size, centred on a point of a page.
    int placeField(FieldSpec::Kind kind, int page, QPointF centre);
    int drawField(FieldSpec::Kind kind, int page, const QRectF &box);

    // Names of the form's locked fields; no other field can take them.
    QSet<QString> lockedFieldNames() const { return m_lockedNames; }
    // Whether `name` can be given to field `id` (another field of the same name is only
    // fine when both are radio buttons: they make one group).
    bool nameAvailable(const QString &name, int id, FieldSpec::Kind kind) const;
    // A free name for a new field, the way Acrobat names them: Text1, Check Box2...
    QString newName(FieldSpec::Kind kind) const;
    static QSizeF usualSize(FieldSpec::Kind kind);

    QUndoStack *undoStack() const { return m_undo; }

    qreal zoom() const { return m_zoom; }
    void setZoom(qreal zoom);
    void zoomIn();
    void zoomOut();
    void fitWidth();

    // For the undo commands: puts field `id` in `state`, or removes it if nothing.
    void applyState(int id, const std::optional<FieldSpec> &state);

Q_SIGNALS:
    void modified();
    // The selection changed, or the selected field did: show its properties again.
    void selectedFieldChanged();
    void toolChanged();
    void zoomChanged(qreal zoom);
    // A document was opened or closed: the pages are others.
    void pagesChanged();
    void currentPageChanged(int page);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void layoutPages();
    // Renders the pages on and near the screen at the current zoom, and frees pictures of
    // pages far away, so long documents stay light.
    void renderPages();
    int pageAt(QPointF scenePos, QPointF *pagePos) const;
    void nudgeSelected(QPointF delta);
    void removeFields(const QList<FieldItem *> &fields, const QString &undoText);
    // Copies of `originals` (each with its page and box) added as one undo step.
    QList<int> addCopies(const QList<FieldSpec> &originals, const QSet<QString> &wholeGroups, const QString &undoText);
    // Moves boxes that went past a page's edge back onto it, keeping each page's boxes
    // where they are to each other as far as the page allows.
    void fitOnPages(QList<FieldSpec> &specs) const;
    void updateCurrentPage();

    std::unique_ptr<Poppler::Document> m_document;
    QList<QGraphicsRectItem *> m_pages;
    QList<QGraphicsPixmapItem *> m_pictures;
    QList<qreal> m_renderedScale; // per page: device pixels per point, 0 = none
    QHash<int, FieldItem *> m_fields;
    int m_nextId = 1;
    QSet<QString> m_lockedNames;
    // Ids in the order set; a field no longer there or no longer calculating is passed
    // over, so undoing its removal puts it back in its place.
    QList<int> m_calculationOrder;
    // The last duplicate: the fields copied and their copies, in pairs.
    QList<int> m_duplicatedFrom;
    QList<int> m_duplicates;
    std::optional<FieldSpec::Kind> m_tool;
    QGraphicsRectItem *m_rubberBand = nullptr;
    int m_rubberPage = -1;
    QPointF m_rubberStart;
    qreal m_zoom = 1.0;
    bool m_fitWidth = true; // follow the window's width until zoomed by hand
    QTimer m_renderTimer;
    int m_currentPage = -1;
    mutable QHash<int, QImage> m_thumbnailBase; // page -> rendered page, at m_thumbnailWidth
    mutable int m_thumbnailWidth = 0;
    QUndoStack *m_undo;
};
