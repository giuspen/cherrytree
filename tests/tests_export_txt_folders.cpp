/*
 * tests_export_txt_folders.cpp
 *
 * Copyright 2009-2026
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "tests_export_txt_folders.h"

#include "ct_main_win.h"
#include "ct_export2txt.h"
#include "tests_common.h"
#include <functional>

void assert_txt_export_to_subfolders(CtMainWin* pWin)
{
    auto& store = pWin->get_tree_store();
    gint64 root_id{-1};
    auto cleanup = scope_guard([&](void*) {
        std::vector<gint64> node_ids;
        std::function<void(CtTreeIter)> collect_ids;
        collect_ids = [&](CtTreeIter iter) {
            node_ids.push_back(iter.get_node_id());
            pWin->get_state_machine().delete_states(iter.get_node_id_data_holder());
            for (auto child = iter->children().begin(); child; ++child) {
                collect_ids(store.to_ct_tree_iter(child));
            }
        };
        if (CtTreeIter root = store.get_node_from_node_id(root_id)) {
            collect_ids(root);
            store.get_store()->erase(root);
        }
        store.pending_rm_db_nodes(node_ids);
        store.nodes_sequences_fix({}, true);
    });
    auto add_node = [&](gint64 parent_id, const std::string& name, const std::string& text) {
        CtNodeData data{};
        data.nodeId = store.node_id_get();
        data.name = name;
        data.syntax = CtConst::PLAIN_TEXT_ID;
        data.pTextBuffer = pWin->get_new_text_buffer(text);
        Gtk::TreeModel::iterator parent = store.get_node_from_node_id(parent_id);
        data.sequence = parent ? parent->children().size() + 1
                               : store.get_store()->children().size() + 1;
        return store.to_ct_tree_iter(store.append_node(&data, parent ? &parent : nullptr)).get_node_id();
    };

    // the layout from the feature request, plus duplicated, reserved and empty names
    root_id = add_node(-1, "Software", "");
    const gint64 ansible = add_node(root_id, "Ansible", " \n");
    const gint64 playbooks = add_node(ansible, "Playbooks", "playbooks text");
    add_node(playbooks, "add_new_user.ansible", "- hosts: all");
    const gint64 settings = add_node(playbooks, "set_system_settings.ansible", "settings text");
    const gint64 files = add_node(settings, "files", "");
    add_node(files, "enable_system_tweaks.conf", "vm.swappiness=10");
    add_node(files, "hugepages.systemd", "[Unit]");
    add_node(playbooks, "dup", "first dup");
    add_node(playbooks, "Dup", "second dup");
    add_node(playbooks, "CON", "reserved");
    add_node(playbooks, "empty leaf", "");

    GError* temp_error{nullptr};
    gchar* temp_dir_raw = g_dir_make_tmp("cherrytree-txt-folders-XXXXXX", &temp_error);
    ASSERT_NE(nullptr, temp_dir_raw) << (temp_error ? temp_error->message : "");
    const fs::path temp_dir{temp_dir_raw};
    g_free(temp_dir_raw);
    if (temp_error) g_error_free(temp_error);
    auto remove_temp_dir = scope_guard([&](void*) { fs::remove_all(temp_dir); });

    auto export_to = [&](const std::string& folder_name, const CtExportOptions& export_options) {
        const fs::path export_dir = temp_dir / folder_name;
        g_mkdir_with_parents(export_dir.c_str(), 0777);
        CtExport2Txt{pWin}.nodes_all_export_to_txt(false/*all_tree*/, export_dir, "", export_options,
                                                   {store.get_node_from_node_id(root_id)});
        return export_dir;
    };
    auto file_contains = [](const fs::path& filepath, const std::string& text) {
        return fs::is_regular_file(filepath) and
               Glib::file_get_contents(filepath.string()).find(text) != std::string::npos;
    };

    CtExportOptions export_options{};
    export_options.include_node_name = false;
    export_options.subfolders = true;
    export_options.exclude_node_id = true;
    {
        const fs::path dir = export_to("subfolders", export_options);
        const fs::path playbooks_dir = dir / "Software" / "Ansible" / "Playbooks";
        // empty nodes with subnodes are only folders
        EXPECT_FALSE(fs::exists(dir / "Software.txt"));
        EXPECT_FALSE(fs::exists(dir / "Software" / "Ansible.txt"));
        EXPECT_FALSE(fs::exists(playbooks_dir / "set_system_settings.ansible" / "files.txt"));
        EXPECT_TRUE(fs::is_directory(playbooks_dir / "set_system_settings.ansible" / "files"));
        // nodes with content and subnodes get both the file and the folder
        EXPECT_TRUE(file_contains(dir / "Software" / "Ansible" / "Playbooks.txt", "playbooks text"));
        EXPECT_TRUE(file_contains(playbooks_dir / "set_system_settings.ansible.txt", "settings text"));
        EXPECT_TRUE(file_contains(playbooks_dir / "add_new_user.ansible.txt", "- hosts: all"));
        EXPECT_TRUE(file_contains(playbooks_dir / "set_system_settings.ansible" / "files" / "enable_system_tweaks.conf.txt", "vm.swappiness=10"));
        EXPECT_TRUE(file_contains(playbooks_dir / "set_system_settings.ansible" / "files" / "hugepages.systemd.txt", "[Unit]"));
        EXPECT_TRUE(file_contains(playbooks_dir / "dup.txt", "first dup"));
        EXPECT_TRUE(file_contains(playbooks_dir / "Dup (1).txt", "second dup"));
        EXPECT_TRUE(file_contains(playbooks_dir / "_CON.txt", "reserved"));
        // empty nodes without subnodes are not dropped
        EXPECT_TRUE(fs::is_regular_file(playbooks_dir / "empty_leaf.txt"));
    }
    export_options.include_empty_parents = true;
    {
        const fs::path dir = export_to("subfolders_empty_parents", export_options);
        EXPECT_TRUE(fs::is_regular_file(dir / "Software.txt"));
        EXPECT_TRUE(fs::is_regular_file(dir / "Software" / "Ansible.txt"));
        EXPECT_TRUE(fs::is_regular_file(dir / "Software" / "Ansible" / "Playbooks" / "set_system_settings.ansible" / "files.txt"));
    }
    export_options.include_empty_parents = false;
    export_options.exclude_node_id = false;
    {
        const fs::path dir = export_to("subfolders_node_id", export_options);
        const std::string software = fmt::format("Software_{}", root_id);
        const std::string ansible_folder = fmt::format("Ansible_{}", ansible);
        EXPECT_FALSE(fs::exists(dir / (software + ".txt")));
        EXPECT_TRUE(file_contains(dir / software / ansible_folder / fmt::format("Playbooks_{}.txt", playbooks), "playbooks text"));
    }
    export_options.subfolders = false;
    export_options.exclude_node_id = true;
    {
        const fs::path dir = export_to("flat_no_node_id", export_options);
        EXPECT_TRUE(file_contains(dir / "Software--Ansible--Playbooks.txt", "playbooks text"));
        EXPECT_TRUE(file_contains(dir / "Software--Ansible--Playbooks--dup.txt", "first dup"));
        EXPECT_TRUE(file_contains(dir / "Software--Ansible--Playbooks--Dup (1).txt", "second dup"));
        // without subfolders every node is exported, as before
        EXPECT_TRUE(fs::is_regular_file(dir / "Software.txt"));
    }
    // multi-node "Selected Nodes Only" (include_subnodes = false) preserves the selected
    // hierarchy when subfolders is enabled
    export_options.subfolders = true;
    export_options.exclude_node_id = true;
    {
        const fs::path dir = temp_dir / "selected_only_no_subnodes";
        g_mkdir_with_parents(dir.c_str(), 0777);
        CtExport2Txt{pWin}.nodes_all_export_to_txt(
            false/*all_tree*/, dir, "", export_options,
            {store.get_node_from_node_id(playbooks), store.get_node_from_node_id(settings)},
            false/*include_subnodes*/);
        EXPECT_TRUE(file_contains(dir / "Playbooks.txt", "playbooks text"));
        EXPECT_TRUE(file_contains(dir / "Playbooks" / "set_system_settings.ansible.txt", "settings text"));
        EXPECT_FALSE(fs::exists(dir / "set_system_settings.ansible.txt"));
        EXPECT_FALSE(fs::exists(dir / "Software--Ansible--Playbooks.txt"));
    }
    export_options.exclude_node_id = false;
    {
        const fs::path dir = temp_dir / "selected_only_no_subnodes_with_id";
        g_mkdir_with_parents(dir.c_str(), 0777);
        CtExport2Txt{pWin}.nodes_all_export_to_txt(
            false/*all_tree*/, dir, "", export_options,
            {store.get_node_from_node_id(playbooks), store.get_node_from_node_id(settings)},
            false/*include_subnodes*/);
        const std::string playbooks_stem = fmt::format("Playbooks_{}", playbooks);
        const std::string settings_stem = fmt::format("set_system_settings.ansible_{}", settings);
        EXPECT_TRUE(file_contains(dir / (playbooks_stem + ".txt"), "playbooks text"));
        EXPECT_TRUE(file_contains(dir / playbooks_stem / (settings_stem + ".txt"), "settings text"));
        EXPECT_FALSE(fs::exists(dir / (settings_stem + ".txt")));
        EXPECT_FALSE(fs::exists(dir / fmt::format("Software--Ansible--Playbooks_{}.txt", playbooks)));
    }
}
