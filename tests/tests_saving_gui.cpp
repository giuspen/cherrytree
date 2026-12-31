/*
 * tests_saving_gui.cpp
 *
 * Tests of saves, imports and restores that fail: no text of the user is lost.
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

#include "ct_app.h"
#include "ct_actions.h"
#include "ct_command_bridge.h"
#include "ct_image.h"
#include "ct_misc_utils.h"
#include "ct_protected_area.h"
#include "ct_storage_control.h"
#include "ct_timeline_panel.h"
#include "ct_timeline_storage.h"
#include "tests_common.h"

#include <sqlite3.h>
#include <cerrno>
#include <fstream>
#include <functional>
#include <future>
#ifndef _WIN32
#include <csignal>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <unistd.h>
#endif // !_WIN32

// Saves that fail, and what they must not lose

namespace {

// The rows of a query, in another connection
std::string query(const fs::path& filepath, const char* sql)
{
    sqlite3* pDb{nullptr};
    EXPECT_EQ(SQLITE_OK, sqlite3_open_v2(filepath.c_str(), &pDb, SQLITE_OPEN_READWRITE, nullptr)) << filepath.string();
    std::string rows;
    auto f_add = [](void* pRows, int num, char** values, char**) {
        for (int i = 0; i < num; ++i) *static_cast<std::string*>(pRows) += std::string{values[i] ? values[i] : "NULL"} + "|";
        return 0;
    };
    EXPECT_EQ(SQLITE_OK, sqlite3_exec(pDb, sql, f_add, &rows, nullptr)) << sqlite3_errmsg(pDb);
    sqlite3_close(pDb);
    return rows;
}

std::string file_content(const fs::path& filepath)
{
    std::ifstream file{filepath.string(), std::ios::binary};
    return std::string{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
}

void write_file(const fs::path& filepath, const char* content)
{
    std::ofstream{filepath.string(), std::ios::binary | std::ios::trunc} << content;
}

// Another program that uses a database
class DbLock
{
public:
    DbLock(const fs::path& filepath, const char* begin)
    {
        EXPECT_EQ(SQLITE_OK, sqlite3_open(filepath.c_str(), &_pDb));
        EXPECT_EQ(SQLITE_OK, sqlite3_exec(_pDb, begin, nullptr, nullptr, nullptr)) << sqlite3_errmsg(_pDb);
    }
    ~DbLock()
    {
        (void)sqlite3_exec(_pDb, "ROLLBACK", nullptr, nullptr, nullptr);
        sqlite3_close(_pDb);
    }

private:
    sqlite3* _pDb{nullptr};
};

const char ALL_ROWS[]{"SELECT node_id, name, txt, level FROM node ORDER BY node_id"};

#if !defined(_WIN32) && !defined(__APPLE__)
#define CAN_REPLACE_PWRITE // macOS stops a program that writes in a file of its sqlite with another function
off_t diskFullAt{0};       // sqlite cannot write after this place of a file
off_t diskSpace{0};        // what sqlite can still write
std::string folderToClose; // it cannot be changed any more once sqlite writes far in a file

ssize_t pwrite_disk_full(int fd, const void* pData, size_t size, off_t offset)
{
    if (diskFullAt > 0 and offset + static_cast<off_t>(size) > diskFullAt) {
        errno = ENOSPC;
        return -1;
    }
    return ::pwrite(fd, pData, size, offset);
}

ssize_t pwrite_disk_space(int fd, const void* pData, size_t size, off_t offset)
{
    if (static_cast<off_t>(size) > diskSpace) {
        errno = ENOSPC;
        return -1;
    }
    diskSpace -= static_cast<off_t>(size);
    return ::pwrite(fd, pData, size, offset);
}

ssize_t pwrite_close_folder(int fd, const void* pData, size_t size, off_t offset)
{
    if (offset < 100000) return ::pwrite(fd, pData, size, offset);
    ::chmod(folderToClose.c_str(), 0500);
    errno = EIO;
    return -1;
}

void set_pwrite(sqlite3_syscall_ptr pFunction)
{
    sqlite3_vfs* const pVfs = sqlite3_vfs_find(nullptr);
    for (const char* const name : {"pwrite", "pwrite64"}) (void)pVfs->xSetSystemCall(pVfs, name, pFunction);
}
#endif // !_WIN32 && !__APPLE__

#ifndef _WIN32

// No file can grow over a size, as if the disk was full, for all the functions that write
class FileSizeLimit
{
public:
    explicit FileSizeLimit(const rlim_t size)
    {
        // the log may be in a file that is larger
        std::cout << std::flush;
        fflush(stdout);
        const int nullFd = ::open("/dev/null", O_WRONLY);
        for (const int fd : {STDOUT_FILENO, STDERR_FILENO}) {
            _oldFds.push_back(::dup(fd));
            ::dup2(nullFd, fd);
        }
        ::close(nullFd);
        _oldHandler = signal(SIGXFSZ, SIG_IGN);
        EXPECT_EQ(0, getrlimit(RLIMIT_FSIZE, &_oldLimit));
        struct rlimit limit{_oldLimit};
        limit.rlim_cur = size;
        EXPECT_EQ(0, setrlimit(RLIMIT_FSIZE, &limit));
    }
    ~FileSizeLimit()
    {
        EXPECT_EQ(0, setrlimit(RLIMIT_FSIZE, &_oldLimit));
        signal(SIGXFSZ, _oldHandler);
        std::cout << std::flush;
        fflush(stdout);
        ::dup2(_oldFds.at(0), STDOUT_FILENO);
        ::dup2(_oldFds.at(1), STDERR_FILENO);
        for (const int fd : _oldFds) ::close(fd);
    }

private:
    std::vector<int> _oldFds;
    void (*_oldHandler)(int);
    struct rlimit _oldLimit;
};
#endif // !_WIN32

} // namespace

class SavingTest : public ::testing::Test
{
protected:
    class App : public CtApp
    {
    public:
        App(SavingTest& rTest, std::function<void()> steps)
         : CtApp{"_test_saving", Gio::APPLICATION_NON_UNIQUE}
         , _rTest{rTest}
         , _steps{std::move(steps)}
        { _no_gui = true; }
    private:
        void on_activate() override
        {
            _on_startup();
            auto quitGuard = scope_guard([this](void*) { quit(); });
            _rTest.f_newWindow = [this]() {
                CtMainWin* const pNewWin = _create_window(false/*no_gui*/);
                pNewWin->show_all();
                return pNewWin;
            };
            // the dialogs are answered, and their texts are kept
            sigc::connection answers = Glib::signal_timeout().connect([this]() { _rTest.answer_dialogs(); return true; }, 20);
            _rTest.prepare();
            if (not ::testing::Test::HasFatalFailure()) _steps();
            answers.disconnect();
            _rTest.close_window(_rTest.pWin);
        }
        SavingTest& _rTest;
        std::function<void()> _steps;
    };

    void run(std::function<void()> steps)
    {
        App app{*this, std::move(steps)};
        app.run(0, nullptr);
    }
    void prepare()
    {
        pWin = f_newWindow();
#ifdef HAVE_NCNN
        pWin->set_ocr_model_dir("none"); // the text of the images would change the document
#endif // HAVE_NCNN
        pConfig = pWin->get_ct_config();
        pConfig->timelineEnabled = isTimelineOn;
        pConfig->timelineMaxUseDays = 0;
        pConfig->backupCopy = true;
        pConfig->customBackupDirOn = false; // another test uses it, and the settings are kept
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, "", ""));
        pWin->get_timeline_panel()->clear();
        folder = pWin->get_ct_tmp()->getHiddenDirPath("UT_SAVING");
        path = folder / "saved.ctbx";
        file_save_as(path);
        save_typed("d", "first ");
        pump();
        dialogs.clear();
        set_up_more();
    }
    virtual void set_up_more() {}
    void answer_dialogs()
    {
        for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
            auto pDialog = dynamic_cast<Gtk::Dialog*>(pWindow);
            if (not pDialog or not pDialog->get_visible()) continue;
            if (auto pMessage = dynamic_cast<Gtk::MessageDialog*>(pDialog)) {
                if (auto pLabel = dynamic_cast<Gtk::Label*>(pMessage->get_message_area()->get_children().front())) {
                    dialogs += pLabel->get_text().raw() + "\n";
                }
                pDialog->response(pMessage->get_widget_for_response(Gtk::RESPONSE_YES) ? (sayYes ? Gtk::RESPONSE_YES : Gtk::RESPONSE_NO) : Gtk::RESPONSE_CLOSE);
            }
            else pDialog->response(Gtk::RESPONSE_ACCEPT); // the parent of an import
        }
    }
    void close_window(CtMainWin* pWindow)
    {
        pump(); // a new window has work waiting for the main loop
        pWindow->force_exit() = true;
        pWindow->get_application()->remove_window(*pWindow); // it is deleted
    }
    void pump() { while (gtk_events_pending()) gtk_main_iteration_do(false); }
    void reopen(const fs::path filepath) { ASSERT_TRUE(pWin->file_open(filepath, "", "", "", true/*is_reload: the changes are lost*/)); }
    CtTreeIter node(const char* name)
    {
        CtTreeIter iter = pWin->get_tree_store().get_node_from_node_name(name);
        const gint64 masterId = iter.get_node_shared_master_id(); // the page "e" is there twice
        return masterId > 0 ? pWin->get_tree_store().get_node_from_node_id(masterId) : iter;
    }
    void type(const char* name, const std::string& text)
    {
        pWin->get_tree_view().set_cursor_safe(node(name));
        pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), text);
        pWin->get_command_bridge()->endTextEditSession();
    }
    void save_typed(const char* name, const std::string& text)
    {
        type(name, text);
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
    }
    void file_save_as(const fs::path& filepath, const std::string& password = "")
    {
        pWin->file_save_as(filepath.string(), filepath.extension().empty() ? CtDocType::MultiFile : fs::get_doc_type_from_file_ext(filepath), password);
        ASSERT_EQ(filepath.string(), pWin->get_ct_storage()->get_file_path().string()) << dialogs;
    }
    bool save(Glib::ustring& error, const bool need_vacuum = false)
    {
        error.clear();
        return pWin->get_ct_storage()->save(need_vacuum, error);
    }
    bool save_as(const fs::path& filepath, Glib::ustring& error, const CtExporting exporting = CtExporting::NONESAVEAS)
    {
        error.clear();
        std::unique_ptr<CtStorageControl> pStorage{CtStorageControl::save_as(pWin, filepath, CtDocType::SQLite, "", error, exporting)};
        return static_cast<bool>(pStorage);
    }
    bool opens(const fs::path& filepath, const std::string& password = "")
    {
        CtMainWin* const pOther = f_newWindow();
        const bool ret = pOther->file_open(filepath, "", "", password);
        close_window(pOther);
        return ret;
    }
    void protect(const char* name) { ASSERT_TRUE(pWin->get_protected_areas().protect(node(name), "swordfish", error)) << error.raw(); }
    // the backups of the saves are made in another thread
    void wait_backups()
    {
        auto pJob = std::make_shared<CtBackupEncryptData>();
        pJob->pDone = std::make_shared<std::promise<void>>();
        std::future<void> done = pJob->pDone->get_future();
        pWin->get_ct_storage()->backupEncryptDEQueue.push_back(pJob);
        done.wait();
        pump();
    }
    std::vector<std::string> files()
    {
        std::vector<std::string> ret;
        for (const fs::path& entry : fs::get_dir_entries(folder)) ret.push_back(entry.filename().string());
        std::sort(ret.begin(), ret.end());
        return ret;
    }
    fs::path timeline_path() { return CtTimelineStorage::get_timeline_file_path(path, CtDocType::SQLite); }
    std::string timeline_in_file() { return query(timeline_path(), "SELECT action_description FROM timeline"); }
    std::string timeline_in_panel()
    {
        std::string ret;
        for (const CtTimelineEntry& entry : pWin->get_timeline_panel()->get_all_entries()) ret += entry.actionDescription + "|";
        return ret;
    }

    bool isTimelineOn{false};
    bool sayYes{true};
    std::string dialogs;
    std::function<CtMainWin*()> f_newWindow;
    CtMainWin* pWin{nullptr};
    CtConfig* pConfig{nullptr};
    fs::path folder, path;
    Glib::ustring error;
};

// ── protections that were removed, in the document that they were in ───────

class RemovedProtectionTest : public SavingTest
{
protected:
    void set_up_more() override
    {
        rootId = node("b").get_node_id();
        numInside = node("b")->children().size();
        ASSERT_GT(numInside, 0u);
        other = folder / "other.ctbx";
        protect("b");
        ASSERT_TRUE(pWin->file_save(false));
        wait_backups();
        ASSERT_TRUE(fs::copy_file(path, other));
        ASSERT_TRUE(pWin->get_protected_areas().unprotect(rootId, "swordfish", error)) << error.raw();
    }
    void expect_area_after_a_save()
    {
        save_typed("d", "more ");
        reopen(pWin->get_ct_storage()->get_file_path());
        EXPECT_TRUE(pWin->get_protected_areas().unlock(rootId, "swordfish", error)) << error.raw();
        EXPECT_EQ(numInside, node("b")->children().size());
        EXPECT_FALSE(node("b").get_node_text_buffer()->get_text().empty());
    }
    fs::path other;
    gint64 rootId{0};
    size_t numInside{0u};
};

TEST_F(RemovedProtectionTest, TheSameDocumentWithoutTheChanges)
{
    run([this]() {
        reopen(path);
        expect_area_after_a_save();
    });
}

TEST_F(RemovedProtectionTest, AnotherDocument)
{
    run([this]() {
        reopen(other);
        expect_area_after_a_save();
    });
}

TEST_F(RemovedProtectionTest, ExportBeforeTheSave)
{
    run([this]() {
        ASSERT_TRUE(save_as(folder / "export.ctbx", error, CtExporting::ALL_TREE)) << error.raw();
        EXPECT_EQ("1|", query(path, "SELECT count(*) FROM protected_area"));
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("0|", query(path, "SELECT count(*) FROM protected_area")) << "the encrypted copy is still in the document";
    });
}

// ── a file that cannot be written to the end. The parameter: with backups ──

class FailedSaveTest : public SavingTest, public ::testing::WithParamInterface<bool>
{
protected:
    void set_up_more() override
    {
        wait_backups();
        pConfig->backupCopy = GetParam();
    }
};
INSTANTIATE_TEST_SUITE_P(Backups, FailedSaveTest, ::testing::Bool());

TEST_P(FailedSaveTest, NothingIsWritten)
{
    run([this]() {
        protect("b");
        type("d", "later ");
        type("e", "later ");
        // the row of the page is deleted before the new one is refused
        node("e").pending_edit_db_node_prop();
        const std::string trigger = "CREATE TRIGGER refuse BEFORE INSERT ON node WHEN NEW.node_id=" + std::to_string(node("e").get_node_id()) +
                                    " BEGIN SELECT RAISE(ABORT, 'refused'); END";
        (void)query(path, trigger.c_str());
        const std::string before = query(path, ALL_ROWS);
        EXPECT_FALSE(save(error));
        EXPECT_NE(std::string::npos, error.raw().find("refused")) << error.raw();
        EXPECT_TRUE(before == query(path, ALL_ROWS)) << "the file was changed by a save that failed";
        EXPECT_TRUE(opens(path));

        (void)query(path, "DROP TRIGGER IF EXISTS refuse");
        EXPECT_TRUE(save(error)) << error.raw();
        EXPECT_NE(before, query(path, ALL_ROWS));
        EXPECT_EQ("1|", query(path, "SELECT count(*) FROM protected_area"));
        EXPECT_TRUE(opens(path));
    });
}

#ifndef _WIN32
#ifdef CAN_REPLACE_PWRITE
TEST_P(FailedSaveTest, DiskFull)
{
    run([this]() {
        auto on_scope_exit = scope_guard([](void*) { diskFullAt = 0; set_pwrite(nullptr); });
        set_pwrite(reinterpret_cast<sqlite3_syscall_ptr>(pwrite_disk_full));
        const fs::path copy = folder / "copy.ctbx";
        ASSERT_TRUE(fs::copy_file(path, copy));
        type("d", "later ");
        type("e", std::string(3000000, 'z')); // more than sqlite keeps in memory
        node("e").pending_edit_db_node_prop();
        const std::string before = query(path, ALL_ROWS);
        diskFullAt = static_cast<off_t>(fs::file_size(path)) + 200000;
        Glib::ustring errorSaveAs;
        EXPECT_FALSE(save(error));
        EXPECT_FALSE(save_as(copy, errorSaveAs));
        diskFullAt = 0;
        for (const Glib::ustring& text : {error, errorSaveAs}) EXPECT_NE(std::string::npos, text.raw().find("full")) << text.raw();
        for (const fs::path& filepath : {path, copy}) {
            SCOPED_TRACE(filepath.string());
            EXPECT_FALSE(fs::exists(filepath.string() + "-journal"));
            EXPECT_TRUE(before == query(filepath, ALL_ROWS)) << "the file was changed by a save that failed";
            EXPECT_EQ("ok|", query(filepath, "PRAGMA quick_check"));
            EXPECT_TRUE(opens(filepath));
        }
        EXPECT_TRUE(save(error)) << error.raw();
        EXPECT_EQ("ok|", query(path, "PRAGMA quick_check"));
        EXPECT_NE(std::string::npos, query(path, ALL_ROWS).find("later "));
        EXPECT_TRUE(opens(path));
    });
}
#endif // CAN_REPLACE_PWRITE

// The formats that are written again from the start
TEST_P(FailedSaveTest, DiskFullInTheOtherFormats)
{
    run([this]() {
        for (const char* const name : {"saved.ctdx", "saved.ctxx", "saved.ctzx"}) {
            SCOPED_TRACE(name);
            const fs::path document = folder / name;
            const std::string password = fs::get_doc_encrypt_from_file_ext(document) == CtDocEncrypt::True ? "pass" : "";
            pConfig->backupCopy = false;
            file_save_as(document, password);
            pConfig->backupCopy = GetParam();
            wait_backups();
            const std::string before = file_content(document);
            const std::vector<std::string> filesBefore = files();
            type("d", "later ");
            {
                FileSizeLimit limit{6000};
                EXPECT_FALSE(save(error));
            }
            EXPECT_NE("", error.raw());
            wait_backups();
            EXPECT_TRUE(before == file_content(document)) << "the file was changed by a save that failed";
            EXPECT_EQ(filesBefore, files());
            EXPECT_TRUE(save(error)) << error.raw();
            wait_backups();
            EXPECT_FALSE(before == file_content(document));
            EXPECT_TRUE(opens(document, password));
        }
    });
}

// Only the archive cannot be written
TEST_P(FailedSaveTest, DiskFullForTheArchive)
{
    run([this]() {
        const fs::path document = folder / "saved.ctxx";
        file_save_as(document, "pass");
        wait_backups();
        const std::string before = file_content(document);
        const std::vector<std::string> filesBefore = files();
        auto pJob = std::make_shared<CtBackupEncryptData>();
        pJob->needEncrypt = true;
        pJob->backupType = GetParam() ? CtBackupType::SingleFile : CtBackupType::None;
        pJob->file_path = document.string();
        pJob->password = "pass";
        pJob->p_mod_time = nullptr;
        pJob->extracted_copy = (folder / "extracted.ctbx").string();
        pJob->main_backup = (folder / "main_backup.ctxx").string();
        ASSERT_TRUE(fs::copy_file(path, pJob->extracted_copy));
        if (GetParam()) { ASSERT_TRUE(fs::move_file(document, pJob->main_backup)); }
        {
            FileSizeLimit limit{before.size() / 2};
            pWin->get_ct_storage()->backupEncryptDEQueue.push_back(pJob);
            wait_backups();
        }
        EXPECT_NE(std::string::npos, dialogs.find("Failed to encrypt the file")) << dialogs;
        EXPECT_TRUE(before == file_content(document)) << "the old document is lost";
        EXPECT_EQ(filesBefore, files());
        EXPECT_TRUE(opens(document, "pass"));
    });
}

TEST_P(FailedSaveTest, DiskFullInAFolder)
{
    run([this]() {
        const fs::path document = folder / "saved_folder";
        file_save_as(document);
        wait_backups();
        const fs::path nodeDir = document / std::to_string(node("d").get_node_id());
        const fs::path nodeXml = nodeDir / "node.xml";
        ASSERT_TRUE(fs::is_regular_file(nodeXml));
        const std::string before = file_content(nodeXml);
        auto f_files = [&nodeDir]() {
            std::vector<std::string> ret;
            for (const fs::path& entry : fs::get_dir_entries(nodeDir)) if (fs::is_regular_file(entry)) ret.push_back(entry.filename().string());
            std::sort(ret.begin(), ret.end());
            return ret;
        };
        const std::vector<std::string> filesBefore = f_files();
        for (const rlim_t size : {100, 400, 2000}) {
            SCOPED_TRACE(size);
            type("d", "later ");
            if (2000 == size) { // the page can be written, and a file in it not
                auto pFile = new CtImageEmbFile{pWin, "file.bin", std::string(3000, 'z'), std::time(nullptr), 0, "",
                                                CtImageEmbFile::get_next_unique_id(), fs::path{}};
                pFile->insertInTextBuffer(pWin->curr_buffer());
                pWin->get_tree_store().addAnchoredWidgets(node("d"), {pFile}, &pWin->get_text_view().mm());
            }
            {
                FileSizeLimit limit{size};
                EXPECT_FALSE(save(error));
            }
            EXPECT_NE("", error.raw());
            EXPECT_TRUE(before == file_content(nodeXml)) << "the page was changed by a save that failed";
            EXPECT_EQ(filesBefore, f_files());
        }
        EXPECT_TRUE(save(error)) << error.raw();
        wait_backups();
        EXPECT_NE(std::string::npos, file_content(nodeXml).find("later "));
        EXPECT_TRUE(opens(document));
    });
}

#ifdef CAN_REPLACE_PWRITE
// ── a vacuum that fails, after the document was written ────────────────────

TEST_P(FailedSaveTest, VacuumWithTheDiskFull)
{
    run([this]() {
        save_typed("e", std::string(3000000, 'z'));
        type("d", "later ");
        {
            auto on_scope_exit = scope_guard([](void*) { set_pwrite(nullptr); });
            diskSpace = 1000000; // enough for the changes, and not for the whole document
            set_pwrite(reinterpret_cast<sqlite3_syscall_ptr>(pwrite_disk_space));
            EXPECT_TRUE(pWin->file_save(true/*need_vacuum*/));
        }
        EXPECT_NE(std::string::npos, dialogs.find("was saved")) << dialogs;
        EXPECT_NE(std::string::npos, dialogs.find("full")) << dialogs;
        EXPECT_FALSE(pWin->get_file_save_needed());
        EXPECT_NE(std::string::npos, query(path, ALL_ROWS).find("later ")) << "the old document was put back";
        EXPECT_FALSE(fs::exists(path.string() + "-journal"));
        EXPECT_EQ("ok|", query(path, "PRAGMA quick_check"));
        EXPECT_TRUE(opens(path));

        type("d", "last ");
        dialogs.clear();
        EXPECT_TRUE(pWin->file_save(true/*need_vacuum*/));
        EXPECT_EQ("", dialogs);
        EXPECT_NE(std::string::npos, query(path, ALL_ROWS).find("last "));
    });
}

// ── a document that cannot be put back in its place. The parameter: with Save As

class NotRestoredTest : public SavingTest, public ::testing::WithParamInterface<bool> {};
INSTANTIATE_TEST_SUITE_P(SaveAs, NotRestoredTest, ::testing::Bool());

TEST_P(NotRestoredTest, TheErrorSaysWhereItIs)
{
    if (0 == ::geteuid()) GTEST_SKIP() << "root can write in every folder";
    run([this]() {
        fs::path document = path;
        wait_backups();
        if (GetParam()) {
            document = folder / "other.ctbx";
            ASSERT_TRUE(fs::copy_file(path, document));
        }
        const std::string before = query(document, ALL_ROWS);
        type("d", "later ");
        type("e", std::string(3000000, 'z')); // more than sqlite keeps in memory
        {
            folderToClose = folder.string();
            auto on_scope_exit = scope_guard([](void*) { set_pwrite(nullptr); ::chmod(folderToClose.c_str(), 0700); });
            set_pwrite(reinterpret_cast<sqlite3_syscall_ptr>(pwrite_close_folder));
            EXPECT_FALSE(GetParam() ? save_as(document, error) : save(error));
        }
        const std::string start = (folder / document.filename().string()).string();
        const size_t pos = error.raw().rfind(start);
        ASSERT_NE(std::string::npos, pos) << error.raw();
        const fs::path copy = error.raw().substr(pos);
        EXPECT_NE(document.string(), copy.string());
        ASSERT_TRUE(fs::is_regular_file(copy)) << error.raw();
        EXPECT_TRUE(before == query(copy, ALL_ROWS));
        EXPECT_TRUE(opens(copy));
    });
}

#endif // CAN_REPLACE_PWRITE

// ── a file that is not there any more ──────────────────────────────────────

TEST_P(FailedSaveTest, FileIsMissing) // not in Windows, where a file that is open cannot be moved
{
    run([this]() {
        const fs::path moved = folder / "moved.ctbx", rescued = folder / "rescued.ctbx";
        reopen(path); // the pages are read when they are needed
        ASSERT_TRUE(fs::move_file(path, moved));
        for (const bool need_vacuum : {true, false}) { // the first one without changes
            EXPECT_FALSE(save(error, need_vacuum));
            EXPECT_NE(std::string::npos, error.raw().find("file is missing")) << error.raw();
            EXPECT_FALSE(fs::exists(path)) << "a new file was made";
            ASSERT_TRUE(node("d").get_node_text_buffer()) << "the page cannot be read any more";
            type("d", "later ");
        }
        // back in its place
        ASSERT_TRUE(fs::move_file(moved, path));
        EXPECT_TRUE(pWin->file_save(false)) << dialogs;
        EXPECT_NE(std::string::npos, query(path, ALL_ROWS).find("later "));

        // or lost, and saved in another file
        wait_backups();
        reopen(path);
        const std::string before = query(path, "SELECT count(*) FROM node");
        fs::remove(path);
        type("d", "rescued ");
        EXPECT_FALSE(save(error));
#ifndef __APPLE__
        EXPECT_TRUE(save_as(rescued, error)) << error.raw();
        EXPECT_EQ(before, query(rescued, "SELECT count(*) FROM node"));
        EXPECT_NE(std::string::npos, query(rescued, ALL_ROWS).find("rescued "));
#else // __APPLE__: its sqlite does not read a file that was deleted
        EXPECT_FALSE(save_as(rescued, error));
        EXPECT_NE("", error.raw());
        EXPECT_FALSE(fs::exists(rescued));
#endif // __APPLE__
        EXPECT_FALSE(fs::exists(path));
    });
}

// ── names as long as the file system accepts ───────────────────────────────

TEST_F(SavingTest, LongName)
{
    run([this]() {
        const fs::path target = folder / (std::string(235, 'n') + ".ctbx");
        write_file(target, "another document");
        protect("b");
        ASSERT_TRUE(pWin->file_save(false)); // the pages of the area have no rows in the file
        wait_backups();
        CtTreeIter inside = node("b").first_child();
        const Glib::RefPtr<Gtk::TextBuffer> rBuffer = inside.get_node_text_buffer();
        const auto& columns = pWin->get_tree_store().get_columns();
        Gtk::TreeModel::iterator{inside}->set_value(columns.rColTextBuffer, Glib::RefPtr<Gtk::TextBuffer>{}); // a page that cannot be read
        const std::vector<std::string> filesBefore = files();
        EXPECT_FALSE(save_as(target, error));
        EXPECT_TRUE(fs::exists(target)) << "the file that was there is lost";
        EXPECT_EQ("another document", file_content(target));
        EXPECT_EQ(filesBefore, files());

        Gtk::TreeModel::iterator{inside}->set_value(columns.rColTextBuffer, rBuffer);
        file_save_as(target);
        type("d", "later ");
        EXPECT_TRUE(save(error)) << error.raw();
        wait_backups();
        EXPECT_NE(std::string::npos, query(target, ALL_ROWS).find("later "));
        const fs::path archive = folder / (std::string(235, 'n') + ".ctxx");
        file_save_as(archive, "pass");
        type("d", "later ");
        EXPECT_TRUE(save(error)) << error.raw();
        wait_backups();
        EXPECT_EQ("", dialogs);
        EXPECT_TRUE(opens(archive, "pass"));
    });
}
#endif // !_WIN32

// ── a damaged document, opened from its backup ─────────────────────────────

class DamagedDocumentTest : public SavingTest
{
protected:
    void damage(const fs::path& filepath, const char* name)
    {
        if (filepath != path) { ASSERT_TRUE(fs::copy_file(path, filepath)); }
        (void)query(filepath, ("DELETE FROM node WHERE node_id=" + std::to_string(node(name).get_node_id())).c_str());
    }
    // The files of the folder with this content
    std::vector<std::string> files_with(const std::string& content)
    {
        std::vector<std::string> ret;
        for (const fs::path& entry : fs::get_dir_entries(folder)) {
            if (content == file_content(entry)) ret.push_back(entry.filename().string());
        }
        return ret;
    }
};
// The parameters: the length of the name, whether the backup is good
class DamagedDocumentNamesTest : public DamagedDocumentTest, public ::testing::WithParamInterface<std::tuple<int, bool>> {};
#ifndef _WIN32
INSTANTIATE_TEST_SUITE_P(NamesAndBackups, DamagedDocumentNamesTest, ::testing::Combine(::testing::Values(30, 240), ::testing::Bool()));
#else // _WIN32: a long name does not fit in a path
INSTANTIATE_TEST_SUITE_P(NamesAndBackups, DamagedDocumentNamesTest, ::testing::Combine(::testing::Values(30), ::testing::Bool()));
#endif // _WIN32

TEST_P(DamagedDocumentNamesTest, DamagedFileIsKept)
{
    run([this]() {
        const int nameLength = std::get<0>(GetParam());
        const bool isBackupGood = std::get<1>(GetParam());
        const fs::path document = folder / (std::string(nameLength - 5, 'n') + ".ctbx");
        std::string backup;
        CtStorageControl::get_first_backup_file_or_dir(backup, document.string(), pConfig);
        if (isBackupGood) { ASSERT_TRUE(fs::copy_file(path, backup)); }
        else damage(backup, "d");
        damage(document, "e");
        const std::string damagedContent = file_content(document);

        EXPECT_EQ(isBackupGood, opens(document)) << dialogs;
        const std::vector<std::string> damaged = files_with(damagedContent);
        ASSERT_EQ(1u, damaged.size()) << "the damaged file is lost";
        EXPECT_TRUE(fs::is_regular_file(document));
        // beside the document that came from the backup, or back in its place
        EXPECT_EQ(isBackupGood, damagedContent != file_content(document));
        if (isBackupGood) { EXPECT_NE(std::string::npos, query(document, ALL_ROWS).find("first ")); }
    });
}

#ifndef _WIN32
TEST_F(DamagedDocumentTest, FolderThatCannotBeWritten)
{
    if (0 == ::geteuid()) GTEST_SKIP() << "root can write in every folder";
    run([this]() {
        damage(path, "e");
        const std::string damagedContent = file_content(path);
        const std::vector<std::string> filesBefore = files();
        ::chmod(folder.c_str(), 0500);
        EXPECT_FALSE(opens(path));
        ::chmod(folder.c_str(), 0700);
        EXPECT_NE(std::string::npos, dialogs.find("You Have No Write Access to " + folder.string())) << dialogs;
        EXPECT_EQ(std::vector<std::string>{path.filename().string()}, files_with(damagedContent));
        EXPECT_EQ(filesBefore, files());
    });
}
#endif // !_WIN32

// ── a timeline file that another program uses ──────────────────────────────

class LockedTimelineTest : public SavingTest
{
protected:
    LockedTimelineTest() { isTimelineOn = true; }
    void set_up_more() override
    {
        save_typed("b", "ocelot");
        ASSERT_NE(std::string::npos, timeline_in_file().find("ocelot"));
    }
};

TEST_F(LockedTimelineTest, WrittenWithTheNextSave)
{
    run([this]() {
        const std::string before = timeline_in_file();
        {
            DbLock lock{timeline_path(), "BEGIN IMMEDIATE"};
            save_typed("d", "heron");
            EXPECT_EQ(before, timeline_in_file());
        }
        ASSERT_TRUE(pWin->file_save(true/*need_vacuum*/)); // without a new entry
        EXPECT_NE(std::string::npos, timeline_in_file().find("heron"));
    });
}

TEST_F(LockedTimelineTest, ProtectedTextDoesNotStay)
{
    run([this]() {
        protect("b");
        {
            DbLock lock{timeline_path(), "BEGIN IMMEDIATE"};
            ASSERT_TRUE(pWin->file_save(false));
            EXPECT_NE(std::string::npos, timeline_in_file().find("ocelot"));
        }
        ASSERT_TRUE(pWin->file_save(true));
        EXPECT_EQ(std::string::npos, timeline_in_file().find("ocelot"));
    });
}

TEST_F(LockedTimelineTest, ProtectedTextDoesNotStayWithTheTimelineOff)
{
    run([this]() {
        pConfig->timelineEnabled = false;
        reopen(path);
        protect("b");
        {
            DbLock lock{timeline_path(), "BEGIN IMMEDIATE"};
            ASSERT_TRUE(pWin->file_save(false));
            EXPECT_NE(std::string::npos, timeline_in_file().find("ocelot"));
        }
        ASSERT_TRUE(pWin->file_save(true));
        EXPECT_EQ(std::string::npos, timeline_in_file().find("ocelot"));
    });
}

TEST_F(LockedTimelineTest, ProtectedTextIsNotShown)
{
    run([this]() {
        protect("b");
        ASSERT_TRUE(pWin->file_save(false));
        // as an older version wrote it
        const std::string old = "INSERT INTO timeline(node_id, timestamp, action_description, action_type) VALUES(" +
                                std::to_string(node("b").get_node_id()) + ", 1000, 'ocelot', 'INS')";
        (void)query(timeline_path(), old.c_str());
        {
            DbLock lock{timeline_path(), "BEGIN IMMEDIATE"};
            reopen(path);
            EXPECT_NE(std::string::npos, timeline_in_file().find("ocelot"));
            EXPECT_EQ(std::string::npos, timeline_in_panel().find("ocelot"));
            EXPECT_NE(std::string::npos, timeline_in_panel().find("first"));
        }
        ASSERT_TRUE(pWin->file_save(true));
        EXPECT_EQ(std::string::npos, timeline_in_file().find("ocelot"));
    });
}

TEST_F(LockedTimelineTest, HistoryIsKeptWhenItCannotBeRead)
{
    run([this]() {
        {
            DbLock lock{timeline_path(), "BEGIN EXCLUSIVE"};
            reopen(path);
            EXPECT_EQ(std::string::npos, timeline_in_panel().find("ocelot"));
            save_typed("d", "heron");
        }
        EXPECT_NE(std::string::npos, timeline_in_file().find("ocelot"));
        save_typed("e", "stork");
        for (const std::string& entries : {timeline_in_file(), timeline_in_panel()}) {
            for (const char* const text : {"stork", "heron", "ocelot", "first"}) {
                EXPECT_NE(std::string::npos, entries.find(text)) << text << " in " << entries;
            }
        }
    });
}

// ── a save of an encrypted document that is damaged before it is in its archive ──

TEST_F(SavingTest, DamagedCopyDoesNotReplaceTheArchive)
{
    run([this]() {
        const fs::path document = folder / "saved.ctxx";
        file_save_as(document, "pass");
        wait_backups();
        const std::string before = file_content(document);
        const std::vector<std::string> filesBefore = files();
        auto pJob = std::make_shared<CtBackupEncryptData>();
        pJob->needEncrypt = true;
        pJob->backupType = CtBackupType::SingleFile;
        pJob->file_path = document.string();
        pJob->password = "pass";
        pJob->p_mod_time = nullptr;
        pJob->extracted_copy = (pWin->get_ct_tmp()->getHiddenDirPath("UT_SAVING_COPY") / "extracted.ctbx").string();
        pJob->main_backup = (folder / "main_backup.ctxx").string();
        ASSERT_TRUE(fs::copy_file(path, pJob->extracted_copy));
        (void)query(pJob->extracted_copy, "DELETE FROM node WHERE node_id=5");
        ASSERT_TRUE(fs::move_file(document, pJob->main_backup));
        pWin->get_ct_storage()->backupEncryptDEQueue.push_back(pJob);
        wait_backups();
        EXPECT_NE(std::string::npos, dialogs.find("Failed integrity check")) << dialogs;
        EXPECT_TRUE(before == file_content(document)) << "the document is not in its place";
        EXPECT_EQ(filesBefore, files());
    });
}

// ── nodes of another document ──────────────────────────────────────────────

class ImportNodesTest : public SavingTest
{
protected:
    std::vector<gint64> nodes()
    {
        std::vector<gint64> ids;
        pWin->get_tree_store().get_store()->foreach_iter([&](const Gtk::TreeModel::iterator& iter) {
            ids.push_back(pWin->get_tree_store().to_ct_tree_iter(iter).get_node_id());
            return false;
        });
        return ids;
    }
    size_t num_pending() { return pWin->get_ct_storage()->get_storage_sync_pending()->nodes_to_write_dict.size(); }
};

// Nothing is imported when the last node cannot be read
TEST_F(ImportNodesTest, DamagedDocumentAddsNothing)
{
    run([this]() {
        const fs::path sqlite = folder / "damaged.ctbx", multiFile = folder / "damaged_folder";
        const std::string last = std::to_string(node("e").get_node_id());
        ASSERT_FALSE(node("e").parent());
        file_save_as(multiFile);
        ASSERT_TRUE(fs::is_regular_file(multiFile / last / "node.xml"));
        write_file(multiFile / last / "node.xml", "damaged");
        ASSERT_TRUE(fs::copy_file(path, sqlite));
        (void)query(sqlite, ("DELETE FROM node WHERE node_id=" + last).c_str());
        reopen(path);
        const std::vector<gint64> before = nodes();
        const size_t numPending = num_pending();
        for (const fs::path& document : {sqlite, multiFile}) {
            SCOPED_TRACE(document.string());
            EXPECT_ANY_THROW(pWin->get_ct_storage()->add_nodes_from_storage(document, Gtk::TreeModel::iterator{}, fs::is_directory(document)));
            EXPECT_EQ(before, nodes());
            EXPECT_EQ(numPending, num_pending());
        }
    });
}

TEST_F(ImportNodesTest, ProtectedAreasOfAnotherDocument)
{
    run([this]() {
        const fs::path other = folder / "other.ctbx";
        protect("b");
        ASSERT_TRUE(pWin->file_save(false));
        wait_backups();
        ASSERT_TRUE(fs::copy_file(path, other));
        reopen(UT::testCtbDocPath);
        file_save_as(folder / "target.ctbx");
        const std::vector<gint64> before = nodes();
        auto f_import = [this](const fs::path& document) {
            dialogs.clear();
            pWin->get_ct_storage()->add_nodes_from_storage(document, Gtk::TreeModel::iterator{}, false);
        };
        f_import(path);
        EXPECT_NE(std::string::npos, dialogs.find("left out of the import")) << dialogs;
        EXPECT_NE(std::string::npos, dialogs.find("\u2022 b\n")) << dialogs;
        EXPECT_GT(nodes().size(), before.size());
        const std::vector<gint64> after = nodes();
        sayYes = false;
        f_import(other);
        EXPECT_NE(std::string::npos, dialogs.find("left out of the import")) << dialogs;
        EXPECT_EQ(after, nodes());
        // nothing is asked without protected areas
        f_import(pWin->get_ct_storage()->get_file_path());
        EXPECT_EQ("", dialogs);
        EXPECT_GT(nodes().size(), after.size());
    });
}
