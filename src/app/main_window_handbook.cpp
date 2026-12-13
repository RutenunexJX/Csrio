#include "main_window.hpp"

#include "register_handbook.hpp"
#include "workbench_controls.hpp"
#include "workspace_header.hpp"
#include "workspace_inspection.hpp"
#include "regmap/core/workspace_store.hpp"

#include <QAction>
#include <QApplication>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSplitter>
#include <QStatusBar>
#include <QTableView>
#include <QTimer>
#include <algorithm>

void MainWindow::connectHandbook()
{
    workspaceHeader_->setChangesButton(handbook_->changesButton());
    connect(handbook_, &RegisterHandbook::openRequested, openProjectAction_, &QAction::trigger);
    connect(handbook_, &RegisterHandbook::editorStateChanged, this, [this] {
        updateEditActions();
        if (controller_.hasExternalProjectChange())
            QTimer::singleShot(0, this, &MainWindow::adoptExternalRevisionIfClean);
    });
    connect(handbook_, &RegisterHandbook::selectionChanged, this, [this](const QString& id) {
        if (!toolsOpen()) useHandbookSelection(id);
    });
    handbook_->applyName = [this](const QString& id, const QString& value) {
        const auto result = applyPropertyEdit(id.toStdString(), "name", value);
        return result.status == PropertyEditStatus::rejected ? tr("Expected %1").arg(result.expectation) : QString{};
    };
    handbook_->leaveTools = [this] {
        if (!toolsOpen()) return true;
        if (auxiliaryNavigationBlocked_ || tableInteractionBlocked_ || !commitActiveEditor()) return false;
        closeTools(false);
        return true;
    };
    using Command = RegisterHandbook::Command;
    connect(handbook_, &RegisterHandbook::commandRequested, this,
        [this](Command command, const QString& key, const QPoint& point) {
            const auto* workspace = controller_.workspace();
            if (!workspace || (!key.isEmpty() && !controller_.currentInspection().contains(key))) return;
            if (command == Command::Menu) {
                showObjectMenu(key, point);
                return;
            }
            const auto id = key.toStdString();
            if (command == Command::AddRegister) {
                selectedAddressId_ = handbook_->currentPage().toStdString();
                selectedBlockId_ = id;
                addFirstRegister();
            } else if (command == Command::Properties) {
                editProperties(id);
            } else if (command == Command::AddField) {
                useHandbookSelection(key);
                const auto* reg = findRegister(id);
                if (!reg || reg->reserved) return;
                if (reg->enumValues.empty() && !reg->minimumValue && !reg->maximumValue) {
                    addField();
                } else if (applyPropertyEdit(id, "type", "field").status == PropertyEditStatus::changed) {
                    // Type conversion owns the destructive-change confirmation and creates the first field.
                    reg = findRegister(id);
                    if (reg && !reg->fields.empty()) {
                        const QString field = QString::fromStdString(reg->fields.front().id);
                        handbook_->locateObject(field);
                        handbook_->renameObject(field);
                    }
                }
            }
        });
    auto* range = new QAction(tr("Edit register range…"), projectMenu_);
    range->setObjectName("editRegisterRangeAction");
    const auto updateRange = [this, range] { range->setEnabled(!handbook_->currentBlock().isEmpty()); };
    connect(handbook_, &RegisterHandbook::selectionChanged, this, updateRange);
    updateRange();
    connect(range, &QAction::triggered, this, [this] {
        handbook_->requestNavigation([this] { openRegisterRange(); });
    });
    if (auto* projectMenu = projectMenu_) {
        projectMenu->insertAction(quickNavigationMenu_->menuAction(), range);
        projectMenu->insertAction(quickNavigationMenu_->menuAction(), recoveryDraftAction_);
        connect(projectMenu, &QMenu::aboutToShow, this, [this] {
            recoveryDraftAction_->setVisible(controller_.recoveryDraftAvailable());
        });
    }
    useHandbookSelection(handbook_->selectedObjectId());
    connect(handbook_, &RegisterHandbook::selectionChanged, this, [this] {
        if (!toolsOpen() && handbook_->hasFocus()) addSelectedObjectToRecent();
    });
}

void MainWindow::useHandbookSelection(const QString& id)
{
    selectedAddressId_.clear();
    selectedBlockId_.clear();
    selectedRegisterId_.clear();
    selectedFieldId_.clear();
    const auto& objects = controller_.currentInspection();
    // Follow identities, including nested fields, never labels in a different page.
    QString cursor = id;
    for (auto left = objects.size(); left > 0 && !cursor.isEmpty(); --left) {
        const auto it = objects.constFind(cursor);
        if (it == objects.cend()) break;
        if (it->kind == "field" && selectedFieldId_.empty()) selectedFieldId_ = cursor.toStdString();
        if (it->kind == "register") selectedRegisterId_ = cursor.toStdString();
        if (it->kind == "block") selectedBlockId_ = cursor.toStdString();
        if (it->kind == "address-space") selectedAddressId_ = cursor.toStdString();
        cursor = it->properties.value("parent").toString();
    }
    lastCommandView_ = handbook_;
    activeNavigationObjectId_ = !selectedRegisterId_.empty() ? selectedRegisterId_
        : !selectedBlockId_.empty() ? selectedBlockId_ : selectedAddressId_;
    updateFocusedSource();
    updateFavoritePresentation();
    updateEditActions();
}

bool MainWindow::toolsOpen() const
{
    return rangeRequested_ || !openFieldsRegisterId_.empty();
}

void MainWindow::openRegisterRange()
{
    const auto* block = findBlock(handbook_->currentBlock().toStdString());
    if (!block) return;
    selectedAddressId_ = handbook_->currentPage().toStdString();
    selectedBlockId_ = block->id;
    rangeRequested_ = true;
    openFieldsRegisterId_.clear();
    registerRange_->findChild<QLabel*>("rangeTitle")->setText(
        tr("Register range · %1").arg(QString::fromStdString(block->name)));
    updateTagFilter();
    populateRegisters();
    content_->setSizes({content_->height() / 2, content_->height() / 2, 0});
    registerView_->setFocus(Qt::OtherFocusReason);
    updateEditActions();
}

void MainWindow::closeTools(bool restoreSelection)
{
    if (!toolsOpen()) return;
    const auto key = selectedSessionObjectId();
    rangeRequested_ = false;
    openFieldsRegisterId_.clear();
    selectedTagFilter_.clear();
    fieldEditContextActive_ = false;
    lastCellTable_ = nullptr;
    lastCommandView_ = handbook_;
    fieldPanel_->hide();
    registerRange_->hide();
    clearInlineFailure();
    if (restoreSelection) {
        handbook_->locateObject(key);
        handbook_->setFocus(Qt::OtherFocusReason);
    }
    useHandbookSelection(handbook_->selectedObjectId());
}

void MainWindow::showObjectMenu(const QString& key, const QPoint& point)
{
    const auto* ws = controller_.workspace();
    const auto id = key.toStdString();
    if (!ws || id.empty()) return;
    const auto* page = findAddressSpace(id);
    const auto* block = findBlock(id);
    const auto* reg = findRegister(id);
    const auto* field = regmap::findField(*ws, id);
    if (!page && !block && !reg && !field) return;
    auto* menu = WorkbenchControls::menu(handbook_);
    menu->setObjectName("handbookObjectMenu");
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto revision = controller_.modelRevision();
    const auto action = [this, menu, key, revision](const QString& text, const char* name, auto fn) {
        auto* item = menu->addAction(text);
        item->setObjectName(name);
        connect(item, &QAction::triggered, this, [this, key, revision, fn] {
            if (controller_.modelRevision() != revision || !controller_.currentInspection().contains(key)) {
                statusBar()->showMessage(tr("Project changed. Reopen the object menu."), 5000);
                return;
            }
            handbook_->locateObject(key);
            useHandbookSelection(key);
            fn();
        });
        return item;
    };
    const auto editId = [this, id] { editProperties(id); };
    if (page || block) {
        const auto pageId = page ? id : handbook_->currentPage().toStdString();
        if (block) {
            action(tr("Edit block…"), "editBlock", editId);
            action(tr("Add register"), "newRegisterContextAction", [this, id] { addRegister(id); });
            action(tr("Edit register range…"), "editBlockRange", [this] { openRegisterRange(); });
            menu->addSeparator();
        }
        action(tr("Edit page…"), "editPage", [this, pageId] { editProperties(pageId); });
        action(tr("Add block"), "newBlockContextAction", [this, pageId] { addBlock(pageId); });
        action(tr("Add page"), "addHandbookPage", [this] { addAddressSpace(); });
        menu->addSeparator();
        action(page ? tr("Copy page") : tr("Copy block"), "copyHierarchyContextAction",
               [this, id] { copyHierarchySelection(id); });
        action(tr("Paste page or block"), "pasteHierarchyContextAction", [this, id] {
            pasteHierarchySelection(id);
            const auto selected = selectedBlockId_.empty() ? selectedAddressId_ : selectedBlockId_;
            handbook_->locateObject(QString::fromStdString(selected));
        })->setEnabled(hierarchyClipboardValid_);
        const auto addMoves = [&](const auto& siblings) {
            const auto here = std::ranges::find_if(siblings, [&](const auto& item) { return item.id == id; });
            if (here == siblings.end()) return;
            if (here != siblings.begin())
                action(tr("Move up"), "moveScopeUp", [this, id, target = (here-1)->id] {
                    moveHierarchyObject(id, target, Placement::before);
                });
            if (here+1 != siblings.end())
                action(tr("Move down"), "moveScopeDown", [this, id, target = (here+1)->id] {
                    moveHierarchyObject(id, target, Placement::after);
                });
        };
        if (page) addMoves(ws->addressSpaces);
        else if (const auto* parent = findAddressSpace(pageId)) {
            addMoves(parent->blocks);
            if (ws->addressSpaces.size() > 1) {
                auto* move = menu->addMenu(tr("Move block to page"));
                for (const auto& destination : ws->addressSpaces) {
                    if (destination.id == pageId) continue;
                    auto* item = action(QString::fromStdString(destination.name), "moveBlockToPage",
                        [this, id, target = destination.id] { moveHierarchyObject(id, target, Placement::inside); });
                    menu->removeAction(item);
                    move->addAction(item);
                }
            }
        }
    } else {
        action(reg ? tr("Edit register…") : tr("Edit field…"), "editObjectProperties", editId);
        action(tr("Rename"), "renameObject", [this, key] { handbook_->renameObject(key); });
        if (reg) {
            action(tr("Duplicate register"), "duplicateRegister", [this] { duplicateSelectedRegister(); });
            action(tr("Edit register range…"), "editBlockRange", [this] { openRegisterRange(); });
        } else {
            action(tr("Duplicate field"), "duplicateField", [this] { duplicateSelectedField(); });
            if (field->type == regmap::FieldType::structure)
                action(tr("Add subfield"), "addSubfield", [this] { addSubfield(); });
        }
        const auto type = reg ? reg->type : field->type;
        if (type == regmap::FieldType::structure || field || type == regmap::FieldType::enumeration ||
            type == regmap::FieldType::boolean) {
            action(tr("Field layout and enum values…"), "editFieldLayout", [this] {
                openFieldsRegisterId_ = selectedRegisterId_;
                populateFields(findRegister(selectedRegisterId_));
                auto* view = fieldView_->isHidden() ? enumView_ : fieldView_;
                view->setFocus(Qt::OtherFocusReason);
            });
        }
    }
    menu->addSeparator();
    if (!field) {
        const bool favorite = std::ranges::find(favoriteObjectIds_, id) != favoriteObjectIds_.end();
        action(favorite ? tr("Remove from favorites") : tr("Add to favorites"), "favoriteObject",
               [this] { toggleFavoriteObject(); });
    }
    const auto source = page ? page->source : block ? block->source : reg ? reg->source : field->source;
    if (!source.workbook.empty())
        action(tr("Open Source"), "openObjectSource", [this, source] { openSource(source); });
    action(tr("Check References"), "checkReferencesAction", [this, id] { showReferenceChecks(id); });
    menu->addSeparator();
    action(page ? tr("Delete page…") : block ? tr("Delete block…") :
           reg ? tr("Delete register…") : tr("Delete field…"), "deleteObject", [this, id] { deleteObject(id); });
    menu->popup(point);
}
