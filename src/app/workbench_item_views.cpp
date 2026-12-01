#include "workbench_controls.hpp"

#include <QApplication>
#include <QHeaderView>
#include <QListView>
#include <QListWidget>
#include <QStatusBar>
#include <QTableView>

#include <ElaListView.h>
#include <ElaListWidget.h>
#include <ElaStatusBar.h>
#include <ElaTableView.h>

namespace WorkbenchControls {
namespace {
void prepareView(QAbstractItemView* view)
{
    view->setProperty("regmapElaItemView", true);
    view->setProperty("ElaUseQtItemSemantics", true);
    view->setFont(qApp->font());
    view->setStyleSheet({});
    view->setTextElideMode(Qt::ElideRight);
    view->setFocusPolicy(Qt::StrongFocus);
    enableSmoothScrolling(view);
}
}

QStatusBar* statusBar(QWidget* parent)
{
    auto* bar = new ElaStatusBar(parent);
    bar->setObjectName(QStringLiteral("workbenchStatusBar"));
    bar->setFont(qApp->font());
    bar->setMinimumHeight(qMax(28, bar->fontMetrics().height() + 10));
    bar->setMaximumHeight(QWIDGETSIZE_MAX);
    bar->setContentsMargins(8, 0, 0, 0);
    bar->setStyleSheet({});
    return bar;
}

QListView* listView(QWidget* parent)
{
    auto* view = new ElaListView(parent);
    prepareView(view);
    view->setItemHeight(qMax(28, view->fontMetrics().height() + 10));
    return view;
}

QListWidget* listWidget(QWidget* parent)
{
    auto* view = new ElaListWidget(parent);
    prepareView(view);
    return view;
}

QTableView* resultTable(QWidget* parent)
{
    auto* view = new ElaTableView(parent);
    prepareView(view);
    for (auto* header : {view->horizontalHeader(), view->verticalHeader()}) {
        header->setProperty("regmapElaItemView", true);
        header->setFont(qApp->font());
    }
    return view;
}
}
