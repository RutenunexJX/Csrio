#include "table_selection_utils.hpp"

#include <QAbstractItemView>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QTableView>

#include <algorithm>

namespace regmap::ui {

void configureDataTable(QTableView* view)
{
    if (view == nullptr) {
        return;
    }
    view->setSelectionBehavior(QAbstractItemView::SelectItems);
    view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view->setAlternatingRowColors(true);
    view->setSortingEnabled(false);
    view->setShowGrid(true);
    view->setWordWrap(false);
    view->setCornerButtonEnabled(false);
    view->verticalHeader()->setVisible(false);
    view->verticalHeader()->setDefaultSectionSize(28);
    view->horizontalHeader()->setMinimumSectionSize(72);
    view->horizontalHeader()->setStretchLastSection(true);
}

void configureRowSelectionGutter(QTableView* view)
{
    if (view == nullptr) {
        return;
    }
    auto* gutter = view->verticalHeader();
    gutter->setVisible(true);
    gutter->setSectionsClickable(true);
    gutter->setHighlightSections(true);
    gutter->setFixedWidth(38);
    gutter->setDefaultAlignment(Qt::AlignCenter);
    gutter->setToolTip(
        QStringLiteral(
            "Click a row number to select the complete object. Cell selections remain available for ordinary copy and paste."));
}

std::vector<int> fullySelectedRows(const QTableView* view)
{
    std::vector<int> rows;
    if (view == nullptr || view->model() == nullptr ||
        view->selectionModel() == nullptr) {
        return rows;
    }
    const auto selected = view->selectionModel()->selectedRows();
    rows.reserve(static_cast<std::size_t>(selected.size()));
    for (const auto& index : selected)
        if (!index.parent().isValid()) rows.push_back(index.row());
    std::ranges::sort(rows);
    return rows;
}

int fullySelectedRowCount(const QTableView* view)
{
    return static_cast<int>(fullySelectedRows(view).size());
}

} // namespace regmap::ui
