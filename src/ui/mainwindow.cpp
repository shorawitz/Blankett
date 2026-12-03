// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#include "mainwindow.h"

#include "calculationorderdialog.h"
#include "fielditem.h"
#include "formreader.h"
#include "formwriter.h"
#include "pageview.h"
#include "pdfpages.h"
#include "propertiespanel.h"
#include "thumbnailpanel.h"

#include <KActionCollection>
#include <KLocalizedString>
#include <KMessageBox>
#include <KStandardAction>

#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSaveFile>
#include <QStatusBar>
#include <QUndoStack>

using namespace Qt::StringLiterals;

MainWindow::MainWindow(QWidget *parent)
    : KXmlGuiWindow(parent)
    , m_view(new PageView(this))
{
    setCentralWidget(m_view);
    m_panel = new PropertiesPanel(m_view);
    auto *dock = new QDockWidget(i18nc("@title:window", "Field Properties"), this);
    dock->setObjectName(u"properties"_s);
    dock->setWidget(m_panel);
    dock->setMinimumWidth(280);
    addDockWidget(Qt::RightDockWidgetArea, dock);

    // The Pages panel, on the left as in Kachet; F9 shows and hides it.
    auto *pages = new QDockWidget(i18nc("@title:window", "Pages"), this);
    pages->setObjectName(u"pagesPanel"_s);
    m_pages = new ThumbnailPanel(m_view, pages);
    pages->setWidget(m_pages);
    pages->setFeatures(QDockWidget::DockWidgetClosable | QDockWidget::DockWidgetMovable);
    addDockWidget(Qt::LeftDockWidgetArea, pages);

    setupActions();
    setupGUI(Default, u"blankettui.rc"_s);
    actionCollection()->addAction(u"show_properties"_s, dock->toggleViewAction());
    QAction *showPages = pages->toggleViewAction();
    showPages->setText(i18nc("@action", "Show Pages Panel"));
    showPages->setIcon(QIcon::fromTheme(u"view-preview"_s));
    actionCollection()->addAction(u"show_pages"_s, showPages);
    actionCollection()->setDefaultShortcut(showPages, QKeySequence(Qt::Key_F9));

    connect(m_view->undoStack(), &QUndoStack::cleanChanged, this, &MainWindow::updateTitle);
    connect(m_view, &PageView::selectedFieldChanged, this, &MainWindow::updateActions);
    // Any change can make a field start or stop calculating.
    connect(m_view->undoStack(), &QUndoStack::indexChanged, this, &MainWindow::updateActions);
    // Something copied here, or anywhere else, changes what can be pasted.
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, &MainWindow::updateActions);
    connect(m_panel, &PropertiesPanel::calculationOrderRequested, this, &MainWindow::editCalculationOrder);
    connect(m_view, &PageView::toolChanged, this, [this] {
        const std::optional<FieldSpec::Kind> tool = m_view->tool();
        (tool ? m_toolActions.value(int(*tool)) : m_selectTool)->setChecked(true);
    });
    updateTitle();
    updateActions();
}

MainWindow::~MainWindow()
{
    // The view and its undo stack go after this; they shouldn't call back as they do.
    disconnect(m_view, nullptr, this, nullptr);
    disconnect(m_view->undoStack(), nullptr, this, nullptr);
    disconnect(QGuiApplication::clipboard(), nullptr, this, nullptr);
}

void MainWindow::setupActions()
{
    KActionCollection *ac = actionCollection();
    KStandardAction::open(this, &MainWindow::open, ac);
    KStandardAction::save(this, &MainWindow::save, ac);
    KStandardAction::saveAs(this, &MainWindow::saveAs, ac);
    KStandardAction::quit(this, &QWidget::close, ac);
    KStandardAction::zoomIn(m_view, &PageView::zoomIn, ac);
    KStandardAction::zoomOut(m_view, &PageView::zoomOut, ac);
    KStandardAction::fitToWidth(m_view, &PageView::fitWidth, ac);

    QAction *undo = m_view->undoStack()->createUndoAction(this);
    undo->setIcon(QIcon::fromTheme(u"edit-undo"_s));
    // The menu says what will be undone; the toolbar button stays short.
    undo->setIconText(i18nc("@action:intoolbar", "Undo"));
    ac->addAction(KStandardAction::name(KStandardAction::Undo), undo);
    ac->setDefaultShortcuts(undo, KStandardShortcut::undo());
    QAction *redo = m_view->undoStack()->createRedoAction(this);
    redo->setIcon(QIcon::fromTheme(u"edit-redo"_s));
    redo->setIconText(i18nc("@action:intoolbar", "Redo"));
    ac->addAction(KStandardAction::name(KStandardAction::Redo), redo);
    ac->setDefaultShortcuts(redo, KStandardShortcut::redo());

    // Copied fields paste as new ones, here or into another PDF opened after copying.
    auto scriptsLeftOut = [this](int count) {
        if (count > 0)
            statusBar()->showMessage(i18ncp("@info:status", "%1 of these fields has its own JavaScript, which isn’t copied.",
                                            "%1 of these fields have their own JavaScript, which isn’t copied.", count),
                                     8000);
    };
    KStandardAction::cut(this, [this, scriptsLeftOut] {
        scriptsLeftOut(m_view->cutSelected());
    }, ac);
    KStandardAction::copy(this, [this, scriptsLeftOut] {
        scriptsLeftOut(m_view->copySelected());
        updateActions();
    }, ac);
    KStandardAction::paste(m_view, &PageView::paste, ac);
    QAction *duplicate = ac->addAction(u"duplicate_field"_s);
    duplicate->setText(i18nc("@action", "Duplicate"));
    duplicate->setIcon(QIcon::fromTheme(u"edit-copy"_s));
    duplicate->setToolTip(i18nc("@info:tooltip", "Copy the selected fields just below them, with names that count on"));
    ac->setDefaultShortcut(duplicate, QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
    connect(duplicate, &QAction::triggered, m_view, &PageView::duplicateSelected);

    QAction *remove = ac->addAction(u"remove_field"_s);
    remove->setText(i18nc("@action", "Remove Field"));
    remove->setIcon(QIcon::fromTheme(u"edit-delete"_s));
    ac->setDefaultShortcut(remove, QKeySequence::Delete);
    connect(remove, &QAction::triggered, m_view, &PageView::removeSelected);

    QAction *order = ac->addAction(u"calculation_order"_s);
    order->setText(i18nc("@action", "Calculation Order…"));
    order->setIcon(QIcon::fromTheme(u"view-sort"_s));
    connect(order, &QAction::triggered, this, &MainWindow::editCalculationOrder);

    // The field tools: pick one, then drag (or click) on a page. Select is the resting state.
    m_tools = new QActionGroup(this);
    m_selectTool = ac->addAction(u"tool_select"_s);
    m_selectTool->setText(i18nc("@action", "Select"));
    m_selectTool->setIcon(QIcon::fromTheme(u"edit-select"_s));
    m_selectTool->setCheckable(true);
    m_selectTool->setChecked(true);
    m_tools->addAction(m_selectTool);
    connect(m_selectTool, &QAction::triggered, this, [this] {
        m_view->setTool(std::nullopt);
    });
    struct Tool {
        FieldSpec::Kind kind;
        const char *name;
        QString text;
        const char *icon;
    };
    const Tool tools[] = {
        {FieldSpec::Kind::Text, "add_text_field", i18nc("@action", "Text Field"), "insert-text"},
        {FieldSpec::Kind::CheckBox, "add_check_box", i18nc("@action", "Check Box"), "checkbox"},
        {FieldSpec::Kind::Radio, "add_radio_button", i18nc("@action", "Radio Button"), "radio"},
        {FieldSpec::Kind::ComboBox, "add_drop_down", i18nc("@action", "Drop-down List"), "view-list-text"},
        {FieldSpec::Kind::ListBox, "add_list_box", i18nc("@action", "List Box"), "view-list-details"},
        {FieldSpec::Kind::Signature, "add_signature_field", i18nc("@action", "Signature Field"), "document-sign"},
    };
    for (const Tool &t : tools) {
        QAction *a = ac->addAction(QString::fromLatin1(t.name));
        a->setText(t.text);
        a->setIcon(QIcon::fromTheme(QString::fromLatin1(t.icon)));
        a->setCheckable(true);
        m_tools->addAction(a);
        const FieldSpec::Kind kind = t.kind;
        connect(a, &QAction::triggered, this, [this, kind] {
            m_view->setTool(kind);
        });
        m_toolActions.insert(int(kind), a);
    }
}

void MainWindow::updateTitle()
{
    const QString name = m_openedPath.isEmpty() ? QString() : QFileInfo(m_savePath.isEmpty() ? m_openedPath : m_savePath).fileName();
    setCaption(name, !m_view->undoStack()->isClean());
}

void MainWindow::updateActions()
{
    const bool open = !m_view->isEmpty();
    for (QAction *a : m_tools->actions())
        a->setEnabled(open);
    for (const char *name : {"file_save", "file_save_as", "view_zoom_in", "view_zoom_out", "view_fit_to_width"})
        if (QAction *a = actionCollection()->action(QString::fromLatin1(name)))
            a->setEnabled(open);
    const bool selected = !m_view->selectedFields().isEmpty();
    for (const char *name : {"edit_cut", "edit_copy", "duplicate_field", "remove_field"})
        if (QAction *a = actionCollection()->action(QString::fromLatin1(name)))
            a->setEnabled(selected);
    if (QAction *paste = actionCollection()->action(u"edit_paste"_s))
        paste->setEnabled(m_view->canPaste());
    // Only an order of two or more can change.
    if (QAction *order = actionCollection()->action(u"calculation_order"_s))
        order->setEnabled(m_view->calculationOrder().size() > 1);
}

bool MainWindow::openFile(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        KMessageBox::error(this, i18nc("@info", "“%1” can’t be opened: %2", path, file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    const QList<PageGeometry> geometry = pageGeometries(bytes);
    const FormReader::Form form = FormReader::read(bytes);
    QString error;
    if (geometry.isEmpty() || !form.ok() || !m_view->load(bytes, &error)) {
        KMessageBox::error(this, !error.isEmpty() ? error : !form.ok() ? form.problem : i18nc("@info", "This file can’t be read as a PDF."));
        return false;
    }
    m_original = bytes;
    m_geometry = geometry;
    m_openedPath = QFileInfo(path).absoluteFilePath();
    m_savePath.clear();

    // The form's own fields, from the page's own coordinates to the page as shown.
    auto shown = [this](int page, const QRectF &user) {
        const PageGeometry g = m_geometry.value(page);
        return QRectF(g.fromUser(user.topLeft()), g.fromUser(user.bottomRight())).normalized();
    };
    QList<FieldSpec> fields;
    for (FieldSpec f : form.fields) {
        f.rect = shown(f.page, f.rect);
        fields << f;
    }
    QList<PageView::LockedBox> locked;
    for (const FormReader::LockedField &l : form.locked)
        locked << PageView::LockedBox{l.name, l.page, l.page >= 0 ? shown(l.page, l.rect) : QRectF(), l.reason};
    m_view->setForm(fields, locked, form.calculationOrder);

    QStringList notes;
    if (!locked.isEmpty())
        notes << i18ncp("@info:status", "%1 of the form’s fields can’t be changed here; it is shown in grey and kept as it is.",
                        "%1 of the form’s fields can’t be changed here; they are shown in grey and kept as they are.", locked.size());
    if (form.hasXfa)
        notes << i18nc("@info:status", "This form also has an XFA version, which some readers show instead of these fields.");
    if (!notes.isEmpty())
        statusBar()->showMessage(notes.join(u' '));
    else
        statusBar()->clearMessage();
    updateTitle();
    updateActions();
    return true;
}

void MainWindow::open()
{
    if (!confirmDiscard())
        return;
    const QString path = QFileDialog::getOpenFileName(this, i18nc("@title:window", "Open PDF"), QFileInfo(m_openedPath).absolutePath(),
                                                      i18nc("@item:inlistbox file type", "PDF files (*.pdf)"));
    if (!path.isEmpty())
        openFile(path);
}

QList<FieldSpec> MainWindow::fieldsToWrite() const
{
    QList<FieldSpec> out;
    for (const FieldItem *f : m_view->fields()) {
        FieldSpec s = f->spec();
        const PageGeometry g = m_geometry.value(s.page);
        // Two opposite corners are enough: a page is only ever turned by quarter turns.
        const QPointF a = g.toUser(s.rect.topLeft());
        const QPointF b = g.toUser(s.rect.bottomRight());
        s.rect = QRectF(a, b).normalized();
        out << s;
    }
    return out;
}

QList<int> MainWindow::calculationOrderToWrite() const
{
    // fieldsToWrite() is in the view's field order.
    QHash<int, int> indexOf;
    const QList<FieldItem *> all = m_view->fields();
    for (qsizetype i = 0; i < all.size(); ++i)
        indexOf.insert(all.at(i)->id(), int(i));
    QList<int> out;
    for (int id : m_view->calculationOrder())
        out << indexOf.value(id, -1);
    return out;
}

void MainWindow::editCalculationOrder()
{
    QList<QPair<int, QString>> fields;
    for (int id : m_view->calculationOrder())
        if (const FieldItem *f = m_view->field(id))
            fields << qMakePair(id, f->spec().name);
    CalculationOrderDialog dialog(fields, this);
    if (dialog.exec() == QDialog::Accepted)
        m_view->setCalculationOrder(dialog.order());
}

QString MainWindow::suggestedSavePath() const
{
    if (!m_savePath.isEmpty())
        return m_savePath;
    const QFileInfo info(m_openedPath);
    return info.absoluteDir().filePath(info.completeBaseName() + u"-form.pdf"_s);
}

bool MainWindow::saveTo(const QString &path)
{
    const FormWriter::Result result = FormWriter::writeForm(m_original, fieldsToWrite(), calculationOrderToWrite());
    if (!result.ok()) {
        KMessageBox::error(this, result.problem, i18nc("@title:window", "Not Saved"));
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(result.pdf) != result.pdf.size() || !file.commit()) {
        KMessageBox::error(this, i18nc("@info", "“%1” can’t be written: %2", path, file.errorString()), i18nc("@title:window", "Not Saved"));
        return false;
    }
    m_savePath = QFileInfo(path).absoluteFilePath();
    m_view->undoStack()->setClean();
    updateTitle();
    statusBar()->showMessage(i18ncp("@info:status", "Saved with %1 field.", "Saved with %1 fields.", m_view->fields().size()), 5000);
    return true;
}

bool MainWindow::save()
{
    if (m_view->isEmpty())
        return false;
    return m_savePath.isEmpty() ? saveAs() : saveTo(m_savePath);
}

bool MainWindow::saveAs()
{
    if (m_view->isEmpty())
        return false;
    const QString path =
        QFileDialog::getSaveFileName(this, i18nc("@title:window", "Save Form As"), suggestedSavePath(), i18nc("@item:inlistbox file type", "PDF files (*.pdf)"));
    return !path.isEmpty() && saveTo(path);
}

bool MainWindow::confirmDiscard()
{
    if (m_view->isEmpty() || m_view->undoStack()->isClean())
        return true;
    const auto answer = KMessageBox::warningTwoActionsCancel(this, i18nc("@info", "The fields have changed since they were last saved. Save them?"),
                                                              i18nc("@title:window", "Unsaved Fields"), KStandardGuiItem::save(),
                                                              KStandardGuiItem::discard());
    if (answer == KMessageBox::PrimaryAction)
        return save();
    return answer == KMessageBox::SecondaryAction;
}

bool MainWindow::queryClose()
{
    return confirmDiscard();
}
