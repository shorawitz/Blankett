// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pageview.h"

#include "fielditem.h"
#include "fieldrename.h"

#include <KLocalizedString>

#include <QGraphicsPixmapItem>
#include <QGraphicsRectItem>
#include <QGraphicsScene>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyleOptionGraphicsItem>
#include <QUndoCommand>
#include <QUndoStack>
#include <QWheelEvent>

#include <poppler-form.h>
#include <poppler-qt6.h>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal PageGap = 12;
constexpr qreal DragThreshold = 3; // points: less than this is a click, not a drag

// One step on the undo stack: a field from one state to another, where no state means
// the field isn't there (so adding and removing are the same command).
class FieldCommand : public QUndoCommand
{
public:
    FieldCommand(PageView *view, int id, std::optional<FieldSpec> before, std::optional<FieldSpec> after, const QString &text)
        : QUndoCommand(text)
        , m_view(view)
        , m_id(id)
        , m_before(std::move(before))
        , m_after(std::move(after))
    {
    }
    void redo() override { m_view->applyState(m_id, m_after); }
    void undo() override { m_view->applyState(m_id, m_before); }

private:
    PageView *m_view;
    int m_id;
    std::optional<FieldSpec> m_before;
    std::optional<FieldSpec> m_after;
};

class OrderCommand : public QUndoCommand
{
public:
    OrderCommand(PageView *view, QList<int> before, QList<int> after)
        : QUndoCommand(i18nc("@action undo", "Change Calculation Order"))
        , m_view(view)
        , m_before(std::move(before))
        , m_after(std::move(after))
    {
    }
    void redo() override { m_view->applyCalculationOrder(m_after); }
    void undo() override { m_view->applyCalculationOrder(m_before); }

private:
    PageView *m_view;
    QList<int> m_before;
    QList<int> m_after;
};

bool sameSpec(const FieldSpec &a, const FieldSpec &b)
{
    auto rule = [](const FieldFormat::Rule &r) {
        return std::tie(r.kind, r.decimals, r.separatorStyle, r.negativeStyle, r.currency, r.currencyFirst, r.pattern, r.special, r.mask, r.minimum, r.maximum);
    };
    auto calc = [](const FieldCalc::Calculation &c) {
        return std::tie(c.kind, c.operation, c.fields, c.expression);
    };
    auto rest = [](const FieldSpec &s) {
        return std::tie(s.kind, s.name, s.tooltip, s.page, s.required, s.readOnly, s.noExport, s.multiline, s.password, s.doNotScroll, s.comb, s.maxLength,
                        s.fontSize, s.align, s.value, s.options, s.editable, s.sorted, s.multiSelect, s.exportValue, s.checked, s.border, s.background);
    };
    return a.rect == b.rect && rest(a) == rest(b) && rule(a.format) == rule(b.format) && calc(a.calculation) == calc(b.calculation);
}
} // namespace

PageView::PageView(QWidget *parent)
    : QGraphicsView(parent)
    , m_undo(new QUndoStack(this))
{
    setScene(new QGraphicsScene(this));
    setBackgroundBrush(palette().color(QPalette::Dark));
    setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
    setDragMode(NoDrag);
    setFocusPolicy(Qt::StrongFocus);
    m_renderTimer.setSingleShot(true);
    m_renderTimer.setInterval(30);
    connect(&m_renderTimer, &QTimer::timeout, this, &PageView::renderPages);
    connect(verticalScrollBar(), &QScrollBar::valueChanged, &m_renderTimer, qOverload<>(&QTimer::start));
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &PageView::updateCurrentPage);
    connect(scene(), &QGraphicsScene::selectionChanged, this, &PageView::selectedFieldChanged);
    connect(m_undo, &QUndoStack::indexChanged, this, &PageView::modified);
}

PageView::~PageView()
{
    // The undo stack, the scene and its items go after this; nothing should call back
    // into the view as they do.
    disconnect(scene(), nullptr, this, nullptr);
    disconnect(m_undo, nullptr, this, nullptr);
}

bool PageView::load(const QByteArray &pdf, QString *error)
{
    std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(pdf);
    if (!doc || doc->isLocked()) {
        if (error)
            *error = doc ? i18nc("@info", "This PDF is protected with a password.") : i18nc("@info", "This file can’t be read as a PDF.");
        return false;
    }
    clear();
    m_document = std::move(doc);
    m_document->setRenderHint(Poppler::Document::Antialiasing);
    m_document->setRenderHint(Poppler::Document::TextAntialiasing);
    // Other annotations are hidden on screen only: they stay in the file. (This hides
    // no fields: Poppler draws those whatever the hint says. setForm() hides them.)
    m_document->setRenderHint(Poppler::Document::HideAnnotations);
    for (int i = 0; i < m_document->numPages(); ++i) {
        std::unique_ptr<Poppler::Page> page = m_document->page(i);
        const QSizeF size = page ? page->pageSizeF() : QSizeF(612, 792);
        auto *item = new QGraphicsRectItem(QRectF(QPointF(0, 0), size));
        item->setBrush(Qt::white);
        item->setPen(Qt::NoPen);
        scene()->addItem(item);
        auto *picture = new QGraphicsPixmapItem(item);
        picture->setTransformationMode(Qt::SmoothTransformation);
        m_pages << item;
        m_pictures << picture;
        m_renderedScale << 0;
    }
    layoutPages();
    m_fitWidth = true;
    fitWidth();
    verticalScrollBar()->setValue(verticalScrollBar()->minimum()); // a new document starts at its first page
    Q_EMIT pagesChanged();
    updateCurrentPage();
    return true;
}

void PageView::clear()
{
    setTool(std::nullopt);
    m_undo->clear();
    m_rubberBand = nullptr;
    m_fields.clear();
    m_lockedNames.clear();
    m_calculationOrder.clear();
    scene()->clear();
    m_pages.clear();
    m_pictures.clear();
    m_renderedScale.clear();
    m_document.reset();
    m_nextId = 1;
    m_currentPage = -1;
    m_thumbnailBase.clear();
    Q_EMIT pagesChanged();
    Q_EMIT selectedFieldChanged();
}

QSizeF PageView::pageSize(int page) const
{
    return page >= 0 && page < m_pages.size() ? m_pages.at(page)->rect().size() : QSizeF();
}

QPoint PageView::viewPosOf(int page, QPointF pagePos) const
{
    return page >= 0 && page < m_pages.size() ? mapFromScene(m_pages.at(page)->mapToScene(pagePos)) : QPoint();
}

void PageView::setForm(const QList<FieldSpec> &fields, const QList<LockedBox> &locked, const QList<int> &calculationOrder)
{
    const int first = m_nextId;
    for (const FieldSpec &f : fields)
        applyState(m_nextId++, f);
    m_calculationOrder.clear();
    for (int i : calculationOrder)
        if (i >= 0 && i < fields.size())
            m_calculationOrder << first + i;
    for (const LockedBox &l : locked)
        m_lockedNames.insert(l.name);
    // The form's own fields are drawn as items on top, where they can move; drawn into the
    // page too, they would leave their old look behind when moved. Only on screen: the
    // file isn't changed. Locked fields don't move, so they keep their own look.
    if (m_document) {
        for (int i = 0; i < m_document->numPages(); ++i) {
            const std::unique_ptr<Poppler::Page> page = m_document->page(i);
            if (!page)
                continue;
            for (const std::unique_ptr<Poppler::FormField> &f : page->formFields())
                if (!m_lockedNames.contains(f->fullyQualifiedName()))
                    f->setVisible(false);
        }
        std::fill(m_renderedScale.begin(), m_renderedScale.end(), 0);
        m_thumbnailBase.clear();
        m_renderTimer.start();
    }
    for (const LockedBox &l : locked) {
        if (l.page < 0 || l.page >= m_pages.size())
            continue;
        auto *item = new QGraphicsRectItem(l.rect, m_pages.at(l.page));
        item->setPen(QPen(QColor(127, 140, 141), 0, Qt::DashLine));
        item->setBrush(QColor(127, 140, 141, 40));
        item->setToolTip(i18nc("@info:tooltip field name: why it can't be changed", "%1: %2", l.name, l.reason));
        item->setZValue(5);
    }
}

void PageView::layoutPages()
{
    qreal y = PageGap;
    qreal widest = 0;
    for (QGraphicsRectItem *page : std::as_const(m_pages))
        widest = std::max(widest, page->rect().width());
    for (QGraphicsRectItem *page : std::as_const(m_pages)) {
        page->setPos((widest - page->rect().width()) / 2, y);
        y += page->rect().height() + PageGap;
    }
    scene()->setSceneRect(QRectF(-PageGap, 0, widest + 2 * PageGap, y));
}

void PageView::renderPages()
{
    if (!m_document)
        return;
    const qreal scale = m_zoom * devicePixelRatioF();
    const QRectF shown = mapToScene(viewport()->rect()).boundingRect();
    const qreal screen = shown.height();
    const QRectF near = shown.adjusted(0, -screen, 0, screen);
    const QRectF far = shown.adjusted(0, -3 * screen, 0, 3 * screen);
    for (qsizetype i = 0; i < m_pages.size(); ++i) {
        const QRectF area = m_pages.at(i)->sceneBoundingRect();
        QGraphicsPixmapItem *picture = m_pictures.at(i);
        if (area.intersects(near)) {
            if (qFuzzyCompare(m_renderedScale.at(i), scale))
                continue;
            std::unique_ptr<Poppler::Page> page = m_document->page(int(i));
            if (!page)
                continue;
            // Viewers draw the form's own fields; here they are shown as grey boxes instead.
            picture->setPixmap(QPixmap::fromImage(page->renderToImage(72.0 * scale, 72.0 * scale)));
            picture->setScale(1.0 / scale);
            m_renderedScale[i] = scale;
        } else if (!area.intersects(far) && m_renderedScale.at(i) > 0) {
            picture->setPixmap(QPixmap());
            m_renderedScale[i] = 0;
        }
    }
}

void PageView::setTool(std::optional<FieldSpec::Kind> kind)
{
    if (m_tool == kind)
        return;
    m_tool = kind;
    viewport()->setCursor(kind ? Qt::CrossCursor : Qt::ArrowCursor);
    Q_EMIT toolChanged();
}

QList<FieldItem *> PageView::fields() const
{
    QList<int> ids = m_fields.keys();
    std::sort(ids.begin(), ids.end());
    QList<FieldItem *> out;
    for (int id : ids)
        out << m_fields.value(id);
    return out;
}

FieldItem *PageView::selectedField() const
{
    FieldItem *found = nullptr;
    for (QGraphicsItem *item : scene()->selectedItems()) {
        auto *f = dynamic_cast<FieldItem *>(item);
        if (!f)
            continue;
        if (found)
            return nullptr;
        found = f;
    }
    return found;
}

void PageView::selectField(int id)
{
    scene()->clearSelection();
    if (FieldItem *f = field(id)) {
        f->setSelected(true);
        ensureVisible(f, 40, 40);
    }
}

int PageView::addField(const FieldSpec &spec, const QString &undoText)
{
    const int id = m_nextId++;
    m_undo->push(new FieldCommand(this, id, std::nullopt, spec, undoText));
    selectField(id);
    return id;
}

void PageView::changeField(int id, const FieldSpec &spec, const QString &undoText)
{
    FieldItem *f = field(id);
    if (!f)
        return;
    if (sameSpec(f->spec(), spec)) {
        f->setSpec(spec); // puts a dragged box back where it was, if it wasn't moved
        return;
    }
    m_undo->push(new FieldCommand(this, id, f->spec(), spec, undoText));
}

void PageView::removeSelected()
{
    QList<FieldItem *> selected;
    for (QGraphicsItem *item : scene()->selectedItems())
        if (auto *f = dynamic_cast<FieldItem *>(item))
            selected << f;
    if (selected.isEmpty())
        return;
    m_undo->beginMacro(selected.size() == 1 ? i18nc("@action undo", "Remove Field") : i18nc("@action undo", "Remove Fields"));
    for (FieldItem *f : std::as_const(selected))
        m_undo->push(new FieldCommand(this, f->id(), f->spec(), std::nullopt, QString()));
    m_undo->endMacro();
}

QList<int> PageView::calculationOrder() const
{
    QList<int> out;
    for (int id : m_calculationOrder)
        if (const FieldItem *f = field(id); f && f->spec().calculates() && !out.contains(id))
            out << id;
    for (const FieldItem *f : fields())
        if (f->spec().calculates() && !out.contains(f->id()))
            out << f->id();
    return out;
}

void PageView::setCalculationOrder(const QList<int> &ids)
{
    if (ids == calculationOrder())
        return;
    m_undo->push(new OrderCommand(this, m_calculationOrder, ids));
}

void PageView::applyCalculationOrder(const QList<int> &ids)
{
    m_calculationOrder = ids;
    Q_EMIT modified();
    Q_EMIT selectedFieldChanged();
}

PageView::Renamed PageView::renameField(int id, const QString &name)
{
    Renamed result;
    FieldItem *f = field(id);
    if (!f || f->spec().name == name)
        return result;
    const QString oldName = f->spec().name;
    const FieldRef origin = f->spec().origin;
    const bool wholeGroup = f->spec().kind == FieldSpec::Kind::Radio && !origin.isNew();
    auto isRenamed = [&](const FieldItem *other) {
        if (other == f)
            return true;
        return wholeGroup && other->spec().kind == FieldSpec::Kind::Radio && other->spec().origin.field == origin.field
            && other->spec().origin.fieldGen == origin.fieldGen;
    };

    const QList<FieldItem *> all = fields();
    // A new radio button leaving its group leaves the others with the old name: the
    // calculations still mean them.
    bool oldNameLeft = false;
    for (const FieldItem *other : all)
        oldNameLeft = oldNameLeft || (!isRenamed(other) && other->spec().name == oldName);

    m_undo->beginMacro(i18nc("@action undo", "Rename Field"));
    for (FieldItem *item : all) {
        FieldSpec s = item->spec();
        if (isRenamed(item))
            s.name = name;
        if (!oldNameLeft && !s.customScripts && FieldRename::uses(s.calculation, oldName)) {
            s.calculation = FieldRename::renamed(s.calculation, oldName, name);
            if (!isRenamed(item))
                ++result.calculations;
        }
        changeField(item->id(), s, QString());
    }
    m_undo->endMacro();

    // Their own JavaScript, and fields Blankett can't change, are never rewritten.
    result.unchecked = !oldNameLeft && !m_lockedNames.isEmpty();
    for (const FieldItem *other : all)
        result.unchecked = result.unchecked || (!oldNameLeft && other->spec().customScripts);
    return result;
}

void PageView::applyState(int id, const std::optional<FieldSpec> &state)
{
    FieldItem *f = field(id);
    if (!state) {
        if (f) {
            m_fields.remove(id);
            const bool wasSelected = f->isSelected();
            delete f;
            if (wasSelected)
                Q_EMIT selectedFieldChanged();
        }
        return;
    }
    if (state->page < 0 || state->page >= m_pages.size())
        return;
    if (!f) {
        f = new FieldItem(this, id, m_pages.at(state->page));
        m_fields.insert(id, f);
    } else if (f->parentItem() != m_pages.at(state->page)) {
        f->setParentItem(m_pages.at(state->page));
    }
    f->setSpec(*state);
    if (f->isSelected())
        Q_EMIT selectedFieldChanged();
}

QSizeF PageView::usualSize(FieldSpec::Kind kind)
{
    switch (kind) {
    case FieldSpec::Kind::Text:
    case FieldSpec::Kind::ComboBox:
        return {144, 18};
    case FieldSpec::Kind::CheckBox:
    case FieldSpec::Kind::Radio:
        return {12, 12};
    case FieldSpec::Kind::ListBox:
        return {144, 54};
    case FieldSpec::Kind::Signature:
        return {198, 58}; // 2.75 x 0.8 inches, as in Kachet
    }
    return {144, 18};
}

QString PageView::newName(FieldSpec::Kind kind) const
{
    QString stem;
    switch (kind) {
    case FieldSpec::Kind::Text:
        stem = u"Text"_s;
        break;
    case FieldSpec::Kind::CheckBox:
        stem = u"Check Box"_s;
        break;
    case FieldSpec::Kind::Radio:
        stem = u"Group"_s;
        break;
    case FieldSpec::Kind::ComboBox:
        stem = u"Dropdown"_s;
        break;
    case FieldSpec::Kind::ListBox:
        stem = u"List Box"_s;
        break;
    case FieldSpec::Kind::Signature:
        stem = u"Signature"_s;
        break;
    }
    // Field names aren't translated: they are what the form's scripts refer to.
    for (int n = 1;; ++n) {
        const QString name = stem + QString::number(n);
        bool taken = m_lockedNames.contains(name);
        for (const FieldItem *f : std::as_const(m_fields))
            taken = taken || f->spec().name == name;
        if (!taken)
            return name;
    }
}

bool PageView::nameAvailable(const QString &name, int id, FieldSpec::Kind kind) const
{
    if (name.trimmed().isEmpty() || name.split(u'.').contains(QString()))
        return false;
    // "A" can't be both a field and the parent of "A.B", in either order.
    auto clashes = [&](const QString &other) {
        return other.startsWith(name + u'.') || name.startsWith(other + u'.');
    };
    for (const QString &existing : m_lockedNames)
        if (existing == name || clashes(existing))
            return false;
    for (const FieldItem *f : std::as_const(m_fields)) {
        if (f->id() == id)
            continue;
        const QString &other = f->spec().name;
        if (clashes(other))
            return false;
        if (other == name && !(kind == FieldSpec::Kind::Radio && f->spec().kind == FieldSpec::Kind::Radio))
            return false;
    }
    return true;
}

int PageView::placeField(FieldSpec::Kind kind, int page, QPointF centre)
{
    const QSizeF size = usualSize(kind);
    QRectF box(centre - QPointF(size.width() / 2, size.height() / 2), size);
    const QRectF bounds(QPointF(0, 0), pageSize(page));
    box.moveLeft(std::clamp(box.left(), 0.0, std::max(0.0, bounds.width() - box.width())));
    box.moveTop(std::clamp(box.top(), 0.0, std::max(0.0, bounds.height() - box.height())));
    return drawField(kind, page, box);
}

int PageView::drawField(FieldSpec::Kind kind, int page, const QRectF &box)
{
    FieldSpec spec;
    spec.kind = kind;
    spec.page = page;
    spec.rect = box.normalized().intersected(QRectF(QPointF(0, 0), pageSize(page)));
    spec.name = newName(kind);
    if (kind == FieldSpec::Kind::Radio)
        spec.exportValue = u"Choice1"_s;
    if (kind == FieldSpec::Kind::ComboBox || kind == FieldSpec::Kind::ListBox)
        spec.options = {i18nc("@item first entry of a new list field", "Item 1")};
    return addField(spec, i18nc("@action undo", "Add Field"));
}

int PageView::pageAt(QPointF scenePos, QPointF *pagePos) const
{
    for (int i = 0; i < m_pages.size(); ++i) {
        const QPointF local = m_pages.at(i)->mapFromScene(scenePos);
        if (m_pages.at(i)->rect().contains(local)) {
            if (pagePos)
                *pagePos = local;
            return i;
        }
    }
    return -1;
}

void PageView::mousePressEvent(QMouseEvent *event)
{
    if (m_tool && event->button() == Qt::LeftButton) {
        QPointF pos;
        const int page = pageAt(mapToScene(event->position().toPoint()), &pos);
        if (page >= 0) {
            m_rubberPage = page;
            m_rubberStart = pos;
            m_rubberBand = new QGraphicsRectItem(QRectF(pos, QSizeF()), m_pages.at(page));
            m_rubberBand->setPen(QPen(QColor(61, 174, 233), 0, Qt::DashLine));
            m_rubberBand->setZValue(20);
        }
        event->accept();
        return;
    }
    QGraphicsView::mousePressEvent(event);
}

void PageView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_rubberBand) {
        const QPointF local = m_pages.at(m_rubberPage)->mapFromScene(mapToScene(event->position().toPoint()));
        const QRectF page = m_pages.at(m_rubberPage)->rect();
        const QPointF clamped(std::clamp(local.x(), 0.0, page.width()), std::clamp(local.y(), 0.0, page.height()));
        m_rubberBand->setRect(QRectF(m_rubberStart, clamped).normalized());
        return;
    }
    QGraphicsView::mouseMoveEvent(event);
}

void PageView::mouseReleaseEvent(QMouseEvent *event)
{
    if (m_rubberBand) {
        const QRectF box = m_rubberBand->rect();
        delete m_rubberBand;
        m_rubberBand = nullptr;
        const FieldSpec::Kind kind = *m_tool;
        setTool(std::nullopt);
        // A click places the usual size; a drag, the box dragged (but never smaller
        // than a field can sensibly be).
        if (box.width() < DragThreshold && box.height() < DragThreshold)
            placeField(kind, m_rubberPage, m_rubberStart);
        else
            drawField(kind, m_rubberPage, QRectF(box.topLeft(), box.size().expandedTo(QSizeF(FieldItem::MinimumSize, FieldItem::MinimumSize))));
        return;
    }
    QGraphicsView::mouseReleaseEvent(event);
}

void PageView::nudgeSelected(QPointF delta)
{
    FieldItem *f = selectedField();
    if (!f)
        return;
    FieldSpec spec = f->spec();
    const QRectF page(QPointF(0, 0), pageSize(spec.page));
    QRectF box = spec.rect.translated(delta);
    box.moveLeft(std::clamp(box.left(), 0.0, page.width() - box.width()));
    box.moveTop(std::clamp(box.top(), 0.0, page.height() - box.height()));
    spec.rect = box;
    changeField(f->id(), spec, i18nc("@action undo", "Move Field"));
}

void PageView::keyPressEvent(QKeyEvent *event)
{
    const qreal step = event->modifiers() & Qt::ShiftModifier ? 10 : 1;
    switch (event->key()) {
    case Qt::Key_Escape:
        if (m_tool) {
            setTool(std::nullopt);
            return;
        }
        scene()->clearSelection();
        return;
    case Qt::Key_Left:
        if (selectedField()) {
            nudgeSelected({-step, 0});
            return;
        }
        break;
    case Qt::Key_Right:
        if (selectedField()) {
            nudgeSelected({step, 0});
            return;
        }
        break;
    case Qt::Key_Up:
        if (selectedField()) {
            nudgeSelected({0, -step});
            return;
        }
        break;
    case Qt::Key_Down:
        if (selectedField()) {
            nudgeSelected({0, step});
            return;
        }
        break;
    default:
        break;
    }
    QGraphicsView::keyPressEvent(event);
}

void PageView::updateCurrentPage()
{
    if (m_pages.isEmpty())
        return;
    // The page under a point a third of the way down the window; between pages, the next.
    const QPointF probe = mapToScene(QPoint(viewport()->width() / 2, viewport()->height() / 3));
    int page = int(m_pages.size()) - 1;
    for (qsizetype i = 0; i < m_pages.size(); ++i) {
        if (probe.y() < m_pages.at(i)->sceneBoundingRect().bottom()) {
            page = int(i);
            break;
        }
    }
    if (page != m_currentPage) {
        m_currentPage = page;
        Q_EMIT currentPageChanged(page);
    }
}

void PageView::goToPage(int page)
{
    if (page < 0 || page >= m_pages.size())
        return;
    // The page's top edge, and a little of the gap above it, at the top of the window.
    const QPoint top = mapFromScene(m_pages.at(page)->scenePos() - QPointF(0, PageGap / 2));
    verticalScrollBar()->setValue(verticalScrollBar()->value() + top.y());
    renderPages();
    if (page != m_currentPage) {
        m_currentPage = page;
        Q_EMIT currentPageChanged(page);
    }
}

QImage PageView::thumbnail(int page, int width) const
{
    if (!m_document || page < 0 || page >= m_pages.size() || width <= 0)
        return {};
    if (width != m_thumbnailWidth) {
        m_thumbnailBase.clear();
        m_thumbnailWidth = width;
    }
    const QRectF area = m_pages.at(page)->rect();
    const qreal scale = width / area.width();
    QImage base = m_thumbnailBase.value(page);
    if (base.isNull()) {
        const std::unique_ptr<Poppler::Page> p = m_document->page(page);
        if (!p)
            return {};
        base = p->renderToImage(72.0 * scale, 72.0 * scale).convertToFormat(QImage::Format_ARGB32_Premultiplied);
        m_thumbnailBase.insert(page, base);
    }
    // The fields on it, painted from their items as on the page.
    QImage image = base.copy();
    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    const QStyleOptionGraphicsItem plain;
    for (QGraphicsItem *child : m_pages.at(page)->childItems()) {
        if (!child->isVisible() || child == m_pictures.at(page))
            continue;
        painter.setTransform(child->itemTransform(m_pages.at(page)) * QTransform::fromScale(scale, scale));
        child->paint(&painter, &plain, nullptr);
    }
    return image;
}

QImage PageView::pagePicture(int page) const
{
    return page >= 0 && page < m_pictures.size() ? m_pictures.at(page)->pixmap().toImage() : QImage();
}

void PageView::setZoom(qreal zoom)
{
    zoom = std::clamp(zoom, 0.25, 6.0);
    if (qFuzzyCompare(zoom, m_zoom) && !transform().isIdentity())
        return;
    // What is at the top of the view stays there: a window growing, or fitting the width
    // again, doesn't move the reader down the document.
    const qreal top = mapToScene(QPoint(0, 0)).y();
    m_zoom = zoom;
    setTransform(QTransform::fromScale(zoom, zoom));
    verticalScrollBar()->setValue(int(std::lround((top - sceneRect().top()) * zoom)));
    m_renderTimer.start();
    Q_EMIT zoomChanged(zoom);
}

void PageView::zoomIn()
{
    m_fitWidth = false;
    setZoom(m_zoom * 1.25);
}

void PageView::zoomOut()
{
    m_fitWidth = false;
    setZoom(m_zoom / 1.25);
}

void PageView::fitWidth()
{
    m_fitWidth = true;
    const qreal width = scene()->sceneRect().width();
    if (width > 0)
        setZoom((viewport()->width() - 4) / width);
}

void PageView::wheelEvent(QWheelEvent *event)
{
    if (event->modifiers() & Qt::ControlModifier) {
        event->angleDelta().y() > 0 ? zoomIn() : zoomOut();
        event->accept();
        return;
    }
    QGraphicsView::wheelEvent(event);
}

void PageView::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    if (m_fitWidth && !isEmpty())
        fitWidth();
    m_renderTimer.start();
    updateCurrentPage();
}
