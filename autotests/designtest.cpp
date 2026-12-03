// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

// The design window: drawing fields with the mouse, changing them in the properties
// panel, undo, and the saved file read back the way a viewer reads it.

#include "calculationorderdialog.h"
#include "fieldcalc.h"
#include "fieldformat.h"
#include "fielditem.h"
#include "formwriter.h"
#include "mainwindow.h"
#include "pageview.h"
#include "propertiespanel.h"
#include "thumbnailpanel.h"

#include <KActionCollection>
#include <KColorButton>
#include <KLocalizedString>

#include <QAction>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QLineEdit>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollBar>
#include <QSpinBox>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUndoStack>

#include <poppler-form.h>
#include <poppler-link.h>
#include <poppler-qt6.h>

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFPageDocumentHelper.hh>
#include <qpdf/QPDFWriter.hh>

using namespace Qt::StringLiterals;

namespace
{
// A one-page Letter form with printed labels; `rotate` turns the page, and with
// `existingField` it already has one text field, "Name".
QByteArray makePdf(int rotate = 0, bool existingField = false)
{
    QPDF pdf;
    pdf.emptyPDF();
    auto name = [](const char *n) { return QPDFObjectHandle::newName(n); };
    QPDFObjectHandle helv = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({{"/Type", name("/Font")}, {"/Subtype", name("/Type1")}, {"/BaseFont", name("/Helvetica")}}));
    QPDFObjectHandle page = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
        {"/Type", name("/Page")},
        {"/MediaBox", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(0, 0, 612, 792))},
        {"/Resources", QPDFObjectHandle::newDictionary({{"/Font", QPDFObjectHandle::newDictionary({{"/F1", helv}})}})},
        {"/Contents", pdf.newStream("BT /F1 11 Tf 72 700 Td (Quantity:) Tj ET 130 697 m 220 697 l S\n")},
    }));
    if (rotate)
        page.replaceKey("/Rotate", QPDFObjectHandle::newInteger(rotate));
    if (existingField) {
        QPDFObjectHandle field = pdf.makeIndirectObject(QPDFObjectHandle::newDictionary({
            {"/Type", name("/Annot")}, {"/Subtype", name("/Widget")}, {"/FT", name("/Tx")}, {"/T", QPDFObjectHandle::newUnicodeString("Name")},
            {"/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(130, 740, 400, 758))}, {"/DA", QPDFObjectHandle::newUnicodeString("/Helv 0 Tf 0 g")},
            {"/F", QPDFObjectHandle::newInteger(4)}, {"/P", page},
        }));
        page.replaceKey("/Annots", QPDFObjectHandle::newArray({field}));
        pdf.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({{"/Fields", QPDFObjectHandle::newArray({field})}}));
    }
    QPDFPageDocumentHelper(pdf).addPage(QPDFPageObjectHelper(page), false);
    QPDFWriter w(pdf);
    w.setOutputMemory();
    w.write();
    auto buf = w.getBufferSharedPointer();
    return QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
}

QString writeFile(const QTemporaryDir &dir, const QString &name, const QByteArray &bytes)
{
    const QString path = dir.filePath(name);
    QFile f(path);
    if (f.open(QIODevice::WriteOnly))
        f.write(bytes);
    return path;
}

QByteArray readFile(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

QString script(Poppler::FormField *f, Poppler::FormField::AdditionalActionType type)
{
    const std::unique_ptr<Poppler::Link> link = f->additionalAction(type);
    auto *js = dynamic_cast<Poppler::LinkJavaScript *>(link.get());
    return js ? js->script() : QString();
}

// Drags from one point of page 0 to another with the left button.
void drag(PageView *view, QPointF from, QPointF to)
{
    QWidget *vp = view->viewport();
    QTest::mousePress(vp, Qt::LeftButton, {}, view->viewPosOf(0, from));
    QMouseEvent move(QEvent::MouseMove, view->viewPosOf(0, to), vp->mapToGlobal(view->viewPosOf(0, to)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(vp, &move);
    QTest::mouseRelease(vp, Qt::LeftButton, {}, view->viewPosOf(0, to));
}

void expectNear(const QRectF &actual, const QRectF &expected, qreal tolerance = 1.5)
{
    QVERIFY2(std::abs(actual.left() - expected.left()) < tolerance && std::abs(actual.top() - expected.top()) < tolerance
                 && std::abs(actual.width() - expected.width()) < tolerance && std::abs(actual.height() - expected.height()) < tolerance,
             qPrintable(u"got %1,%2 %3x%4, want %5,%6 %7x%8"_s.arg(actual.left())
                            .arg(actual.top())
                            .arg(actual.width())
                            .arg(actual.height())
                            .arg(expected.left())
                            .arg(expected.top())
                            .arg(expected.width())
                            .arg(expected.height())));
}
} // namespace

class DesignTest : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    std::unique_ptr<MainWindow> openWindow(const QByteArray &pdf)
    {
        auto w = std::make_unique<MainWindow>();
        w->resize(1100, 900);
        w->show();
        if (!w->openFile(writeFile(m_dir, u"form.pdf"_s, pdf)))
            return nullptr;
        QApplication::processEvents();
        return w;
    }

private Q_SLOTS:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        // The window finds its menus (blankettui.rc) under the app's name.
        QCoreApplication::setApplicationName(u"blankett"_s);
        KLocalizedString::setApplicationDomain("blankett");
        QVERIFY(m_dir.isValid());
    }

    void drawWithTheMouse()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();

        // A drag draws the box dragged...
        w->toolAction(FieldSpec::Kind::Text)->trigger();
        QCOMPARE(view->tool(), std::optional(FieldSpec::Kind::Text));
        drag(view, {130, 80}, {230, 98});
        QCOMPARE(view->fields().size(), 1);
        FieldItem *text = view->fields().at(0);
        QCOMPARE(text->spec().kind, FieldSpec::Kind::Text);
        QCOMPARE(text->spec().name, u"Text1"_s);
        expectNear(text->spec().rect, QRectF(130, 80, 100, 18));
        // ...and the tool goes back to selecting, with the new field selected.
        QVERIFY(!view->tool());
        QVERIFY(w->toolAction(FieldSpec::Kind::Text)->isEnabled());
        QCOMPARE(view->selectedField(), text);

        // A click places the usual size, centred on it.
        w->toolAction(FieldSpec::Kind::CheckBox)->trigger();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, view->viewPosOf(0, {300, 300}));
        QCOMPARE(view->fields().size(), 2);
        const QSizeF usual = PageView::usualSize(FieldSpec::Kind::CheckBox);
        expectNear(view->fields().at(1)->spec().rect, QRectF(QPointF(300, 300) - QPointF(usual.width() / 2, usual.height() / 2), usual));
        QCOMPARE(view->fields().at(1)->spec().name, u"Check Box1"_s);

        // Dragging a field moves it; its corner resizes it.
        FieldItem *box = view->fields().at(1);
        const QPointF centre = box->spec().rect.center();
        drag(view, centre, centre + QPointF(50, 20));
        expectNear(box->spec().rect, box->spec().rect.translated(centre + QPointF(50, 20) - box->spec().rect.center()), 1);
        QVERIFY((box->spec().rect.center() - (centre + QPointF(50, 20))).manhattanLength() < 2);
        view->undoStack()->undo();
        QCOMPARE(box->spec().rect.center(), centre);

        // Escape puts a picked tool down.
        w->toolAction(FieldSpec::Kind::Radio)->trigger();
        QTest::keyClick(view, Qt::Key_Escape);
        QVERIFY(!view->tool());
    }

    void undoAndRedo()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        const int id = view->placeField(FieldSpec::Kind::Text, 0, {200, 200});
        const QRectF placed = view->field(id)->spec().rect;
        view->setFocus();
        QTest::keyClick(view, Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(view->field(id)->spec().rect, placed.translated(10, 0));
        QVERIFY(!view->undoStack()->isClean());
        view->undoStack()->undo();
        QCOMPARE(view->field(id)->spec().rect, placed);
        view->undoStack()->undo();
        QVERIFY(!view->field(id));
        view->undoStack()->redo();
        QVERIFY(view->field(id));
        QCOMPARE(view->field(id)->spec().rect, placed);

        view->selectField(id);
        view->removeSelected();
        QVERIFY(!view->field(id));
        view->undoStack()->undo();
        QVERIFY(view->field(id));
    }

    // Formats, a range, required, and a calculation set in the panel, then saved and read
    // back with Poppler: the scripts are the ones Kachet's reader understands.
    void propertiesAreSaved()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        PropertiesPanel *panel = w->propertiesPanel();

        const int qty = view->drawField(FieldSpec::Kind::Text, 0, QRectF(130, 80, 90, 18));
        QCOMPARE(view->selectedField()->id(), qty);
        panel->nameEdit()->setText(u"Qty"_s);
        Q_EMIT panel->nameEdit()->editingFinished();
        QCOMPARE(view->field(qty)->spec().name, u"Qty"_s);
        panel->formatCombo()->setCurrentIndex(1); // Number
        Q_EMIT panel->formatCombo()->activated(1);
        panel->decimalsSpin()->setValue(0);
        panel->requiredCheck()->setChecked(true);
        QCOMPARE(view->field(qty)->spec().format.kind, FieldFormat::Rule::Kind::Number);
        QCOMPARE(view->field(qty)->spec().format.decimals, 0);
        QVERIFY(view->field(qty)->spec().required);

        const int price = view->drawField(FieldSpec::Kind::Text, 0, QRectF(250, 80, 90, 18));
        panel->nameEdit()->setText(u"Price"_s);
        Q_EMIT panel->nameEdit()->editingFinished();
        panel->formatCombo()->setCurrentIndex(1);
        Q_EMIT panel->formatCombo()->activated(1);
        panel->currencyEdit()->setText(u"$"_s);
        Q_EMIT panel->currencyEdit()->editingFinished();
        QCOMPARE(view->field(price)->spec().format.currency, u"$"_s);

        // A total by formula, and a sum picked from the list.
        const int total = view->drawField(FieldSpec::Kind::Text, 0, QRectF(250, 110, 90, 18));
        panel->nameEdit()->setText(u"Total"_s);
        Q_EMIT panel->nameEdit()->editingFinished();
        panel->calculationCombo()->setCurrentIndex(6);
        Q_EMIT panel->calculationCombo()->activated(6);
        panel->notationEdit()->setText(u"Qty * Price"_s);
        Q_EMIT panel->notationEdit()->editingFinished();
        QCOMPARE(view->field(total)->spec().calculation.kind, FieldCalc::Calculation::Kind::Notation);

        const int both = view->drawField(FieldSpec::Kind::Text, 0, QRectF(250, 140, 90, 18));
        panel->nameEdit()->setText(u"Both"_s);
        Q_EMIT panel->nameEdit()->editingFinished();
        panel->calculationCombo()->setCurrentIndex(1); // Sum of
        Q_EMIT panel->calculationCombo()->activated(1);
        QListWidget *list = panel->calculationFields();
        for (int i = 0; i < list->count(); ++i)
            if (list->item(i)->text() == u"Qty"_s || list->item(i)->text() == u"Total"_s)
                list->item(i)->setCheckState(Qt::Checked);
        QCOMPARE(view->field(both)->spec().calculation.fields, QStringList({u"Qty"_s, u"Total"_s}));

        // A name already taken is refused, and the field keeps its own.
        panel->nameEdit()->setText(u"Qty"_s);
        Q_EMIT panel->nameEdit()->editingFinished();
        QCOMPARE(view->field(both)->spec().name, u"Both"_s);
        QCOMPARE(panel->nameEdit()->text(), u"Both"_s);

        const QString saved = m_dir.filePath(u"designed.pdf"_s);
        QVERIFY(w->saveTo(saved));
        QVERIFY(view->undoStack()->isClean());

        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        QVERIFY(doc);
        std::unique_ptr<Poppler::Page> page = doc->page(0);
        QHash<QString, Poppler::FormField *> byName;
        const auto fields = page->formFields();
        for (const auto &f : fields)
            byName.insert(f->fullyQualifiedName(), f.get());
        QCOMPARE(byName.size(), 4);
        Poppler::FormField *q = byName.value(u"Qty"_s);
        const FieldFormat::Rule rule =
            FieldFormat::parse(script(q, Poppler::FormField::FieldModified), script(q, Poppler::FormField::FormatField), script(q, Poppler::FormField::ValidateField));
        QCOMPARE(rule.kind, FieldFormat::Rule::Kind::Number);
        QCOMPARE(rule.decimals, 0);
        const FieldCalc::Calculation calc = FieldCalc::parse(script(byName.value(u"Total"_s), Poppler::FormField::CalculateField));
        QCOMPARE(calc.expression, u"Qty * Price"_s);
        const FieldCalc::Calculation sum = FieldCalc::parse(script(byName.value(u"Both"_s), Poppler::FormField::CalculateField));
        QCOMPARE(sum.operation, u"SUM"_s);
        QCOMPARE(sum.fields, QStringList({u"Qty"_s, u"Total"_s}));
        // Where it was drawn: 130 points in, 80 down a 792-point page, 90 x 18.
        expectNear(q->rect(), QRectF(130.0 / 612, 80.0 / 792, 90.0 / 612, 18.0 / 792), 0.003);

        // The calculation order is the order the fields were made in.
        QPDF pdf;
        const QByteArray bytes = readFile(saved);
        pdf.processMemoryFile("t.pdf", bytes.constData(), size_t(bytes.size()));
        QPDFObjectHandle co = pdf.getRoot().getKey("/AcroForm").getKey("/CO");
        QCOMPARE(co.getArrayNItems(), 2);
        QCOMPARE(co.getArrayItem(0).getKey("/T").getUTF8Value(), std::string("Total"));
        QCOMPARE(co.getArrayItem(1).getKey("/T").getUTF8Value(), std::string("Both"));
        // The page is the same bytes.
        QCOMPARE(QPDFPageDocumentHelper(pdf).getAllPages().at(0).getObjectHandle().getKey("/Contents").getStreamData(qpdf_dl_all)->getSize(),
                 size_t(strlen("BT /F1 11 Tf 72 700 Td (Quantity:) Tj ET 130 697 m 220 697 l S\n")));

        if (const QByteArray grab = qgetenv("BLANKETT_GRAB"); !grab.isEmpty()) {
            view->selectField(total);
            QTest::qWait(200); // the pages are drawn a moment after showing
            w->grab().save(QString::fromLocal8Bit(grab));
        }
    }

    // Saving twice writes the opened file plus the fields once, not twice.
    void savingAgainDoesNotStack()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        w->pageView()->placeField(FieldSpec::Kind::Text, 0, {200, 200});
        const QString saved = m_dir.filePath(u"again.pdf"_s);
        QVERIFY(w->saveTo(saved));
        QVERIFY(w->saveTo(saved));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        QCOMPARE(doc->page(0)->formFields().size(), size_t(1));
        QCOMPARE(w->suggestedSavePath(), saved);
    }

    // On a page turned a quarter, the field lands where it was drawn as shown.
    void rotatedPage()
    {
        auto w = openWindow(makePdf(90));
        QVERIFY(w);
        PageView *view = w->pageView();
        QCOMPARE(view->pageSize(0), QSizeF(792, 612));
        view->drawField(FieldSpec::Kind::Text, 0, QRectF(100, 50, 200, 20));
        const QList<FieldSpec> specs = w->fieldsToWrite();
        // Shown (x, y) on a page turned 90° clockwise is user (y, x) from the bottom left.
        expectNear(specs.at(0).rect, QRectF(50, 100, 20, 200));
        const QString saved = m_dir.filePath(u"rotated.pdf"_s);
        QVERIFY(w->saveTo(saved));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        const auto fields = doc->page(0)->formFields();
        QCOMPARE(fields.size(), size_t(1));
        // Poppler gives the box of a field on a turned page flipped (negative width).
        expectNear(fields.front()->rect().normalized(), QRectF(100.0 / 792, 50.0 / 612, 200.0 / 792, 20.0 / 612), 0.003);
    }

    // The form's own fields open as fields to change like new ones.
    void existingFieldsAreEditable()
    {
        auto w = openWindow(makePdf(0, true));
        QVERIFY(w);
        PageView *view = w->pageView();
        QCOMPARE(view->fields().size(), 1);
        FieldItem *name = view->fields().at(0);
        QCOMPARE(name->spec().name, u"Name"_s);
        QVERIFY(!name->spec().origin.isNew());
        // Its box as shown: 130 in, 792 - 758 = 34 down, 270 x 18.
        expectNear(name->spec().rect, QRectF(130, 34, 270, 18), 0.01);
        QVERIFY(view->undoStack()->isClean());
        QVERIFY(!view->nameAvailable(u"Name"_s, 0, FieldSpec::Kind::Text));
        QVERIFY(view->nameAvailable(u"Name"_s, name->id(), FieldSpec::Kind::Text));

        // Move it, rename it, make it required; add one more.
        FieldSpec changed = name->spec();
        changed.rect.translate(0, 100);
        changed.name = u"Full Name"_s;
        changed.required = true;
        view->changeField(name->id(), changed, u"test"_s);
        view->placeField(FieldSpec::Kind::Text, 0, {200, 300});
        const QString saved = m_dir.filePath(u"edited.pdf"_s);
        QVERIFY(w->saveTo(saved));

        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        const auto fields = doc->page(0)->formFields();
        QCOMPARE(fields.size(), size_t(2));
        Poppler::FormField *full = nullptr;
        for (const auto &f : fields)
            if (f->fullyQualifiedName() == u"Full Name"_s)
                full = f.get();
        QVERIFY(full);
        expectNear(full->rect(), QRectF(130.0 / 612, 134.0 / 792, 270.0 / 612, 18.0 / 792), 0.003);

        // Saving again works from the file as opened, so the field is still changed in
        // place, not added twice.
        QVERIFY(w->saveTo(saved));
        QCOMPARE(Poppler::Document::loadFromData(readFile(saved))->page(0)->formFields().size(), size_t(2));

        // Opened again (qpdf numbers the objects afresh when saving), it is still there.
        auto again = openWindow(readFile(saved));
        QVERIFY(again);
        QCOMPARE(again->pageView()->fields().size(), 2);
        QCOMPARE(again->pageView()->fields().at(0)->spec().name, u"Full Name"_s);
        QVERIFY(again->pageView()->fields().at(0)->spec().required);

        // Removing it removes it from the file.
        again->pageView()->selectField(again->pageView()->fields().at(0)->id());
        again->pageView()->removeSelected();
        QVERIFY(again->saveTo(saved));
        doc = Poppler::Document::loadFromData(readFile(saved));
        QCOMPARE(doc->page(0)->formFields().size(), size_t(1));
    }

    // A field Blankett can't edit (a button) is shown, kept, and keeps its name.
    void lockedFields()
    {
        QByteArray pdf;
        {
            QPDF q;
            const QByteArray blank = makePdf();
            q.processMemoryFile("t.pdf", blank.constData(), size_t(blank.size()));
            QPDFObjectHandle page = QPDFPageDocumentHelper(q).getAllPages().at(0).getObjectHandle();
            QPDFObjectHandle button = q.makeIndirectObject(QPDFObjectHandle::newDictionary({
                {"/Type", QPDFObjectHandle::newName("/Annot")}, {"/Subtype", QPDFObjectHandle::newName("/Widget")}, {"/FT", QPDFObjectHandle::newName("/Btn")},
                {"/Ff", QPDFObjectHandle::newInteger(1 << 16)}, {"/T", QPDFObjectHandle::newUnicodeString("Print")},
                {"/Rect", QPDFObjectHandle::newArray(QPDFObjectHandle::Rectangle(400, 100, 480, 120))}, {"/P", page},
            }));
            page.replaceKey("/Annots", QPDFObjectHandle::newArray({button}));
            q.getRoot().replaceKey("/AcroForm", QPDFObjectHandle::newDictionary({{"/Fields", QPDFObjectHandle::newArray({button})}}));
            QPDFWriter writer(q);
            writer.setOutputMemory();
            writer.write();
            auto buf = writer.getBufferSharedPointer();
            pdf = QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
        }
        auto w = openWindow(pdf);
        QVERIFY(w);
        PageView *view = w->pageView();
        QVERIFY(view->fields().isEmpty());
        QCOMPARE(view->lockedFieldNames(), QSet<QString>({u"Print"_s}));
        QVERIFY(!view->nameAvailable(u"Print"_s, 0, FieldSpec::Kind::Text));
        const int added = view->placeField(FieldSpec::Kind::Text, 0, {200, 200});
        // The locked button might use the old name in JavaScript Blankett doesn't rewrite.
        QVERIFY(view->renameField(added, u"Amount"_s).unchecked);
        const QString saved = m_dir.filePath(u"locked.pdf"_s);
        QVERIFY(w->saveTo(saved));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        QCOMPARE(doc->page(0)->formFields().size(), size_t(2));
    }

    // Renaming a field in the panel renames it in the calculations that use it, in the
    // same undo step, and the saved scripts read back with the new name.
    void renameInCalculations()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        PropertiesPanel *panel = w->propertiesPanel();
        auto text = [&](const QString &name, qreal y) {
            const int id = view->drawField(FieldSpec::Kind::Text, 0, QRectF(250, y, 90, 18));
            FieldSpec s = view->field(id)->spec();
            s.name = name;
            view->changeField(id, s, u"test"_s);
            return id;
        };
        const int qty = text(u"Qty"_s, 80);
        text(u"Price"_s, 110);
        text(u"Qty2"_s, 140);
        const int total = text(u"Total"_s, 170);
        const int both = text(u"Both"_s, 200);
        {
            FieldSpec s = view->field(total)->spec();
            s.calculation.kind = FieldCalc::Calculation::Kind::Notation;
            s.calculation.expression = u"Qty * Price + Qty2"_s;
            view->changeField(total, s, u"test"_s);
            s = view->field(both)->spec();
            s.calculation.kind = FieldCalc::Calculation::Kind::Simple;
            s.calculation.operation = u"SUM"_s;
            s.calculation.fields = {u"Qty"_s, u"Total"_s};
            view->changeField(both, s, u"test"_s);
        }
        const int before = view->undoStack()->index();

        view->selectField(qty);
        panel->nameEdit()->setText(u"Unit Qty"_s);
        Q_EMIT panel->nameEdit()->editingFinished();
        QCOMPARE(view->field(qty)->spec().name, u"Unit Qty"_s);
        QCOMPARE(view->field(total)->spec().calculation.expression, u"Unit\\ Qty * Price + Qty2"_s);
        QCOMPARE(view->field(both)->spec().calculation.fields, QStringList({u"Unit Qty"_s, u"Total"_s}));
        QCOMPARE(view->undoStack()->index(), before + 1);

        view->undoStack()->undo();
        QCOMPARE(view->field(qty)->spec().name, u"Qty"_s);
        QCOMPARE(view->field(total)->spec().calculation.expression, u"Qty * Price + Qty2"_s);
        QCOMPARE(view->field(both)->spec().calculation.fields, QStringList({u"Qty"_s, u"Total"_s}));
        view->undoStack()->redo();

        const QString saved = m_dir.filePath(u"renamed.pdf"_s);
        QVERIFY(w->saveTo(saved));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        QVERIFY(doc);
        QHash<QString, Poppler::FormField *> byName;
        const auto fields = doc->page(0)->formFields();
        for (const auto &f : fields)
            byName.insert(f->fullyQualifiedName(), f.get());
        QVERIFY(byName.contains(u"Unit Qty"_s));
        QCOMPARE(FieldCalc::parse(script(byName.value(u"Total"_s), Poppler::FormField::CalculateField)).expression, u"Unit\\ Qty * Price + Qty2"_s);
        QCOMPARE(FieldCalc::parse(script(byName.value(u"Both"_s), Poppler::FormField::CalculateField)).fields, QStringList({u"Unit Qty"_s, u"Total"_s}));
    }

    // A field that starts calculating is locked (read-only) in the same step, so what's
    // typed can't replace the result; it can be unlocked, and is when it stops calculating.
    void calculatedFieldsAreLocked()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        PropertiesPanel *panel = w->propertiesPanel();
        const int a = view->drawField(FieldSpec::Kind::Text, 0, QRectF(100, 100, 120, 18));
        const int total = view->drawField(FieldSpec::Kind::Text, 0, QRectF(100, 140, 120, 18));
        QVERIFY(!panel->lockResultCheck()->isVisibleTo(panel));
        const int before = view->undoStack()->index();
        panel->calculationCombo()->setCurrentIndex(1); // Sum of
        Q_EMIT panel->calculationCombo()->activated(1);
        QCOMPARE(view->undoStack()->index(), before + 1);
        QVERIFY(view->field(total)->spec().readOnly);
        QVERIFY(panel->lockResultCheck()->isVisibleTo(panel));
        QVERIFY(panel->lockResultCheck()->isChecked());
        QVERIFY(panel->readOnlyCheck()->isChecked());

        // Unlocked from the calculation's box, the general one follows, and back.
        panel->lockResultCheck()->setChecked(false);
        QVERIFY(!view->field(total)->spec().readOnly);
        QVERIFY(!panel->readOnlyCheck()->isChecked());
        panel->readOnlyCheck()->setChecked(true);
        QVERIFY(view->field(total)->spec().readOnly);
        QVERIFY(panel->lockResultCheck()->isChecked());

        // Saved read-only: a reader won't let it be typed in.
        FieldSpec s = view->field(total)->spec();
        s.calculation.fields = {view->field(a)->spec().name};
        view->changeField(total, s, u"test"_s);
        const QString saved = m_dir.filePath(u"locked-total.pdf"_s);
        QVERIFY(w->saveTo(saved));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        for (const auto &f : doc->page(0)->formFields())
            QCOMPARE(f->isReadOnly(), f->fullyQualifiedName() == view->field(total)->spec().name);

        // No longer calculated: unlocked again.
        panel->calculationCombo()->setCurrentIndex(0);
        Q_EMIT panel->calculationCombo()->activated(0);
        QVERIFY(!view->field(total)->spec().readOnly);
        QVERIFY(!panel->lockResultCheck()->isVisibleTo(panel));
    }

    // A new radio button leaving its group: the rest of the group keeps the name, so the
    // calculations still mean them.
    void radioLeavingItsGroup()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        const int a = view->placeField(FieldSpec::Kind::Radio, 0, {100, 300});
        const int b = view->placeField(FieldSpec::Kind::Radio, 0, {140, 300});
        FieldSpec s = view->field(b)->spec();
        s.name = view->field(a)->spec().name;
        view->changeField(b, s, u"test"_s);
        const QString group = s.name;
        const int total = view->placeField(FieldSpec::Kind::Text, 0, {300, 400});
        s = view->field(total)->spec();
        s.calculation.kind = FieldCalc::Calculation::Kind::Simple;
        s.calculation.operation = u"SUM"_s;
        s.calculation.fields = {group};
        view->changeField(total, s, u"test"_s);

        const PageView::Renamed r = view->renameField(b, u"Other"_s);
        QCOMPARE(r.calculations, 0);
        QCOMPARE(view->field(a)->spec().name, group);
        QCOMPARE(view->field(b)->spec().name, u"Other"_s);
        QCOMPARE(view->field(total)->spec().calculation.fields, QStringList({group}));
    }

    // The calculation order, set as one undo step, saved to /CO and read back on opening.
    void calculationOrder()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        PropertiesPanel *panel = w->propertiesPanel();
        QAction *orderAction = w->actionCollection()->action(u"calculation_order"_s);
        QVERIFY(orderAction);
        QVERIFY(!orderAction->isEnabled());
        auto calculated = [&](const QString &name, qreal y, const QString &expression) {
            const int id = view->drawField(FieldSpec::Kind::Text, 0, QRectF(250, y, 90, 18));
            FieldSpec s = view->field(id)->spec();
            s.name = name;
            if (!expression.isEmpty()) {
                s.calculation.kind = FieldCalc::Calculation::Kind::Notation;
                s.calculation.expression = expression;
            }
            view->changeField(id, s, u"test"_s);
            return id;
        };
        calculated(u"Qty"_s, 60, {});
        const int total = calculated(u"Total"_s, 90, u"Subtotal + Tax"_s);
        const int subtotal = calculated(u"Subtotal"_s, 120, u"Qty * 2"_s);
        const int tax = calculated(u"Tax"_s, 150, u"Subtotal * 0.1"_s);
        QCOMPARE(view->calculationOrder(), QList<int>({total, subtotal, tax}));
        QVERIFY(orderAction->isEnabled());

        const int before = view->undoStack()->index();
        view->setCalculationOrder({subtotal, tax, total});
        QCOMPARE(view->undoStack()->index(), before + 1);
        QCOMPARE(view->calculationOrder(), QList<int>({subtotal, tax, total}));
        view->selectField(total);
        QCOMPARE(panel->orderLabel()->text(), u"3 of 3"_s);
        QVERIFY(panel->orderLabel()->isVisibleTo(panel));
        view->undoStack()->undo();
        QCOMPARE(view->calculationOrder(), QList<int>({total, subtotal, tax}));
        view->undoStack()->redo();

        // A field removed and put back by undo keeps its place.
        view->selectField(tax);
        view->removeSelected();
        QCOMPARE(view->calculationOrder(), QList<int>({subtotal, total}));
        view->undoStack()->undo();
        QCOMPARE(view->calculationOrder(), QList<int>({subtotal, tax, total}));

        const QString saved = m_dir.filePath(u"order.pdf"_s);
        QVERIFY(w->saveTo(saved));
        {
            QPDF pdf;
            const QByteArray bytes = readFile(saved);
            pdf.processMemoryFile("t.pdf", bytes.constData(), size_t(bytes.size()));
            QPDFObjectHandle co = pdf.getRoot().getKey("/AcroForm").getKey("/CO");
            QStringList names;
            for (QPDFObjectHandle &f : co.aitems())
                names << QString::fromStdString(f.getKey("/T").getUTF8Value());
            QCOMPARE(names, QStringList({u"Subtotal"_s, u"Tax"_s, u"Total"_s}));
        }

        // Opened again, the form's own order is the one shown.
        MainWindow again;
        QVERIFY(again.openFile(saved));
        QStringList names;
        for (int id : again.pageView()->calculationOrder())
            names << again.pageView()->field(id)->spec().name;
        QCOMPARE(names, QStringList({u"Subtotal"_s, u"Tax"_s, u"Total"_s}));
    }

    // A row of fields duplicated below itself, then again as far as the copy was moved;
    // copied, cut and pasted with the Edit menu's actions.
    void copyPasteAndDuplicate()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        QAction *duplicate = w->actionCollection()->action(u"duplicate_field"_s);
        QAction *copy = w->actionCollection()->action(u"edit_copy"_s);
        QAction *cut = w->actionCollection()->action(u"edit_cut"_s);
        QAction *paste = w->actionCollection()->action(u"edit_paste"_s);
        QVERIFY(duplicate && copy && cut && paste);
        // Ctrl+D is Kachet's Add Today's Date: the two apps don't give one key two jobs.
        QCOMPARE(duplicate->shortcut(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_D));
        QGuiApplication::clipboard()->setText(u"nothing of Blankett's"_s);
        QVERIFY(!duplicate->isEnabled() && !copy->isEnabled() && !cut->isEnabled() && !paste->isEnabled());

        auto field = [&](const QString &name, const QRectF &box, const QString &expression = {}) {
            const int id = view->drawField(FieldSpec::Kind::Text, 0, box);
            FieldSpec s = view->field(id)->spec();
            s.name = name;
            if (!expression.isEmpty()) {
                s.calculation.kind = FieldCalc::Calculation::Kind::Notation;
                s.calculation.expression = expression;
            }
            view->changeField(id, s, u"test"_s);
            return id;
        };
        auto names = [&](const QList<int> &ids) {
            QStringList out;
            for (int id : ids)
                out << view->field(id)->spec().name;
            return out;
        };
        const int total = field(u"Total"_s, QRectF(300, 400, 80, 18), u"Subtotal\\ 1 + Shipping"_s);
        const int qty = field(u"Qty 1"_s, QRectF(130, 100, 60, 18));
        const int subtotal = field(u"Subtotal 1"_s, QRectF(200, 100, 80, 18), u"Qty\\ 1 * 2"_s);
        view->setCalculationOrder({subtotal, total});

        view->selectFields({qty, subtotal});
        QVERIFY(duplicate->isEnabled() && copy->isEnabled());
        const int before = view->undoStack()->index();
        duplicate->trigger();
        QCOMPARE(view->undoStack()->index(), before + 1);
        QList<FieldItem *> copies = view->selectedFields();
        QCOMPARE(copies.size(), 2);
        QCOMPARE(copies.at(0)->spec().name, u"Qty 2"_s);
        QCOMPARE(copies.at(1)->spec().name, u"Subtotal 2"_s);
        expectNear(copies.at(0)->spec().rect, QRectF(130, 122, 60, 18));
        expectNear(copies.at(1)->spec().rect, QRectF(200, 122, 80, 18));
        QCOMPARE(copies.at(1)->spec().calculation.expression, u"Qty\\ 2 * 2"_s);
        // Worked out after the subtotal it was copied from, still before the total.
        QCOMPARE(names(view->calculationOrder()), QStringList({u"Subtotal 1"_s, u"Subtotal 2"_s, u"Total"_s}));

        // Moved to the next printed line, then duplicated again: the next line after it.
        for (FieldItem *c : std::as_const(copies)) {
            FieldSpec s = c->spec();
            s.rect.moveTop(130);
            view->changeField(c->id(), s, u"test"_s);
        }
        view->selectFields({copies.at(0)->id(), copies.at(1)->id()});
        duplicate->trigger();
        QList<FieldItem *> third = view->selectedFields();
        QCOMPARE(third.at(0)->spec().name, u"Qty 3"_s);
        expectNear(third.at(0)->spec().rect, QRectF(130, 160, 60, 18));
        QCOMPARE(third.at(1)->spec().calculation.expression, u"Qty\\ 3 * 2"_s);
        view->undoStack()->undo();
        QCOMPARE(view->fields().size(), 5);

        // Copy and paste on the same page: just off the original, the next free name.
        view->selectFields({qty});
        copy->trigger();
        QVERIFY(paste->isEnabled());
        paste->trigger();
        FieldItem *pasted = view->selectedField();
        QVERIFY(pasted);
        QCOMPARE(pasted->spec().name, u"Qty 3"_s);
        expectNear(pasted->spec().rect, QRectF(140, 110, 60, 18));
        QVERIFY(pasted->spec().origin.isNew());

        // Cut and pasted, a field keeps its name.
        view->selectFields({total});
        cut->trigger();
        QVERIFY(!view->field(total));
        paste->trigger();
        QCOMPARE(view->selectedField()->spec().name, u"Total"_s);
        expectNear(view->selectedField()->spec().rect, QRectF(300, 400, 80, 18));

        // Something else copied: nothing of Blankett's to paste.
        QGuiApplication::clipboard()->setText(u"Qty"_s);
        QVERIFY(!paste->isEnabled());
        QVERIFY(view->paste().isEmpty());

        const QString saved = m_dir.filePath(u"copies.pdf"_s);
        QVERIFY(w->saveTo(saved));
        MainWindow again;
        QVERIFY(again.openFile(saved));
        QStringList read;
        QString subtotal2;
        for (const FieldItem *f : again.pageView()->fields()) {
            read << f->spec().name;
            if (f->spec().name == u"Subtotal 2"_s)
                subtotal2 = f->spec().calculation.expression;
        }
        read.sort();
        QCOMPARE(read, QStringList({u"Qty 1"_s, u"Qty 2"_s, u"Qty 3"_s, u"Subtotal 1"_s, u"Subtotal 2"_s, u"Total"_s}));
        QCOMPARE(subtotal2, u"Qty\\ 2 * 2"_s);
    }

    // Copied radio buttons: one alone is another choice of its group; the whole group
    // duplicated is a new group.
    void duplicateRadioButtons()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        const int a = view->drawField(FieldSpec::Kind::Radio, 0, QRectF(100, 100, 12, 12));
        FieldSpec s = view->field(a)->spec();
        s.name = u"Size"_s;
        s.checked = true;
        view->changeField(a, s, u"test"_s);

        view->selectFields({a});
        const QList<int> one = view->duplicateSelected();
        QCOMPARE(one.size(), 1);
        QCOMPARE(view->field(one.at(0))->spec().name, u"Size"_s);
        QCOMPARE(view->field(one.at(0))->spec().exportValue, u"Choice2"_s);
        QVERIFY(!view->field(one.at(0))->spec().checked);

        view->selectFields({a, one.at(0)});
        const QList<int> group = view->duplicateSelected();
        QCOMPARE(view->field(group.at(0))->spec().name, u"Size 2"_s);
        QCOMPARE(view->field(group.at(1))->spec().name, u"Size 2"_s);
        QCOMPARE(view->field(group.at(1))->spec().exportValue, u"Choice2"_s);
        QVERIFY(w->saveTo(m_dir.filePath(u"radios.pdf"_s)));
    }

    void calculationOrderDialog()
    {
        CalculationOrderDialog dialog({{1, u"Total"_s}, {2, u"Subtotal"_s}, {3, u"Tax"_s}});
        QCOMPARE(dialog.list()->currentRow(), 0);
        QVERIFY(!dialog.upButton()->isEnabled());
        dialog.list()->setCurrentRow(1);
        QTest::mouseClick(dialog.upButton(), Qt::LeftButton);
        QCOMPARE(dialog.order(), QList<int>({2, 1, 3}));
        QCOMPARE(dialog.list()->currentRow(), 0);
        dialog.list()->setCurrentRow(1);
        QTest::mouseClick(dialog.downButton(), Qt::LeftButton);
        QCOMPARE(dialog.order(), QList<int>({2, 3, 1}));
        QVERIFY(!dialog.downButton()->isEnabled());
    }

    // Border and background set in the panel: off by default, one undo step each,
    // saved to /MK and drawn.
    void borderAndBackground()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        PropertiesPanel *panel = w->propertiesPanel();
        const int box = view->placeField(FieldSpec::Kind::CheckBox, 0, {200, 200});
        QVERIFY(!panel->borderCheck()->isChecked());
        QVERIFY(!panel->borderButton()->isEnabled());
        QVERIFY(!panel->backgroundCheck()->isChecked());

        panel->borderCheck()->setChecked(true);
        QVERIFY(panel->borderButton()->isEnabled());
        QCOMPARE(view->field(box)->spec().border, QColor(Qt::black));
        const int before = view->undoStack()->index();
        panel->backgroundCheck()->setChecked(true);
        panel->backgroundButton()->setColor(QColor(255, 255, 204));
        QCOMPARE(view->field(box)->spec().background, QColor(255, 255, 204));
        view->undoStack()->undo();
        view->undoStack()->undo();
        QCOMPARE(view->undoStack()->index(), before);
        QVERIFY(!view->field(box)->spec().background.isValid());
        QVERIFY(!panel->backgroundCheck()->isChecked());
        view->undoStack()->redo();
        view->undoStack()->redo();
        QCOMPARE(panel->backgroundButton()->color(), QColor(255, 255, 204));

        const QString saved = m_dir.filePath(u"colours.pdf"_s);
        QVERIFY(w->saveTo(saved));
        QPDF pdf;
        const QByteArray bytes = readFile(saved);
        pdf.processMemoryFile("t.pdf", bytes.constData(), size_t(bytes.size()));
        QPDFObjectHandle mk = pdf.getRoot().getKey("/AcroForm").getKey("/Fields").getArrayItem(0).getKey("/MK");
        QCOMPARE(mk.getKey("/BC").getArrayNItems(), 3);
        QCOMPARE(mk.getKey("/BG").getArrayItem(2).getNumericValue(), 0.8);

        // Unticked: none again.
        panel->borderCheck()->setChecked(false);
        QVERIFY(!view->field(box)->spec().border.isValid());
    }

    // Opening starts at the top of the first page, and the window growing (or the width
    // fitted again) keeps what is at the top of the view there.
    void viewKeepsItsTop()
    {
        auto w = std::make_unique<MainWindow>();
        w->resize(700, 500);
        w->show();
        QVERIFY(w->openFile(writeFile(m_dir, u"top.pdf"_s, makePdf())));
        QApplication::processEvents();
        PageView *view = w->pageView();
        QCOMPARE(view->verticalScrollBar()->value(), view->verticalScrollBar()->minimum());
        w->resize(1300, 1000);
        QApplication::processEvents();
        QCOMPARE(view->verticalScrollBar()->value(), view->verticalScrollBar()->minimum());
        QVERIFY(qAbs(view->mapToScene(QPoint(0, 0)).y()) < 1);

        // Scrolled down, then zoomed: the same part of the page at the top.
        view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum() / 2);
        const qreal top = view->mapToScene(QPoint(0, 0)).y();
        view->zoomIn();
        QVERIFY2(qAbs(view->mapToScene(QPoint(0, 0)).y() - top) < 2, qPrintable(QString::number(view->mapToScene(QPoint(0, 0)).y() - top)));
    }

    // A form already filled in: its fields' own drawing isn't in the page picture, or it
    // would stay behind when a field is moved. Locked fields keep theirs.
    void fieldsNotDrawnIntoThePage()
    {
        FieldSpec filled;
        filled.kind = FieldSpec::Kind::Text;
        filled.name = u"Greeting"_s;
        filled.rect = QRectF(100, 500, 300, 40); // user space: 252 to 292 down the page
        filled.value = u"HELLO HELLO HELLO"_s;
        const FormWriter::Result made = FormWriter::addFields(makePdf(), {filled});
        QVERIFY2(made.ok(), qPrintable(made.problem));
        auto w = openWindow(made.pdf);
        QVERIFY(w);
        PageView *view = w->pageView();
        QCOMPARE(view->fields().size(), 1);
        QTRY_VERIFY(!view->pagePicture(0).isNull());
        const QImage picture = view->pagePicture(0);
        const qreal scale = picture.width() / 612.0;
        int ink = 0;
        for (int y = int(255 * scale); y < int(290 * scale); ++y)
            for (int x = int(103 * scale); x < int(397 * scale); ++x)
                if (qGray(picture.pixel(x, y)) < 128)
                    ++ink;
        QCOMPARE(ink, 0);
    }

    // Picking the fields of a sum or product in a long list: a click on a name ticks it,
    // ticking keeps the list's order and where it is scrolled to, the list can be
    // narrowed, and a hint shows until a field is ticked.
    void pickingCalculationFields()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        PropertiesPanel *panel = w->propertiesPanel();
        for (int i = 0; i < 40; ++i) {
            const int id = view->drawField(FieldSpec::Kind::Text, 0, QRectF(50 + (i % 4) * 130, 100 + (i / 4) * 30, 120, 18));
            FieldSpec s = view->field(id)->spec();
            s.name = u"Amount %1"_s.arg(i + 1, 2, 10, QLatin1Char('0'));
            view->changeField(id, s, u"test"_s);
        }
        const int total = view->drawField(FieldSpec::Kind::Text, 0, QRectF(50, 500, 120, 18));
        QCOMPARE(view->selectedField()->id(), total);
        panel->calculationCombo()->setCurrentIndex(2); // Product of
        Q_EMIT panel->calculationCombo()->activated(2);
        QListWidget *list = panel->calculationFields();
        QVERIFY(panel->calculationHint()->isVisibleTo(panel));

        auto rowOf = [&](const QString &name) {
            for (int i = 0; i < list->count(); ++i)
                if (list->item(i)->text() == name)
                    return i;
            return -1;
        };
        auto clickName = [&](const QString &name) {
            QListWidgetItem *item = list->item(rowOf(name));
            list->scrollToItem(item);
            QApplication::processEvents();
            const QRect r = list->visualItemRect(item);
            // On the name, well clear of the box.
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, QPoint(r.left() + 60, r.center().y()));
            QApplication::processEvents();
        };
        clickName(u"Amount 30"_s);
        QCOMPARE(view->field(total)->spec().calculation.fields, QStringList({u"Amount 30"_s}));
        QVERIFY(!panel->calculationHint()->isVisibleTo(panel));
        // Ticking didn't move the list.
        const int row = rowOf(u"Amount 30"_s);
        const int scrolled = list->verticalScrollBar()->value();
        QVERIFY(scrolled > 0);
        clickName(u"Amount 31"_s);
        QCOMPARE(rowOf(u"Amount 30"_s), row);
        QCOMPARE(list->verticalScrollBar()->value(), scrolled);
        QCOMPARE(view->field(total)->spec().calculation.fields, QStringList({u"Amount 30"_s, u"Amount 31"_s}));
        // A click on the box itself ticks once, not twice.
        {
            QListWidgetItem *item = list->item(rowOf(u"Amount 32"_s));
            list->scrollToItem(item);
            QApplication::processEvents();
            QStyleOptionViewItem option;
            option.initFrom(list);
            option.rect = list->visualItemRect(item);
            option.features |= QStyleOptionViewItem::HasCheckIndicator;
            const QRect box = list->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &option, list);
            QTest::mouseClick(list->viewport(), Qt::LeftButton, {}, box.center());
            QApplication::processEvents();
            QCOMPARE(item->checkState(), Qt::Checked);
        }
        QCOMPARE(view->field(total)->spec().calculation.fields.size(), 3);
        clickName(u"Amount 31"_s); // and off again
        QCOMPARE(view->field(total)->spec().calculation.fields, QStringList({u"Amount 30"_s, u"Amount 32"_s}));

        // Narrowed to the names with "1" in them.
        panel->calculationFilter()->setText(u"amount 1"_s);
        int shown = 0;
        for (int i = 0; i < list->count(); ++i)
            shown += list->item(i)->isHidden() ? 0 : 1;
        QCOMPARE(shown, 10); // Amount 10 to 19
        QVERIFY(list->item(rowOf(u"Amount 30"_s))->isHidden());
    }

    // The Pages panel: a thumbnail per page, clicking one goes there, scrolling the view
    // moves the highlight, and a page's fields show on its thumbnail.
    void pagesPanel()
    {
        QByteArray three;
        {
            QPDF pdf;
            const QByteArray one = makePdf();
            pdf.processMemoryFile("t.pdf", one.constData(), size_t(one.size()));
            QPDFPageDocumentHelper pages(pdf);
            QPDFObjectHandle first = pages.getAllPages().at(0).getObjectHandle();
            for (int i = 0; i < 2; ++i)
                pages.addPage(QPDFPageObjectHelper(pdf.makeIndirectObject(first.shallowCopy())), false);
            QPDFWriter w(pdf);
            w.setOutputMemory();
            w.write();
            auto buf = w.getBufferSharedPointer();
            three = QByteArray(reinterpret_cast<const char *>(buf->getBuffer()), qsizetype(buf->getSize()));
        }
        auto w = openWindow(three);
        QVERIFY(w);
        PageView *view = w->pageView();
        ThumbnailPanel *panel = w->pagesPanel();
        QVERIFY(panel->isVisibleTo(w.get()));
        QCOMPARE(panel->count(), 3);
        QCOMPARE(view->currentPage(), 0);
        QTRY_VERIFY(panel->drawnCount() > 0);

        // Clicking the second page's thumbnail puts its top at the top of the window.
        panel->setCurrentRow(1);
        QCOMPARE(view->currentPage(), 1);
        const QPoint top = view->viewPosOf(1, {0, 0});
        QVERIFY2(top.y() >= 0 && top.y() < 20, qPrintable(QString::number(top.y())));

        // The last one: as far as the view scrolls.
        panel->setCurrentRow(2);
        QCOMPARE(view->currentPage(), 2);
        QCOMPARE(view->verticalScrollBar()->value(), view->verticalScrollBar()->maximum());

        // Scrolling the view back to the first page moves the highlight with it.
        view->verticalScrollBar()->setValue(0);
        QCOMPARE(view->currentPage(), 0);
        QCOMPARE(panel->currentRow(), 0);

        // A field on page 2 shows on its thumbnail: Breeze blue where it is.
        view->drawField(FieldSpec::Kind::Text, 1, QRectF(100, 100, 300, 100));
        const QImage thumb = view->thumbnail(1, 200);
        const qreal scale = 200.0 / 612;
        const QColor inside = thumb.pixelColor(int(250 * scale), int(150 * scale));
        QVERIFY2(inside.blue() > inside.red() + 20, qPrintable(inside.name()));
        const QColor empty = view->thumbnail(2, 200).pixelColor(int(250 * scale), int(150 * scale));
        QCOMPARE(empty, QColor(Qt::white));
    }

    void radioButtonsShareAName()
    {
        auto w = openWindow(makePdf());
        QVERIFY(w);
        PageView *view = w->pageView();
        const int a = view->placeField(FieldSpec::Kind::Radio, 0, {100, 300});
        const int b = view->placeField(FieldSpec::Kind::Radio, 0, {140, 300});
        QVERIFY(view->nameAvailable(view->field(a)->spec().name, b, FieldSpec::Kind::Radio));
        QVERIFY(!view->nameAvailable(view->field(a)->spec().name, b, FieldSpec::Kind::Text));
        FieldSpec second = view->field(b)->spec();
        second.name = view->field(a)->spec().name;
        second.exportValue = u"Choice2"_s;
        view->changeField(b, second, u"test"_s);
        const QString saved = m_dir.filePath(u"radio.pdf"_s);
        QVERIFY(w->saveTo(saved));
        std::unique_ptr<Poppler::Document> doc = Poppler::Document::loadFromData(readFile(saved));
        const auto fields = doc->page(0)->formFields();
        QCOMPARE(fields.size(), size_t(2));
        QCOMPARE(fields.at(0)->fullyQualifiedName(), fields.at(1)->fullyQualifiedName());
    }
};

QTEST_MAIN(DesignTest)
#include "designtest.moc"
