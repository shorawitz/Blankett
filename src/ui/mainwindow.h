// SPDX-FileCopyrightText: 2026 David Christensen
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "fieldspec.h"
#include "pagegeometry.h"

#include <KXmlGuiWindow>

#include <QByteArray>
#include <QHash>
#include <QList>

class PageView;
class PropertiesPanel;
class QAction;
class QActionGroup;

class ThumbnailPanel;
class MainWindow : public KXmlGuiWindow
{
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    bool openFile(const QString &path);
    PageView *pageView() const { return m_view; }
    PropertiesPanel *propertiesPanel() const { return m_panel; }
    ThumbnailPanel *pagesPanel() const { return m_pages; }
    QAction *toolAction(FieldSpec::Kind kind) const { return m_toolActions.value(int(kind)); }

    // The designed fields as FormWriter wants them: boxes in each page's own coordinates.
    QList<FieldSpec> fieldsToWrite() const;
    // The calculation order as FormWriter wants it: indexes into fieldsToWrite().
    QList<int> calculationOrderToWrite() const;
    // Asks for the calculation order in a dialog, and sets it as one undo step.
    void editCalculationOrder();
    // Writes the opened PDF with the designed fields to `path`, which Save then keeps
    // using. False if it wasn't saved, after saying why.
    bool saveTo(const QString &path);
    // What Save As offers: the opened file's name with "-form" added.
    QString suggestedSavePath() const;

protected:
    bool queryClose() override;

private:
    void setupActions();
    void open();
    bool save();
    bool saveAs();
    bool confirmDiscard();
    void updateTitle();
    void updateActions();

    PageView *m_view;
    PropertiesPanel *m_panel;
    ThumbnailPanel *m_pages = nullptr;
    QByteArray m_original;          // the file as opened; every save starts from it
    QList<PageGeometry> m_geometry; // how each page is shown
    QString m_openedPath;
    QString m_savePath;
    QHash<int, QAction *> m_toolActions; // by FieldSpec::Kind
    QAction *m_selectTool = nullptr;
    QActionGroup *m_tools = nullptr;
};
