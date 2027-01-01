/*
 * ct_protected_area.cc
 *
 * Copyright 2026 Martin Tosas <https://github.com/martinakos>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

#include "ct_protected_area.h"
#include "ct_actions.h"
#include "ct_drawing.h"
#include "ct_main_win.h"
#include "ct_storage_xml.h"
#include "ct_command_bridge.h"
#include "ct_logging.h"
#include "ct_command.h"
#include "ct_storage_control.h"
#include "ct_text_view.h"
#include "ct_timeline_panel.h"
#include "ct_misc_utils.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <ctime>
#include <glibmm/checksum.h>
#include <glibmm/main.h>

namespace CtProtectedAreaSerial {

namespace {

const char PAYLOAD_ROOT_ELEMENT[]{"cherrytree_protected_area"};
const char PAYLOAD_VERSION[]{"1"};

void for_each_element(xmlpp::Element* pElement, const std::function<void(xmlpp::Element*)>& f_element)
{
    f_element(pElement);
    for (xmlpp::Node* pChild : pElement->get_children()) {
        if (auto pChildElement = dynamic_cast<xmlpp::Element*>(pChild)) for_each_element(pChildElement, f_element);
    }
}

// Older versions may have given the number of a node of a locked area to a new node: here these nodes of
// the area get a new number, also in the links of the texts, images and cells. Returns the new numbers
std::map<gint64, gint64> renumber_taken_nodes(CtMainWin* pCtMainWin, xmlpp::Element* pAreaElement, const gint64 rootNodeId)
{
    CtTreeStore& ctTreeStore = pCtMainWin->get_tree_store();
    auto f_id = [](xmlpp::Element* pElement, const char* attribute) {
        return CtStrUtil::gint64_from_gstring(pElement->get_attribute_value(attribute).c_str());
    };
    std::set<gint64> ids;
    for_each_element(pAreaElement, [&](xmlpp::Element* pElement) {
        if (pElement->get_name() == "node") ids.insert(f_id(pElement, "unique_id"));
    });
    ids.erase(rootNodeId);
    // Undo can bring back a deleted node. No step is about the nodes of the area: they went away with the lock
    std::set<gint64> inHistory;
    auto* pBridge = pCtMainWin->get_command_bridge();
    if (pBridge and pBridge->isActive()) inHistory = pBridge->getCommandManager().nodesInCommandsOf(ids);

    gint64 nextId = ctTreeStore.node_id_get();
    if (not ids.empty()) nextId = std::max(nextId, *ids.rbegin() + 1);
    if (not inHistory.empty()) nextId = std::max(nextId, *inHistory.rbegin() + 1);
    std::map<gint64, gint64> newIds;
    for (const gint64 nodeId : ids) {
        if (ctTreeStore.get_node_from_node_id(nodeId) or 0u != inHistory.count(nodeId)) newIds[nodeId] = nextId++;
    }
    if (newIds.empty()) return newIds;

    const std::string linkStart = CtConst::LINK_TYPE_NODE + CtConst::CHAR_SPACE;
    for_each_element(pAreaElement, [&](xmlpp::Element* pElement) {
        if (pElement->get_name() == "node") {
            for (const char* const attribute : {"unique_id", "master_id"}) {
                const auto it = newIds.find(f_id(pElement, attribute));
                if (newIds.end() != it) pElement->set_attribute(attribute, std::to_string(it->second));
            }
        }
        // "node 12", or "node 12 name of the anchor"
        const std::string link = Glib::ustring{pElement->get_attribute_value(CtConst::TAG_LINK)}.raw();
        if (str::startswith(link, linkStart)) {
            const size_t end = std::min(link.find(CtConst::CHAR_SPACE, linkStart.size()), link.size());
            const auto it = newIds.find(CtStrUtil::gint64_from_gstring(link.substr(linkStart.size(), end - linkStart.size()).c_str()));
            if (newIds.end() != it) pElement->set_attribute(CtConst::TAG_LINK, linkStart + std::to_string(it->second) + link.substr(end));
        }
    });
    return newIds;
}

} // anonymous namespace

std::string subtree_to_xml(CtMainWin* pCtMainWin, CtTreeIter& rootIter)
{
    if (not rootIter) {
        spdlog::error("!! {} invalid root iter", __FUNCTION__);
        return std::string{};
    }
    try {
        xmlpp::Document xmlDoc;
        xmlpp::Element* pRootElement = xmlDoc.create_root_node(PAYLOAD_ROOT_ELEMENT);
        pRootElement->set_attribute("version", PAYLOAD_VERSION);

        CtStorageXmlHelper xmlHelper{pCtMainWin};
        std::function<void(CtTreeIter&, xmlpp::Element*)> f_nodeToXmlRecursive;
        f_nodeToXmlRecursive = [&](CtTreeIter& ctTreeIter, xmlpp::Element* pParentElement) {
            // node_to_xml reads the buffer, which forces the lazy load; an area is
            // only ever serialised while unlocked, so it must be there
            if (not ctTreeIter.get_node_text_buffer()) {
                throw std::runtime_error(str::format(_("Failed to retrieve the content of the node '%s'"),
                                                     ctTreeIter.get_node_name().raw()));
            }
            xmlpp::Element* pNodeElement = xmlHelper.node_to_xml(&ctTreeIter,
                                                                 pParentElement,
                                                                 std::string{}/*multifile_dir*/,
                                                                 nullptr/*storage_cache*/,
                                                                 CtExporting::NONESAVE,
                                                                 nullptr/*pExpoMasterReassign*/,
                                                                 0/*start_offset*/,
                                                                 -1/*end_offset*/);
            CtTreeIter ctTreeIterChild = ctTreeIter.first_child();
            while (ctTreeIterChild) {
                f_nodeToXmlRecursive(ctTreeIterChild, pNodeElement);
                ++ctTreeIterChild;
            }
        };
        f_nodeToXmlRecursive(rootIter, pRootElement);

        // Bookmarks pointing into the area travel with it: locking drops the
        // nodes from the tree, and BridgeObserver::onNodeDeleted removes their
        // bookmarks, so without this they would be lost on the first lock.
        {
            CtTreeStore& ctTreeStore = pCtMainWin->get_tree_store();
            std::vector<std::string> bookmarkedIds;
            std::function<void(CtTreeIter)> f_collectBookmarks;
            f_collectBookmarks = [&](CtTreeIter iter) {
                while (iter) {
                    if (ctTreeStore.is_node_bookmarked(iter.get_node_id())) {
                        bookmarkedIds.push_back(std::to_string(iter.get_node_id()));
                    }
                    f_collectBookmarks(iter.first_child());
                    ++iter;
                }
            };
            f_collectBookmarks(rootIter);
            if (not bookmarkedIds.empty()) {
                pRootElement->set_attribute("bookmarks", str::join(bookmarkedIds, ","));
            }
        }
        return xmlDoc.write_to_string();
    }
    catch (std::exception& e) {
        spdlog::error("!! {} node {}", __FUNCTION__, rootIter.get_node_id());
        return std::string{};
    }
}

bool subtree_from_xml(CtMainWin* pCtMainWin, const std::string& xmlText, CtTreeIter& rootIter, bool* pRenumbered/*= nullptr*/)
{
    if (not rootIter) {
        spdlog::error("!! {} invalid root iter", __FUNCTION__);
        return false;
    }
    try {
        xmlpp::DomParser xmlParser;
        parse_memory_lenient(xmlParser, xmlText);
        if (not xmlParser) return false;
        xmlpp::Element* pRootElement = xmlParser.get_document()->get_root_node();
        if (not pRootElement or pRootElement->get_name() != PAYLOAD_ROOT_ELEMENT) {
            spdlog::error("!! {} unexpected payload root element", __FUNCTION__);
            return false;
        }
        // exactly one <node>, the protected root itself
        xmlpp::Element* pProtectedRootNodeElement{nullptr};
        for (xmlpp::Node* pNode : pRootElement->get_children()) {
            if (pNode->get_name() == "node") {
                if (pProtectedRootNodeElement) {
                    spdlog::error("!! {} more than one root node in the payload", __FUNCTION__);
                    return false;
                }
                pProtectedRootNodeElement = static_cast<xmlpp::Element*>(pNode);
            }
        }
        if (not pProtectedRootNodeElement) {
            spdlog::error("!! {} no node element in the payload", __FUNCTION__);
            return false;
        }

        const std::map<gint64, gint64> newIds = renumber_taken_nodes(pCtMainWin, pProtectedRootNodeElement, rootIter.get_node_id());
        if (pRenumbered) *pRenumbered = not newIds.empty();

        CtStorageXmlHelper xmlHelper{pCtMainWin};
        CtTreeStore& ctTreeStore = pCtMainWin->get_tree_store();

        // the root node already exists in the tree, only its content comes back
        const std::string rootSyntax = pProtectedRootNodeElement->get_attribute_value("prog_lang");
        std::list<CtAnchoredWidget*> rootWidgets;
        Glib::RefPtr<Gtk::TextBuffer> pRootBuffer = xmlHelper.create_buffer_and_widgets_from_xml(
            pProtectedRootNodeElement, rootSyntax, rootWidgets, nullptr/*text_insert_pos*/,
            -1/*force_offset*/, std::string{}/*multifile_dir*/);
        if (not pRootBuffer) {
            spdlog::error("!! {} could not rebuild the root buffer", __FUNCTION__);
            return false;
        }
        rootIter.set_node_text_buffer(pRootBuffer, rootSyntax);
        if (not rootWidgets.empty()) {
            // the text view gets them with the page: it still shows another buffer now
            ctTreeStore.addAnchoredWidgets(rootIter, rootWidgets, nullptr/*pTextView*/);
        }
        const std::vector<CtDrawingCanvas> canvases = CtXmlHelper::drawing_canvases_from_xml(pProtectedRootNodeElement);
        rootIter.set_drawing_canvases(canvases);
        auto* pBridge = pCtMainWin->get_command_bridge();
        if (pBridge and pBridge->isActive()) {
            auto pNodeModel = pBridge->getDocumentModel()->getNodeById(rootIter.get_node_id());
            if (pNodeModel) {
                pNodeModel->getDrawingCanvasesMut() = canvases;
            }
        }

        // and the descendants are appended back under it, with their ids;
        // a new_id other than -1 also makes the buffers build eagerly, which is
        // what we want because the decrypted payload is thrown away right after
        CtDelayedTextBufferMap unusedDelayedBuffers;
        std::function<void(xmlpp::Element*, Gtk::TreeModel::iterator)> f_childrenFromXmlRecursive;
        f_childrenFromXmlRecursive = [&](xmlpp::Element* pParentElement, Gtk::TreeModel::iterator parentIter) {
            gint64 sequence{0};
            for (xmlpp::Node* pNode : pParentElement->get_children()) {
                if (pNode->get_name() != "node") continue;
                xmlpp::Element* pNodeElement = static_cast<xmlpp::Element*>(pNode);
                ++sequence;
                const gint64 nodeId = CtStrUtil::gint64_from_gstring(
                    pNodeElement->get_attribute_value("unique_id").c_str());
                Gtk::TreeModel::iterator newIter = xmlHelper.node_from_xml(pNodeElement,
                                                                          sequence,
                                                                          parentIter,
                                                                          nodeId/*new_id, keeps the id*/,
                                                                          nullptr/*pHasDuplicatedId*/,
                                                                          nullptr/*pIsSharedNonMaster*/,
                                                                          nullptr/*pImportedIdsRemap*/,
                                                                          unusedDelayedBuffers,
                                                                          false/*isDryRun*/,
                                                                          std::string{}/*multifile_dir*/);
                if (not newIter) {
                    spdlog::error("!! {} could not restore node {}", __FUNCTION__, nodeId);
                    continue;
                }
                f_childrenFromXmlRecursive(pNodeElement, newIter);
            }
        };
        f_childrenFromXmlRecursive(pProtectedRootNodeElement, rootIter);

        // restore the bookmarks that were saved with the area
        const Glib::ustring bookmarksAttr = pRootElement->get_attribute_value("bookmarks");
        if (not bookmarksAttr.empty()) {
            bool anyAdded{false};
            for (const std::string& idStr : str::split(bookmarksAttr.raw(), ",")) {
                if (idStr.empty()) continue;
                gint64 bookmarkNodeId = CtStrUtil::gint64_from_gstring(idStr.c_str());
                if (const auto it = newIds.find(bookmarkNodeId); newIds.end() != it) bookmarkNodeId = it->second;
                if (ctTreeStore.bookmarks_add(bookmarkNodeId)) anyAdded = true;
            }
            if (anyAdded) {
                ctTreeStore.pending_edit_db_bookmarks();
                pCtMainWin->menu_set_bookmark_menu_items();
            }
        }
        return true;
    }
    catch (std::exception& e) {
        spdlog::error("!! {} node {}", __FUNCTION__, rootIter.get_node_id());
        return false;
    }
}

} // namespace CtProtectedAreaSerial

// ── CtProtectedAreas ───────────────────────────────────────────────────────

static std::string _checksum(const std::string& text)
{
    #if GTKMM_MAJOR_VERSION >= 4
    return Glib::Checksum::compute_checksum(Glib::Checksum::Type::SHA256, text);
    #else
    return Glib::Checksum::compute_checksum(Glib::Checksum::CHECKSUM_SHA256, text);
    #endif
}

void CtProtectedAreas::load_records(std::vector<CtProtectedAreaRecord> records,
                                    const std::vector<gint64>& staleAreaIds,
                                    const gint64 maxNodeId)
{
    clear();
    _maxNodeId = maxNodeId;
    for (CtProtectedAreaRecord& record : records) {
        _records[record.nodeId] = std::move(record);
    }
    // orphaned blobs the storage spotted: clear them out on the next save
    for (const gint64 staleId : staleAreaIds) {
        _areaIdsToRemove.insert(staleId);
    }
    if (not staleAreaIds.empty()) {
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/);
    }
    // the tree was built before the areas were known, so the roots still show
    // whatever aux icon they had; refresh them now
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    for (const auto& recordPair : _records) {
        CtTreeIter rootIter = ctTreeStore.get_node_from_node_id(recordPair.first);
        if (rootIter) ctTreeStore.update_node_aux_icon(rootIter);
    }
}

void CtProtectedAreas::clear()
{
    timer_stop();
    for (auto& keyPair : _derivedKeys) {
        CtCrypto::wipe(keyPair.second);
    }
    _derivedKeys.clear();
    _records.clear();
    _sealedChecksums.clear();
    _lockedNodeIds.clear();
    _newAreas = NewAreas{};
    _areaIdsToRemove.clear();
    _maxNodeId = 0;
}

std::vector<gint64> CtProtectedAreas::area_ids() const
{
    std::vector<gint64> ids;
    ids.reserve(_records.size());
    for (const auto& recordPair : _records) ids.push_back(recordPair.first);
    return ids;
}

gint64 CtProtectedAreas::enclosing_area_id(CtTreeIter iter) const
{
    while (iter) {
        const gint64 nodeId = iter.get_node_id();
        if (is_protected_root(nodeId)) return nodeId;
        iter = iter.parent();
    }
    return 0;
}

gint64 CtProtectedAreas::locked_area_of(const gint64 nodeId) const
{
    if (is_locked(nodeId)) return nodeId;
    if (_pCtMainWin->get_tree_store().get_node_from_node_id(nodeId)) return 0;
    for (const auto& [areaId, nodeIds] : _lockedNodeIds) {
        if (is_locked(areaId) and std::find(nodeIds.begin(), nodeIds.end(), nodeId) != nodeIds.end()) return areaId;
    }
    return 0;
}

CtTimelineEntry CtProtectedAreas::protected_timeline_entry(const gint64 areaId) const
{
    CtTimelineEntry entry;
    entry.nodeId = areaId;
    entry.actionType = CtTimelinePanel::PROTECTED_ACTION_TYPE;
    entry.actionDescription = _("Protected");
    if (CtTreeIter rootIter = _pCtMainWin->get_tree_store().get_node_from_node_id(areaId)) {
        entry.nodeName = rootIter.get_node_name().raw();
        entry.nodePath = CtMiscUtil::get_node_hierarchical_name(rootIter, " / ", false/*for_filename*/);
    }
    return entry;
}

gint64 CtProtectedAreas::timeline_entry_area_id(const CtTimelineEntry& entry) const
{
    if (_records.empty()) return 0;
    if (is_protected_root(entry.nodeId)) return entry.nodeId;
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    if (CtTreeIter nodeIter = ctTreeStore.get_node_from_node_id(entry.nodeId)) {
        return enclosing_area_id(nodeIter);
    }
    for (const auto& recordPair : _records) {
        CtTreeIter rootIter = ctTreeStore.get_node_from_node_id(recordPair.first);
        if (not rootIter) continue;
        const std::string pathStart = CtMiscUtil::get_node_hierarchical_name(rootIter, " / ", false/*for_filename*/) + " / ";
        if (str::startswith(entry.nodePath, pathStart)) return recordPair.first;
    }
    return 0;
}

bool CtProtectedAreas::hide_timeline_content(std::vector<CtTimelineEntry>& entries,
                                             const std::unordered_map<gint64, gint64>& areaByNode) const
{
    std::vector<CtTimelineEntry> shown;
    bool changed{false};
    // the stay in an area being replaced: the positions of its entries in shown
    gint64 currAreaId{0};
    std::optional<size_t> protectedIdx, visitIdx;
    for (CtTimelineEntry& entry : entries) {
        gint64 areaId = timeline_entry_area_id(entry);
        if (0 == areaId) {
            const auto itArea = areaByNode.find(entry.nodeId);
            if (areaByNode.end() != itArea) areaId = itArea->second;
        }
        if (areaId != currAreaId) {
            currAreaId = areaId;
            protectedIdx.reset();
            visitIdx.reset();
        }
        if (0 == areaId) {
            shown.push_back(std::move(entry));
            continue;
        }
        const bool isVisit = CtTimelinePanel::VISIT_ACTION_TYPE == entry.actionType;
        if (entry.nodeId != areaId or (not isVisit and CtTimelinePanel::PROTECTED_ACTION_TYPE != entry.actionType)) {
            changed = true;
        }
        CtTimelineEntry hidden = protected_timeline_entry(areaId);
        hidden.timestamp = entry.timestamp;
        hidden.useDay = entry.useDay;
        if (isVisit) {
            hidden.actionType = entry.actionType;
            hidden.actionDescription = entry.actionDescription;
            // the visit that started the stay is the oldest, and comes after the actions
            if (visitIdx) {
                shown[*visitIdx] = std::move(hidden);
                changed = true;
                continue;
            }
            visitIdx = shown.size();
        }
        else {
            if (protectedIdx) { // the newest is the one kept
                changed = true;
                continue;
            }
            protectedIdx = shown.size();
            if (visitIdx) {
                shown.insert(shown.begin() + *visitIdx, std::move(hidden));
                std::swap(protectedIdx, visitIdx);
                changed = true;
                continue;
            }
        }
        shown.push_back(std::move(hidden));
    }
    entries = std::move(shown);
    return changed;
}

void CtProtectedAreas::hide_timeline_content_of(CtTreeIter iter)
{
    if (auto* pPanel = _pCtMainWin->get_timeline_panel()) pPanel->hide_protected_content();
    if (auto* pStorage = _pCtMainWin->get_ct_storage()) {
        std::vector<gint64> nodeIds = _descendant_ids(iter);
        nodeIds.push_back(iter.get_node_id());
        pStorage->pending_hide_timeline_nodes(nodeIds, enclosing_area_id(iter));
    }
}

std::vector<gint64> CtProtectedAreas::_descendant_ids(CtTreeIter rootIter) const
{
    std::vector<gint64> ids;
    if (not rootIter) return ids;
    std::function<void(CtTreeIter)> f_collect;
    f_collect = [&](CtTreeIter iter) {
        while (iter) {
            ids.push_back(iter.get_node_id());
            f_collect(iter.first_child());
            ++iter;
        }
    };
    f_collect(rootIter.first_child());
    return ids;
}

std::set<gint64> CtProtectedAreas::node_ids_owned_by_areas() const
{
    std::set<gint64> ids;
    if (_records.empty()) return ids;
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    for (const auto& recordPair : _records) {
        CtTreeIter rootIter = ctTreeStore.get_node_from_node_id(recordPair.first);
        if (not rootIter) continue; // locked: the descendants are not in the tree
        for (const gint64 nodeId : _descendant_ids(rootIter)) ids.insert(nodeId);
    }
    return ids;
}

void CtProtectedAreas::_note_max_node_id(CtTreeIter rootIter)
{
    for (const gint64 nodeId : _descendant_ids(rootIter)) _maxNodeId = std::max(_maxNodeId, nodeId);
}

void CtProtectedAreas::_drop_descendants(CtTreeIter rootIter)
{
    auto* pBridge = _pCtMainWin->get_command_bridge();
    if (not pBridge or not pBridge->isActive()) {
        spdlog::error("!! {} the command bridge is required", __FUNCTION__);
        return;
    }
    // Remove through the model and let BridgeObserver::onNodeDeleted do the rest:
    // it erases the GTK rows, cleans the navigation history and the bookmarks,
    // moves the cursor off a node about to die, and marks the rows for removal
    // from the database. Reimplementing that here would miss the stale iterator
    // guard it carries.
    std::vector<gint64> childIds;
    for (CtTreeIter child = rootIter.first_child(); child; ++child) {
        childIds.push_back(child.get_node_id());
    }
    auto pDocModel = pBridge->getDocumentModel();
    for (const gint64 childId : childIds) {
        if (pDocModel->getNodeById(childId)) {
            pDocModel->removeNodeWithChildren(childId);
        }
    }
}

bool CtProtectedAreas::protect(CtTreeIter rootIter, const std::string& password, Glib::ustring& rError)
{
    if (not rootIter) { rError = _("Invalid node."); return false; }
    if (password.empty()) { rError = _("The Password Fields Must be Filled."); return false; }

    const gint64 rootNodeId = rootIter.get_node_id();
    if (is_protected_root(rootNodeId)) {
        rError = _("This node is already password protected.");
        return false;
    }
    if (0 != enclosing_area_id(rootIter)) {
        rError = _("This node is already inside a password protected area.");
        return false;
    }
    for (const gint64 descendantId : _descendant_ids(rootIter)) {
        if (is_protected_root(descendantId)) {
            rError = _("A password protected area cannot contain another one.");
            return false;
        }
    }
    // A shared node group must sit wholly inside the area or wholly outside it.
    // Locking removes the nodes inside from the tree, and an instance left
    // outside would then point at a master that is no longer there.
    {
        std::set<gint64> insideIds{rootNodeId};
        for (const gint64 descendantId : _descendant_ids(rootIter)) insideIds.insert(descendantId);
        CtSharedNodesMap sharedNodesMap;
        _pCtMainWin->get_tree_store().populate_shared_nodes_map(sharedNodesMap);
        for (const auto& groupPair : sharedNodesMap) {
            std::set<gint64> wholeGroup = groupPair.second;
            wholeGroup.insert(groupPair.first); // the master itself
            unsigned numInside{0u};
            for (const gint64 groupNodeId : wholeGroup) {
                if (0u != insideIds.count(groupNodeId)) ++numInside;
            }
            if (0u != numInside and wholeGroup.size() != numInside) {
                rError = _("This area contains a shared node whose other instances are outside it.\n"
                           "Move them in or out before protecting the area.");
                return false;
            }
        }
    }

    const std::string payloadXml = CtProtectedAreaSerial::subtree_to_xml(_pCtMainWin, rootIter);
    if (payloadXml.empty()) { rError = _("Failed to read the content of the area."); return false; }

    CtProtectedAreaRecord record;
    record.nodeId = rootNodeId;
    record.tsLastSave = std::time(nullptr);
    if (not CtCrypto::seal(payloadXml, password, record.envelope)) {
        rError = _("Failed to encrypt the content of the area.");
        return false;
    }
    std::string derivedKey = CtCrypto::derive_key(password, record.envelope.kdfSalt, record.envelope.kdfIterations);
    if (derivedKey.empty()) { rError = _("Failed to derive the encryption key."); return false; }

    _records[rootNodeId] = std::move(record);
    _derivedKeys[rootNodeId] = std::move(derivedKey);
    _sealedChecksums[rootNodeId] = _checksum(payloadXml);
    _note_max_node_id(rootIter);
    _pCtMainWin->get_tree_store().update_node_aux_icon(rootIter);
    _newAreas.areaIds.insert(rootNodeId);
    _newAreas.nodes[rootNodeId] = rootIter.get_node_creating_time();
    for (const gint64 descendantId : _descendant_ids(rootIter)) {
        _newAreas.nodes[descendantId] = _pCtMainWin->get_tree_store().get_node_from_node_id(descendantId).get_node_creating_time();
    }

    // the descendants keep living in the tree while the area is unlocked, but
    // their rows must go: from now on they exist only inside the blob
    std::vector<gint64> descendantIds = _descendant_ids(rootIter);
    if (not descendantIds.empty()) {
        _pCtMainWin->get_tree_store().pending_rm_db_nodes(descendantIds);
    }
    hide_timeline_content_of(rootIter);
    // and the root's own row must be rewritten, or the plaintext that was
    // already saved in its txt column would simply stay there
    rootIter.pending_edit_db_node_prop();
    rootIter.pending_edit_db_node_buff();
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro, false/*new_machine_state*/, &rootIter);
    timer_restart();
    return true;
}

bool CtProtectedAreas::_reseal_from_tree(const gint64 nodeId, bool& rChanged, Glib::ustring& rError)
{
    rChanged = false;
    auto itRecord = _records.find(nodeId);
    auto itKey = _derivedKeys.find(nodeId);
    if (_records.end() == itRecord or _derivedKeys.end() == itKey) {
        rError = _("The area is not unlocked.");
        return false;
    }
    CtTreeIter rootIter = _pCtMainWin->get_tree_store().get_node_from_node_id(nodeId);
    if (not rootIter) { rError = _("Invalid node."); return false; }
    _note_max_node_id(rootIter);

    const std::string payloadXml = CtProtectedAreaSerial::subtree_to_xml(_pCtMainWin, rootIter);
    if (payloadXml.empty()) { rError = _("Failed to read the content of the area."); return false; }
    const std::string checksum = _checksum(payloadXml);
    const auto itChecksum = _sealedChecksums.find(nodeId);
    if (_sealedChecksums.end() != itChecksum and checksum == itChecksum->second) return true;
    rChanged = true;
    // seal_with_key keeps the salt, so the derived key stays valid and the
    // expensive derivation is not repeated; only the iv is fresh
    if (not CtCrypto::seal_with_key(payloadXml, itKey->second, itRecord->second.envelope)) {
        rError = _("Failed to encrypt the content of the area.");
        return false;
    }
    itRecord->second.tsLastSave = std::time(nullptr);
    _sealedChecksums[nodeId] = checksum;
    return true;
}

void CtProtectedAreas::_purge_history(const gint64 areaId)
{
    CtCommandBridge* const pBridge = _pCtMainWin->get_command_bridge();
    if (not pBridge or not pBridge->isActive()) return;
    CtTreeStore& treeStore = _pCtMainWin->get_tree_store();
    std::map<gint64, gint64> parentIds;
    treeStore.get_store()->foreach_iter([&](const Gtk::TreeModel::iterator& iter) {
        const CtTreeIter treeIter = treeStore.to_ct_tree_iter(iter);
        const CtTreeIter parentIter = treeIter.parent();
        parentIds[treeIter.get_node_id()] = parentIter ? parentIter.get_node_id() : 0;
        return false; /* continue */
    });
    pBridge->getCommandManager().forgetArea(areaId, parentIds);
}

bool CtProtectedAreas::seal_changes_below(CtTreeIter topIter, Glib::ustring& rError)
{
    std::vector<gint64> nodeIds = _descendant_ids(topIter);
    nodeIds.push_back(topIter.get_node_id());
    for (const gint64 nodeId : nodeIds) {
        bool isChanged{false};
        if (is_unlocked(nodeId) and not _reseal_from_tree(nodeId, isChanged, rError)) return false;
    }
    return true;
}

void CtProtectedAreas::_forget_key(const gint64 nodeId)
{
    const auto it = _derivedKeys.find(nodeId);
    if (_derivedKeys.end() == it) return;
    CtCrypto::wipe(it->second);
    _derivedKeys.erase(it);
}

bool CtProtectedAreas::lock(const gint64 nodeId, Glib::ustring& rError)
{
    if (not is_protected_root(nodeId)) { rError = _("This node is not password protected."); return false; }
    if (not is_unlocked(nodeId)) return true; // already locked, nothing to do

    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    CtTreeIter rootIter = ctTreeStore.get_node_from_node_id(nodeId);
    auto* pBridge = _pCtMainWin->get_command_bridge();
    if (not rootIter) {
        // Deleted: the undo of the deletion brings it back locked. Its encrypted text was made before the deletion
        _purge_history(nodeId);
        _forget_key(nodeId);
        _sealedChecksums.erase(nodeId);
        _pCtMainWin->get_ct_actions()->area_was_locked();
        return true;
    }

    // What the user is in the middle of ends here, while its node is still in the tree
    _pCtMainWin->get_ct_actions()->embfiles_take_changes_before_lock();
    if (auto* pOverlay = _pCtMainWin->get_drawing_overlay()) {
        if (pOverlay->isDrawingMode() and nodeId == enclosing_area_id(_pCtMainWin->curr_tree_iter())) pOverlay->setDrawingMode(false);
    }
    if (pBridge) {
        pBridge->endWidgetEdit();
        pBridge->endTextEditSession();
    }

    const bool wasSaveNeeded = _pCtMainWin->get_file_save_needed();
    bool isChanged{false};
    if (not _reseal_from_tree(nodeId, isChanged, rError)) return false;
    _lockedNodeIds[nodeId] = _descendant_ids(rootIter);

    // Undo must not be able to resurrect the plaintext of nodes that are about
    // to leave the tree, and the root's own content is cleared too.
    _purge_history(nodeId);

    // Was the cursor inside the area, the root included? If so it has to leave
    // before the nodes are torn down: BridgeObserver::onNodeDeleted re-selects a
    // neighbour when the selected node is deleted, and doing that in the middle
    // of dropping a whole subtree re-enters and hangs. The target is picked now,
    // while the tree is whole, and it is outside the area so it cannot be one of
    // the nodes about to go.
    _drop_descendants(rootIter);

    // and the root keeps its row but not its content
    rootIter.remove_all_embedded_widgets();
    rootIter.set_node_text_buffer(_pCtMainWin->get_new_text_buffer(), rootIter.get_node_syntax_highlighting());
    // The model node of the root must be emptied as well: the drawing overlay
    // renders the canvases from the model and the storage writes them from
    // there, so leaving them in place would keep the drawings on screen and
    // save them outside the encrypted blob.
    {
        if (pBridge and pBridge->isActive()) {
            auto pDocModel = pBridge->getDocumentModel();
            auto pNodeModel = pDocModel->getNodeById(nodeId);
            if (pNodeModel) {
                pNodeModel->setContent(CtNodeContent{});
                pNodeModel->getDrawingCanvasesMut().clear();
                // without the notification of the model, which says that the document has changed
                rootIter.set_drawing_canvases({});
                if (auto* pOverlay = _pCtMainWin->get_drawing_overlay()) pOverlay->refresh();
            }
        }
    }

    _forget_key(nodeId);
    _pCtMainWin->get_tree_store().update_node_aux_icon(rootIter);

    // The text view keeps rendering the buffer object it was handed, so
    // replacing a node's buffer does not by itself change what is on screen:
    // without this the content stayed visible after the area had closed.
    // Re-applying whatever ends up selected is enough; moving the cursor is left
    // to BridgeObserver::onNodeDeleted, which already does it when the selected
    // node is one of the ones being dropped.
    // Another page keeps its tables, and the cell that is being edited.
    CtTreeIter currIterAfter = _pCtMainWin->curr_tree_iter();
    if (currIterAfter) {
        if (_pCtMainWin->get_text_view().get_buffer() != currIterAfter.get_node_text_buffer()) {
            _pCtMainWin->get_tree_store().text_view_apply_textbuffer(currIterAfter, &_pCtMainWin->get_text_view());
        }
        if (pBridge and currIterAfter.get_node_buffer_already_loaded()) {
            pBridge->beginTextEditSession(currIterAfter.get_node_id());
        }
    }

    _pCtMainWin->get_ct_actions()->area_was_locked();
    // an area that was only read is already in the file as it is
    if (isChanged or wasSaveNeeded) {
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro, false/*new_machine_state*/, &rootIter);
    }
    return true;
}

void CtProtectedAreas::lock_all()
{
    Glib::ustring error;
    for (const gint64 nodeId : area_ids()) {
        if (is_unlocked(nodeId) and not lock(nodeId, error)) {
            spdlog::error("!! {} node {}: {}", __FUNCTION__, nodeId, error.raw());
        }
    }
}

bool CtProtectedAreas::unlock(const gint64 nodeId, const std::string& password, Glib::ustring& rError)
{
    auto itRecord = _records.find(nodeId);
    if (_records.end() == itRecord) { rError = _("This node is not password protected."); return false; }

    CtTreeIter rootIter = _pCtMainWin->get_tree_store().get_node_from_node_id(nodeId);
    if (not rootIter) { rError = _("Invalid node."); return false; }

    std::string derivedKey = CtCrypto::derive_key(password, // empty when the number of iterations is damaged
                                                  itRecord->second.envelope.kdfSalt,
                                                  itRecord->second.envelope.kdfIterations);
    const auto itKey = _derivedKeys.find(nodeId);
    if (_derivedKeys.end() != itKey) {
        // nothing to restore, but the password still has to be the right one: changing
        // it and removing the protection rely on this check
        const bool rightPassword = not derivedKey.empty() and derivedKey == itKey->second;
        CtCrypto::wipe(derivedKey);
        if (not rightPassword) rError = _("Wrong Password");
        return rightPassword;
    }
    std::string payloadXml;
    if (not CtCrypto::unseal_with_key(itRecord->second.envelope, derivedKey, payloadXml)) {
        rError = derivedKey.empty() ? _("Failed to restore the content of the area.") : _("Wrong Password");
        CtCrypto::wipe(derivedKey);
        return false;
    }
    bool isRenumbered{false};
    const bool restored = CtProtectedAreaSerial::subtree_from_xml(_pCtMainWin, payloadXml, rootIter, &isRenumbered);
    CtCrypto::wipe(payloadXml);
    if (not restored) {
        CtCrypto::wipe(derivedKey);
        rError = _("Failed to restore the content of the area.");
        return false;
    }

    // the restored nodes exist in the GTK tree only; register them in the model.
    // CtDocumentModel::addNode does not notify, so this cannot create duplicate
    // GTK rows (unlike removeNodeWithChildren, which does notify)
    auto* pBridge = _pCtMainWin->get_command_bridge();
    if (pBridge and pBridge->isActive()) {
        for (CtTreeIter child = rootIter.first_child(); child; ++child) {
            pBridge->registerSubtreeInModel(child, nodeId);
        }
    }
    _derivedKeys[nodeId] = std::move(derivedKey);
    // without a checksum the area counts as changed
    _sealedChecksums.erase(nodeId);
    _note_max_node_id(rootIter);
    if (isRenumbered) {
        // the encrypted text has the old numbers
        _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro, false/*new_machine_state*/, &rootIter);
    }
    else {
        const std::string unlockedXml = CtProtectedAreaSerial::subtree_to_xml(_pCtMainWin, rootIter);
        if (not unlockedXml.empty()) _sealedChecksums[nodeId] = _checksum(unlockedXml);
    }
    _pCtMainWin->get_tree_store().update_node_aux_icon(rootIter);
    // the text view still has the empty page of the locked area
    CtTreeIter currIter = _pCtMainWin->curr_tree_iter();
    if (currIter and currIter.get_node_id() == nodeId) {
        _pCtMainWin->get_tree_store().text_view_apply_textbuffer(currIter, &_pCtMainWin->get_text_view());
    }
    // now that its nodes are in the tree, every entry an earlier version wrote on them
    // can be recognised
    if (auto* pPanel = _pCtMainWin->get_timeline_panel()) pPanel->hide_protected_content();
    if (auto* pStorage = _pCtMainWin->get_ct_storage()) pStorage->hide_protected_content_in_timeline_file();
    timer_restart();
    return true;
}

bool CtProtectedAreas::unprotect(const gint64 nodeId, const std::string& password, Glib::ustring& rError)
{
    if (not is_protected_root(nodeId)) { rError = _("This node is not password protected."); return false; }
    // the password is required even when already unlocked, so that walking away
    // from an unlocked screen is not enough to strip the protection
    if (not unlock(nodeId, password, rError)) return false;

    CtTreeIter rootIter = _pCtMainWin->get_tree_store().get_node_from_node_id(nodeId);
    if (not rootIter) { rError = _("Invalid node."); return false; }

    auto itKey = _derivedKeys.find(nodeId);
    if (_derivedKeys.end() != itKey) {
        CtCrypto::wipe(itKey->second);
        _derivedKeys.erase(itKey);
    }
    _records.erase(nodeId);
    _newAreas.areaIds.erase(nodeId);
    // the blob must be deleted from the document as well, otherwise reopening
    // reads it back and the area returns from the dead
    _areaIdsToRemove.insert(nodeId);
    _pCtMainWin->get_tree_store().update_node_aux_icon(rootIter);

    // the root's own content moves back out of the blob and into its row
    rootIter.pending_edit_db_node_prop();
    rootIter.pending_edit_db_node_buff();

    // the descendants get rows of their own again
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    for (const gint64 descendantId : _descendant_ids(rootIter)) {
        CtTreeIter descendantIter = ctTreeStore.get_node_from_node_id(descendantId);
        if (descendantIter) descendantIter.pending_new_db_node();
    }
    _pCtMainWin->update_window_save_needed(CtSaveNeededUpdType::npro, false/*new_machine_state*/, &rootIter);
    return true;
}

std::vector<CtProtectedAreaRecord> CtProtectedAreas::records_for_save(const CtTreeIter* pTopIter/*= nullptr*/)
{
    std::vector<CtProtectedAreaRecord> records;
    records.reserve(_records.size());
    CtTreeStore& ctTreeStore = _pCtMainWin->get_tree_store();
    for (auto& recordPair : _records) {
        // deleted: its record stays here only for the undo
        CtTreeIter iter = ctTreeStore.get_node_from_node_id(recordPair.first);
        if (not iter) continue;
        if (pTopIter) {
            while (iter and iter.get_node_id() != pTopIter->get_node_id()) iter = iter.parent();
            if (not iter) continue;
        }
        // an unlocked area is re-sealed from what is currently in the tree; a
        // locked one already holds the bytes that must be written
        bool isChanged{false};
        Glib::ustring error;
        if (is_unlocked(recordPair.first) and not _reseal_from_tree(recordPair.first, isChanged, error)) {
            throw std::runtime_error(error.raw());
        }
        records.push_back(recordPair.second);
    }
    return records;
}

void CtProtectedAreas::timer_stop()
{
    _lockTimerConnection.disconnect();

}

void CtProtectedAreas::timer_restart()
{
    timer_stop();
    note_activity();
    if (_records.empty()) return; // nothing to relock in this document
    if (0 == _lock_time()) {
        spdlog::debug("protected areas: inactivity relock disabled");
        return;
    }
    _start_timer(_lock_time());
}

void CtProtectedAreas::_start_timer(const gint64 milliseconds)
{
    _lockTimerConnection.disconnect();
    _lockTimerConnection = Glib::signal_timeout().connect([this]() {
        _lock_when_idle();
        return false;
    }, static_cast<unsigned>(std::min<gint64>(milliseconds, G_MAXINT)));
}

gint64 CtProtectedAreas::_lock_time() const
{
    return std::max<gint64>(0, _pCtMainWin->get_ct_config()->protectedAreaLockMinutes) * msPerMinute;
}

void CtProtectedAreas::_lock_when_idle()
{
    if (_derivedKeys.empty()) return; // the next unlock starts it again
    // Someone is there when a window is closed or a drag ends, also when the window belongs to the system
    const bool isBusy = _pCtMainWin->is_user_busy();
    if (isBusy) note_activity();
    const gint64 left = _lock_time() - (g_get_monotonic_time() - _lastActivity) / 1000;
    if (left > 0) {
        _start_timer(isBusy ? std::min<gint64>(left, 1000) : left);
        return;
    }
    spdlog::debug("protected areas: relocking after {} idle min", _pCtMainWin->get_ct_config()->protectedAreaLockMinutes);
    lock_all();
    if (not _derivedKeys.empty()) timer_restart(); // one could not be encrypted
}

CtProtectedAreas::NewAreas CtProtectedAreas::get_new_saved_areas() const
{
    NewAreas ret;
    for (const gint64 areaId : _newAreas.areaIds) {
        if (is_protected_root(areaId)) ret.areaIds.insert(areaId);
    }
    if (ret.areaIds.empty()) return ret;
    for (const auto& [nodeId, creation] : _newAreas.nodes) {
        // one that has left its area is in the document without encryption
        const CtTreeIter treeIter = _pCtMainWin->get_tree_store().get_node_from_node_id(nodeId);
        if (not treeIter or 0 != enclosing_area_id(treeIter)) ret.nodes[nodeId] = creation;
    }
    return ret;
}

bool CtProtectedAreas::are_new_areas_in(const std::vector<CtProtectedAreaRecord>& records) const
{
    for (const gint64 areaId : get_new_saved_areas().areaIds) {
        const auto it = std::find_if(records.begin(), records.end(), [areaId](const CtProtectedAreaRecord& record) { return areaId == record.nodeId; });
        if (records.end() == it) return false;
        const CtCrypto::CtEncryptedEnvelope &inFile = it->envelope, &here = _records.at(areaId).envelope;
        if (inFile.version != here.version or inFile.kdfIterations != here.kdfIterations or inFile.kdfSalt != here.kdfSalt or inFile.iv != here.iv or
            inFile.mac != here.mac or inFile.payload != here.payload) return false;
        const auto itKey = _derivedKeys.find(areaId);
        if (_derivedKeys.end() == itKey) continue; // locked: only the comparison is possible
        std::string payloadXml;
        const bool isReadable = CtCrypto::unseal_with_key(inFile, itKey->second, payloadXml) and not payloadXml.empty();
        CtCrypto::wipe(payloadXml);
        if (not isReadable) return false;
    }
    return true;
}

bool CtProtectedAreas::change_password(const gint64 nodeId, const std::string& newPassword, Glib::ustring& rError)
{
    if (not is_protected_root(nodeId)) { rError = _("This node is not password protected."); return false; }
    if (not is_unlocked(nodeId)) { rError = _("The area is not unlocked."); return false; }
    if (newPassword.empty()) { rError = _("The Password Fields Must be Filled."); return false; }

    CtTreeIter rootIter = _pCtMainWin->get_tree_store().get_node_from_node_id(nodeId);
    if (not rootIter) { rError = _("Invalid node."); return false; }

    const std::string payloadXml = CtProtectedAreaSerial::subtree_to_xml(_pCtMainWin, rootIter);
    if (payloadXml.empty()) { rError = _("Failed to read the content of the area."); return false; }

    // a brand new salt, so the old derived key cannot open the new blob
    CtCrypto::CtEncryptedEnvelope envelope;
    if (not CtCrypto::seal(payloadXml, newPassword, envelope)) {
        rError = _("Failed to encrypt the content of the area.");
        return false;
    }
    std::string derivedKey = CtCrypto::derive_key(newPassword, envelope.kdfSalt, envelope.kdfIterations);
    if (derivedKey.empty()) { rError = _("Failed to derive the encryption key."); return false; }

    auto itKey = _derivedKeys.find(nodeId);
    if (_derivedKeys.end() != itKey) CtCrypto::wipe(itKey->second);
    _derivedKeys[nodeId] = std::move(derivedKey);
    _sealedChecksums[nodeId] = _checksum(payloadXml);
    _records[nodeId].envelope = std::move(envelope);
    _records[nodeId].tsLastSave = std::time(nullptr);
    return true;
}

