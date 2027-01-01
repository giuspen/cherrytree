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
#include "ct_drawing_commands.h"
#include "ct_export2html.h"
#include "ct_image.h"
#include "ct_imports.h"
#include "ct_misc_utils.h"
#include "ct_node_commands.h"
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
            else {
                otherDialogs += 1;
                pDialog->response(otherAnswer); // the parent of an import
            }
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
        pWin->get_command_bridge()->recordPage(); // as a key does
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
    int  otherAnswer{Gtk::RESPONSE_ACCEPT}, otherDialogs{0};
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
        pWin->get_ct_storage()->note_file(); // here it is no other program
        const std::string before = query(path, ALL_ROWS);
        EXPECT_FALSE(save(error));
        EXPECT_NE(std::string::npos, error.raw().find("refused")) << error.raw();
        EXPECT_TRUE(before == query(path, ALL_ROWS)) << "the file was changed by a save that failed";
        EXPECT_TRUE(opens(path));

        (void)query(path, "DROP TRIGGER IF EXISTS refuse");
        pWin->get_ct_storage()->note_file();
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
        if (GetParam()) { // the document that is replaced never leaves its place
            EXPECT_TRUE(before == query(document, ALL_ROWS));
            EXPECT_TRUE(opens(document));
            return;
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

// As another program does it, which has no extracted copy of the document yet
TEST_F(SavingTest, DocumentWithAPasswordAfterARestart)
{
    run([this]() {
        for (const char* name : {"secret.ctxx", "secret.ctzx", "secret.ctx", "secret.ctz"}) {
            SCOPED_TRACE(name);
            reopen(path);
            const fs::path document = folder / name, copy = folder / (std::string{"copy_"} + name);
            file_save_as(document, "pass");
            save_typed("d", "one ");
            wait_backups();
            ASSERT_TRUE(fs::copy_file(document, copy));
            CtMainWin* const pOther = f_newWindow();
            EXPECT_TRUE(pOther->file_open(copy, "", "", "pass"));
            EXPECT_EQ(0u, pOther->get_tree_store().get_node_from_node_name("d").get_node_text_buffer()->get_text().raw().find("one "));
            // the other window changes it, and this one reads it again
#ifndef _WIN32 // there nobody can write a file that is open: both windows have the same extracted copy
            EXPECT_TRUE(pWin->file_open(copy, "", "", "pass"));
#endif
            pOther->get_tree_view().set_cursor_safe(pOther->get_tree_store().get_node_from_node_name("d"));
            pOther->curr_buffer()->insert(pOther->curr_buffer()->begin(), "two ");
            EXPECT_TRUE(pOther->file_save(false));
            pOther->get_ct_storage()->wait_backups_done();
            close_window(pOther);
            EXPECT_TRUE(pWin->file_open(copy, "", "", "pass", true/*is_reload*/));
            EXPECT_EQ(0u, node("d").get_node_text_buffer()->get_text().raw().find("two one "));
        }
    });
}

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

// ── every change is marked for the save, and only the changes ──────────────

class MarkedChangesTest : public SavingTest
{
protected:
    CtActions* actions() { return pWin->get_ct_actions(); }
    CtCommandBridge* bridge() { return pWin->get_command_bridge(); }
    bool is_marked() { return pWin->get_file_save_needed() and 0u == pWin->get_title().find("*"); }
    void show(const CtTreeIter& treeIter)
    {
        ASSERT_TRUE(treeIter);
        pWin->get_tree_view().set_cursor_safe(treeIter);
        pump();
    }
    // As the user: a save does nothing when nothing is marked
    void save_if_marked() { if (is_marked()) { EXPECT_TRUE(pWin->file_save(false)); } }
    void delete_node(const CtTreeIter& treeIter) { bridge()->pushNodeCommand(actions()->node_delete_build_command(treeIter)); }
    gint64 add(const char* parent, const char* name, const char* text = "")
    {
        const gint64 nodeId = pWin->get_tree_store().to_ct_tree_iter(actions()->node_child_exist_or_create(node(parent), name)).get_node_id();
        if (*text) type(name, text);
        return nodeId;
    }
    static std::string children_of(CtMainWin* pWindow, const char* parent)
    {
        std::string ret;
        for (CtTreeIter child = pWindow->get_tree_store().get_node_from_node_name(parent).first_child(); child; ++child) ret += child.get_node_name().raw() + " ";
        return ret;
    }
    CtMainWin* open_other(const fs::path& filepath)
    {
        CtMainWin* const pOther = f_newWindow();
        EXPECT_TRUE(pOther->file_open(filepath, "", ""));
        return pOther;
    }
    // From the file, in another window
    std::string children_in_file(const char* parent)
    {
        CtMainWin* const pOther = open_other(path);
        const std::string ret = children_of(pOther, parent);
        close_window(pOther);
        return ret;
    }
    std::string text_in_file(const char* name)
    {
        CtMainWin* const pOther = open_other(path);
        const CtTreeIter saved = pOther->get_tree_store().get_node_from_node_name(name);
        const std::string ret = saved ? saved.get_node_text_buffer()->get_text().raw() : "no node";
        close_window(pOther);
        return ret;
    }
    // A node with the subnodes A, B, C, D and E
    void add_letters()
    {
        add("d", "letters", "x");
        for (const char* name : {"A", "B", "C", "D", "E"}) add("letters", name, "x");
        ASSERT_TRUE(pWin->file_save(false));
        ASSERT_EQ("A B C D E ", children_in_file("letters"));
    }
};

// The steps of the lists of Undo and Redo
TEST_F(MarkedChangesTest, UndoAndRedoWithTheList)
{
    run([this]() {
        for (const char* text : {"second", "third"}) {
            bridge()->beginTextEditSession(node("d").get_node_id()); // the node is read only, and a key does not do it
            type("d", text);
            ASSERT_TRUE(pWin->file_save(false)); // what is typed next is another step
        }
        ASSERT_FALSE(is_marked());
        bridge()->undo(2);
        EXPECT_TRUE(is_marked());
        save_if_marked();
        EXPECT_EQ(0u, text_in_file("d").find("first "));
        bridge()->redo(1);
        EXPECT_TRUE(is_marked());
        pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), "new");
        save_if_marked();
        EXPECT_EQ(0u, text_in_file("d").find("newsecondfirst ")) << text_in_file("d");
    });
}

// Pages that were made or changed while another one was shown. The parameter says how
class TypedAfterASaveTest : public MarkedChangesTest, public ::testing::WithParamInterface<const char*> {};

TEST_P(TypedAfterASaveTest, IsSaved)
{
    run([this]() {
        const std::string how = GetParam();
        add("d", "parent", "above ");
        add("parent", "page", "below ");
        show(node("d"));
        ASSERT_TRUE(pWin->file_save(false));
        const char* name = "page";
        if ("undone deletion" == how) {
            delete_node(node("parent"));
            bridge()->undo(1);
            show(node("d"));
        }
        else if ("duplicate" == how) {
            show(node("parent"));
            actions()->node_subnodes_duplicate();
            CtTreeIter copy = pWin->curr_tree_iter().first_child();
            ASSERT_TRUE(copy);
            CtNodeProps props = nodePropsFromIter(copy);
            props.name = "copied";
            bridge()->pushNodeCommand(std::make_unique<EditNodePropertiesCommand>(bridge()->getDocumentModel().get(), copy.get_node_id(), nodePropsFromIter(copy), props));
            name = "copied";
        }
        else if ("import" == how) {
            write_file(folder / "imported.txt", "imported");
            CtPlainTextImport importer{pConfig};
            const auto pNode = importer.import_file(folder / "imported.txt");
            ASSERT_TRUE(pNode);
            pNode->node_name = "imported";
            actions()->_create_imported_nodes(pNode.get());
            name = "imported";
        }
        else {
            const CtTreeIter page = node("page");
            CtNodeContent after = buildContentFromBuffer(page.get_node_text_buffer(), page.get_anchored_widgets());
            after.insertText(0, "replaced ", {});
            bridge()->getDocumentModel()->setNodeContent(page.get_node_id(), after, true/*notify*/);
        }
        pump();
        ASSERT_TRUE(node(name));
        ASSERT_NE(node(name).get_node_id(), pWin->curr_tree_iter().get_node_id());
        EXPECT_TRUE(is_marked());
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));

        show(node(name));
        EXPECT_FALSE(pWin->get_file_save_needed()) << "only shown";
        pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), "typed ");
        EXPECT_TRUE(is_marked());
        if (pWin->get_file_save_needed()) { EXPECT_TRUE(pWin->file_save(false)); }
        EXPECT_EQ(0u, text_in_file(name).find("typed ")) << text_in_file(name);
    });
}

INSTANTIATE_TEST_SUITE_P(Saving, TypedAfterASaveTest, ::testing::Values("undone deletion", "duplicate", "import", "replace"));

TEST_F(MarkedChangesTest, DeletionUndoAndRedo)
{
    run([this]() {
        add("d", "parent");
        add("parent", "page", "below ");
        show(node("d"));
        ASSERT_TRUE(pWin->file_save(false));
        ASSERT_FALSE(is_marked());
        delete_node(node("parent"));
        EXPECT_TRUE(is_marked());
        save_if_marked();
        EXPECT_EQ("no node", text_in_file("page"));
        bridge()->undo(1);
        EXPECT_TRUE(is_marked());
        save_if_marked();
        EXPECT_EQ("below ", text_in_file("page"));
        bridge()->redo(1);
        EXPECT_TRUE(is_marked());
        save_if_marked();
        EXPECT_EQ("no node", text_in_file("page"));
    });
}

// The next node can get the number of the deleted one
TEST_F(MarkedChangesTest, BookmarkOfADeletedNode)
{
    run([this]() {
        const gint64 nodeId = add("d", "page", "text");
        ASSERT_TRUE(pWin->get_tree_store().bookmarks_add(nodeId));
        pWin->update_window_save_needed(CtSaveNeededUpdType::book);
        ASSERT_TRUE(pWin->file_save(false));
        const auto f_in_file = [&]() { return query(path, ("SELECT count(*) FROM bookmark WHERE node_id = " + std::to_string(nodeId)).c_str()); };
        ASSERT_EQ("1|", f_in_file());
        delete_node(node("page"));
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("0|", f_in_file());
        bridge()->undo(1);
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("1|", f_in_file());
    });
}

// The first page of the branch is empty
TEST_F(MarkedChangesTest, DuplicatedBranch)
{
    run([this]() {
        add("d", "parent");
        add("parent", "page", "below ");
        show(node("parent"));
        ASSERT_TRUE(pWin->file_save(false));
        ASSERT_FALSE(is_marked());
        const std::string numPages = query(path, "SELECT count(*) FROM node");
        actions()->node_subnodes_duplicate();
        EXPECT_TRUE(is_marked());
        save_if_marked();
        EXPECT_NE(numPages, query(path, "SELECT count(*) FROM node"));
        bridge()->undo(1);
        EXPECT_TRUE(is_marked());
        save_if_marked();
        EXPECT_EQ(numPages, query(path, "SELECT count(*) FROM node"));
    });
}

// ── the order of the nodes in the file ─────────────────────────────────────

TEST_F(MarkedChangesTest, NodeAddedAfterDeletions)
{
    run([this]() {
        add_letters();
        for (const char* name : {"B", "C"}) delete_node(node(name));
        save_typed("d", "typed ");
        reopen(path);
        add("letters", "F", "x");
        ASSERT_EQ("A D E F ", children_of(pWin, "letters"));
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("A D E F ", children_in_file("letters"));
    });
}

TEST_F(MarkedChangesTest, NodeMovedAfterDeletions)
{
    run([this]() {
        add_letters();
        add("letters", "G", "x");
        for (const char* name : {"B", "C"}) delete_node(node(name));
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));
        reopen(path);
        show(node("G"));
        actions()->node_up();
        ASSERT_EQ("A D G E ", children_of(pWin, "letters"));
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("A D G E ", children_in_file("letters"));
    });
}

TEST_F(MarkedChangesTest, NewNodeUndoneAndRedone)
{
    run([this]() {
        add_letters();
        add("letters", "F");
        bridge()->undo(1);
        ASSERT_EQ("A B C D E ", children_of(pWin, "letters"));
        bridge()->redo(1);
        ASSERT_EQ("A B C D E F ", children_of(pWin, "letters"));
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("A B C D E F ", children_in_file("letters"));
    });
}

TEST_F(MarkedChangesTest, BranchUndoneAndRedone)
{
    run([this]() {
        add_letters();
        show(node("letters"));
        actions()->node_subnodes_duplicate();
        bridge()->undo(1);
        bridge()->redo(1);
        gint64 copyId{0};
        for (CtTreeIter child = node("d").first_child(); child; ++child) copyId = child.get_node_id();
        ASSERT_NE(node("letters").get_node_id(), copyId);
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("1|2|3|4|5|", query(path, ("SELECT c.sequence FROM children c JOIN node n ON n.node_id = c.node_id WHERE c.father_id = " +
                                             std::to_string(copyId) + " ORDER BY n.name").c_str()));
    });
}

TEST_F(MarkedChangesTest, DeletedNodeIsBackBetweenTheOthers)
{
    run([this]() {
        add_letters();
        delete_node(node("B"));
        add("letters", "F");
        bridge()->undo(2);
        ASSERT_EQ("A B C D E ", children_of(pWin, "letters"));
        pWin->update_window_save_needed(CtSaveNeededUpdType::None);
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("1|2|3|4|5|", query(path, ("SELECT sequence FROM children WHERE father_id = " + std::to_string(node("letters").get_node_id()) + " ORDER BY node_id").c_str()));
    });
}

// ── a page that cannot be read is not an empty page ────────────────────────

class UnreadablePageTest : public MarkedChangesTest
{
protected:
    void set_up_more() override
    {
        add("d", "parent", "above ");
        pageId = add("parent", "page", "below ");
        show(node("d"));
        ASSERT_TRUE(pWin->file_save(false));
        reopen(path);
        show(node("d"));
        ASSERT_FALSE(node("page").get_node_buffer_already_loaded());
        set_readable(false);
    }
    // Without its row, as with a file that has gone away
    void set_readable(const bool readable)
    {
        const std::string hidden = std::to_string(pageId + 1000), shown = std::to_string(pageId);
        (void)query(path, ("UPDATE node SET node_id = " + (readable ? shown : hidden) + " WHERE node_id = " + (readable ? hidden : shown)).c_str());
        pWin->get_ct_storage()->note_file(); // here it is no other program
    }
    gint64 pageId{0};
};

TEST_F(UnreadablePageTest, IsNotDeleted)
{
    run([this]() {
        delete_node(node("parent"));
        EXPECT_TRUE(node("page"));
        set_readable(true);
        if (not node("page")) bridge()->undo(1);
        type("d", "typed ");
        EXPECT_TRUE(pWin->file_save(false));
        EXPECT_EQ("below ", text_in_file("page"));
    });
}

TEST_F(UnreadablePageTest, IsNotCopied)
{
    run([this]() {
        const std::string before = children_of(pWin, "d");
        show(node("parent"));
        actions()->node_subnodes_duplicate();
        EXPECT_EQ(before, children_of(pWin, "d")) << "a copy without the text";
        EXPECT_EQ(0, actions()->node_duplicate_cli(pageId, nullptr));
        EXPECT_EQ("page ", children_of(pWin, "parent")) << "a copy without the text";
        set_readable(true);
        EXPECT_NE(0, actions()->node_duplicate_cli(pageId, nullptr));
    });
}

// ─── Imports and HTML exports: nothing is left out or changed without a message ───

class ImportTest : public MarkedChangesTest
{
protected:
    fs::path write(const char* name, const std::string& content)
    {
        const fs::path filepath = folder / "import" / name;
        EXPECT_EQ(0, g_mkdir_with_parents(filepath.parent_path().c_str(), 0700));
        std::ofstream{filepath.c_str(), std::ios::binary | std::ios::trunc} << content;
        return filepath;
    }
    std::string picture(const char* name)
    {
        auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 4, 3);
        pixbuf->fill(0xff0000ff);
        const std::string filepath = write(name, "").string();
        pixbuf->save(filepath, "png");
        return filepath;
    }
    static CtNodeContent content_of(const CtImportedNode& node)
    {
        const std::string xml = node.xml_content->write_to_string();
        const size_t begin = xml.find("<slot>") + 6u, end = xml.rfind("</slot>");
        return std::string::npos == end ? CtNodeContent{} : CtNodeContent::fromXml(xml.substr(begin, end - begin), nullptr);
    }
    std::string page_of(CtImporterInterface& importer, const char* name, const std::string& content)
    {
        return UT::in_short(content_of(*importer.import_file(write(name, content))));
    }
    CtNodeContent shown(const char* name)
    {
        const CtTreeIter iter = node(name);
        return buildContentFromBuffer(iter.get_node_text_buffer(), iter.get_anchored_widgets());
    }
};

TEST_F(ImportTest, MarkdownObjects)
{
    run([this]() {
        const std::string png = picture("images/the plan.png");
        CtMDImport importer{pConfig};
        // in the order of the file
        EXPECT_EQ("1. Run this:\n[[make]]\n2. Then the button[img] is green.\n",
                  page_of(importer, "page.md", "1. Run this:\n```\nmake\n```\n2. Then ![the button](<" + png + ">) is green.\n"));
        EXPECT_EQ("[img][img]*end*", page_of(importer, "page.md", "![](<" + png + ">)![](<" + png + ">)**end**"));
        EXPECT_TRUE(importer.left_out_pictures.empty());
        // the pictures beside the file
        EXPECT_EQ("plan[img] [img] gone\n", page_of(importer, "sub/notes.md", "![plan](../images/the%20plan.png) ![](<../images/the plan.png>) ![gone](../gone.png)\n"));
        EXPECT_EQ((std::vector<Glib::ustring>{"notes.md: ../gone.png"}), importer.left_out_pictures);
        // a picture with a link
        const std::string linked = "[![build](<" + png + ">)](https://ci.example.com)";
        const CtNodeContent content = content_of(*importer.import_file(write("page.md", linked + " end")));
        EXPECT_EQ("build{webs https://ci.example.com}[img] end", UT::in_short(content));
        EXPECT_EQ("webs https://ci.example.com", content.getElements().at(1).widget.getLink());
        // the cells of a table, as the page shows them
        const auto pNode = importer.import_file(write("cells.md", "| Shop | **b** |\n|---|---|\n| [open](https://shop.example.com) now | ü`c` 😀![p](<" + png + ">) ~~e~~ |\n|  | " + linked + " |\n"));
        const std::string expected{"[[Shop|*b*//open{webs https://shop.example.com} now|ü`c` 😀p[img] e//|build{webs https://ci.example.com}[img]]]\n"};
        EXPECT_EQ(expected, UT::in_short(content_of(*pNode)));
        actions()->_create_imported_nodes(pNode.get());
        EXPECT_EQ(expected, UT::in_short(shown("cells")));
        ASSERT_TRUE(pWin->file_save(false));
        reopen(path);
        EXPECT_EQ(expected, UT::in_short(shown("cells")));
        // a plain table stays a plain one
        EXPECT_EQ("[[x|y//1|2]]\nd\n", page_of(importer, "page.md", "| x | y |\n|---|---|\n| 1 | 2 |\nd\n"));
        EXPECT_TRUE(content_of(*importer.import_file(folder / "import" / "page.md")).getElements().front().widget.richTableData.empty());
    });
}

TEST_F(ImportTest, HtmlPicturesOfASavedPage)
{
    run([this]() {
        picture("My trip_files/a.jpg");
        picture("secret.png");
        CtHtmlImport importer{pConfig};
        EXPECT_EQ("[img][img]", page_of(importer, "My trip.html", "<html><body><img src=\"My%20trip_files/a.jpg\"><img src=\"My trip_files/a.jpg\">"
                                                                  "<img src=\"My%20trip_files/gone.jpg\"></body></html>"));
        EXPECT_EQ((std::vector<Glib::ustring>{"My trip.html: My%20trip_files/gone.jpg"}), importer.left_out_pictures);
        // also in this form nothing outside of the folder
        EXPECT_EQ("a", page_of(importer, "sub/page.html", "<html><body>a<img src=\"%2e%2e/secret.png\"><img src=\"%2Fetc/x.png\"></body></html>"));
    });
}

TEST_F(ImportTest, EncodingOfThePage)
{
    run([this]() {
        CtHtmlImport html{pConfig};
        CtMDImport markdown{pConfig};
        const auto f_page = [&](const std::string& head, const std::string& text) {
            return page_of(html, "page.html", "<html><head>" + head + "</head><body><p>" + text + "</p></body></html>");
        };
        const std::string latin{"M\xFCller \x80 5 \x96 it\x92s"};
        for (const std::string head : {"<meta charset=\"iso-8859-1\">", "<META HTTP-EQUIV='Content-Type' CONTENT='text/html; charset=windows-1252'>", "<meta charset=utf-8>", ""}) {
            SCOPED_TRACE(head);
            EXPECT_EQ("Müller € 5 – it’s\n", f_page(head, latin));
            EXPECT_EQ("Müller €\n", f_page(head, "Müller €")); // most files that say another encoding are UTF-8 now
        }
        EXPECT_EQ("Müller € 5 – it’s", page_of(markdown, "page.md", latin));
        EXPECT_EQ("Привет\n", f_page("<meta charset=\"windows-1251\">", "\xCF\xF0\xE8\xE2\xE5\xF2"));
        std::string utf16{"\xFF\xFE"};
        for (const char c : std::string{"T\xFC"}) utf16 += std::string{c, '\0'};
        EXPECT_EQ("Tü", page_of(markdown, "page.md", utf16));
    });
}

#ifndef _WIN32
TEST_F(ImportTest, FilesThatCannotBeRead)
{
    run([this]() {
        for (const char* name : {"all/good.txt", "all/good.html", "all/good.md"}) write(name, "good");
        const std::vector<fs::path> locked{write("all/bad.txt", "bad"), write("all/bad.html", "bad"), write("all/bad.md", "bad")};
        write("all/folder/page.txt", "x");
        const fs::path all = folder / "import" / "all";
        for (const fs::path& file : locked) ASSERT_EQ(0, g_chmod(file.c_str(), 0));
        ASSERT_EQ(0, g_chmod((all / "folder").c_str(), 0));
        auto unlock = scope_guard([&](void*) { g_chmod((all / "folder").c_str(), 0700); });
        if (0 == g_access(locked.front().c_str(), R_OK)) GTEST_SKIP() << "this user can read every file";
        CtPlainTextImport text{pConfig};
        CtHtmlImport html{pConfig};
        CtMDImport markdown{pConfig};
        for (const auto& item : std::vector<std::pair<CtImporterInterface*, const char*>>{{&text, "bad.txt"}, {&html, "bad.html"}, {&markdown, "bad.md"}}) {
            SCOPED_TRACE(item.second);
            std::unique_ptr<CtImportedNode> pNode;
            EXPECT_NO_THROW(pNode = CtImports::traverse_dir(all, item.first));
            ASSERT_TRUE(pNode);
            const std::vector<Glib::ustring>& files = item.first->left_out_files;
            for (const char* name : {"folder", item.second}) EXPECT_EQ(1, std::count(files.begin(), files.end(), Glib::ustring{(all / name).string()})) << name;
        }
        // one file alone: a message says why
        dialogs.clear();
        actions()->_import_path(&markdown, locked.back().string(), false/*is_folder*/, false/*dummy_root*/);
        EXPECT_NE(std::string::npos, dialogs.find("could not be imported")) << dialogs;
    });
}
#endif // !_WIN32

// One message at the end, with the number and the first names
TEST_F(ImportTest, MessageAboutWhatIsLeftOut)
{
    run([this]() {
        std::string markdown;
        for (int i = 1; i <= 14; ++i) markdown += "![](gone" + std::to_string(i) + ".png)\n";
        write("with/left.md", markdown + "text");
        write("without/complete.md", "text");
        for (const char* name : {"without", "with"}) {
            dialogs.clear();
            CtMDImport importer{pConfig};
            actions()->_import_path(&importer, (folder / "import" / name).string(), true/*is_folder*/, false/*dummy_root*/);
            EXPECT_EQ(std::string{"with"} == name, std::string::npos != dialogs.find("Not everything could be imported")) << dialogs;
        }
        EXPECT_TRUE(node("complete"));
        EXPECT_TRUE(node("left"));
        EXPECT_NE(std::string::npos, dialogs.find(" 14")) << dialogs;
        EXPECT_NE(std::string::npos, dialogs.find("left.md: gone10.png")) << dialogs;
        EXPECT_EQ(std::string::npos, dialogs.find("gone11.png")) << dialogs;
    });
}

// The links between the nodes of another document go to the imported nodes
TEST_F(ImportTest, LinksOfAnotherDocument)
{
    run([this]() {
        const gint64 firstId = add("d", "first", "first"), laterId = add("first", "later");
        const auto f_link = [](const char* text, const gint64 nodeId, const char* anchor = "") { return CtTextSpan{text, {{"link", "node " + std::to_string(nodeId) + anchor}}}; };
        CtNodeContent content;
        int offset{0};
        for (const CtTextSpan& span : {f_link("later", laterId), CtTextSpan{" "}, f_link("anchor", firstId, " My title"), CtTextSpan{" "}, f_link("deleted", 987654), CtTextSpan{" "},
                                       CtTextSpan{"web", {{"link", "webs http://node 1"}}}}) {
            content.insertText(offset, span.text, span.attributes);
            offset += static_cast<int>(span.length());
        }
        pWin->get_tree_view().set_cursor_safe(node("first"));
        const auto model = bridge()->getDocumentModel();
        bridge()->setPendingCursorPos(0);
        bridge()->pushNodeCommand(std::make_unique<TextEditCommand>(model, firstId, model->getNodeById(firstId)->getContent(), content, 0, 0));
        ASSERT_TRUE(pWin->file_save(false));
        const fs::path source = folder / "source.ctbx";
        ASSERT_TRUE(fs::copy_file(path, source));

        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, "", "", "", true/*is_reload*/));
        pWin->get_ct_storage()->add_nodes_from_storage(source, Gtk::TreeModel::iterator{}, false/*is_folder*/);
        const CtTreeIter first = node("first"), later = node("later");
        ASSERT_TRUE(first);
        ASSERT_TRUE(later);
        ASSERT_NE(laterId, later.get_node_id());
        EXPECT_EQ("later{node " + std::to_string(later.get_node_id()) + "} anchor{node " + std::to_string(first.get_node_id()) + " My title} deleted web{webs http://node 1}",
                  UT::in_short(shown("first")));
    });
}

TEST_F(ImportTest, HtmlExport)
{
    run([this]() {
        add("d", "page");
        const gint64 pageId = node("page").get_node_id();
        pWin->get_tree_view().set_cursor_safe(node("page"));
        const auto f_set = [&](const CtNodeContent& content) {
            const auto model = bridge()->getDocumentModel();
            bridge()->setPendingCursorPos(0);
            bridge()->pushNodeCommand(std::make_unique<TextEditCommand>(model, pageId, model->getNodeById(pageId)->getContent(), content, 0, 0));
        };
        fs::path out;
        const auto f_export = [&]() {
            CtExport2Html export2html{pWin};
            EXPECT_TRUE(export2html.prepare_html_folder(folder, "html", true/*export_overwrite*/, out));
            export2html.nodes_all_export_to_single_html(false/*all_tree*/, CtExportOptions{});
            return file_content(out / "index.html");
        };
        // attached files with the same name
        CtNodeContent content;
        int offset{0};
        for (const auto& item : std::vector<std::pair<std::string, std::string>>{{"report.pdf", "January"}, {"report.pdf", "February"}, {"Report.pdf", "March"}, {"a #3 50%20.pdf", "May"}}) {
            CtWidgetDesc desc{CtAnchWidgType::ImageEmbFile, {{"filename", item.first}, {"time", "1"}, {"justification", "left"}}};
            desc.contentData = Glib::Base64::encode(item.second);
            content.insertWidget(offset++, desc);
        }
        f_set(content);
        std::string html = f_export();
        std::vector<std::string> found;
        for (size_t at = html.find("href=\"EmbeddedFiles/"); std::string::npos != at; at = html.find("href=\"EmbeddedFiles/", at + 1)) {
            const std::string href = html.substr(at + 6, html.find('"', at + 6) - at - 6);
            EXPECT_EQ(std::string::npos, href.find('#')) << href;
            found.push_back(file_content(out / Glib::uri_unescape_string(href)));
        }
        EXPECT_EQ((std::vector<std::string>{"January", "February", "March", "May"}), found) << html;

        // the browser does not count the items of a list on its own
        const auto f_lists = [&](const char* text) {
            CtNodeContent lists;
            lists.insertText(0, text, {});
            f_set(lists);
            return f_export();
        };
        html = f_lists("15. August 2026\nnext");
        EXPECT_NE(std::string::npos, html.find("<ol><li value=\"15\">August 2026</li></ol>")) << html;
        html = f_lists("5. five\n   7. deep\n6. six\n• dot");
        EXPECT_NE(std::string::npos, html.find("<li value=\"5\">five<ol><li value=\"7\">deep</li></ol></li><li value=\"6\">six</li></ol><ul><li>dot</li></ul>")) << html;

#ifndef _WIN32
        // no half page when the disk is full, and an error
        html = f_lists(std::string(200000, 'x').c_str());
        for (const size_t missing : {size_t{5}, size_t{100000}}) {
            const FileSizeLimit limit{html.size() - missing};
            EXPECT_THROW(f_export(), std::runtime_error);
            EXPECT_FALSE(fs::exists(out / "index.html"));
        }
        EXPECT_EQ(html, f_export());
#endif // !_WIN32
    });
}

// The tick of a to-do item is a step
TEST_F(MarkedChangesTest, TickOfATodoItem)
{
    run([this]() {
        add("d", "list", "☐ one\n☐ two");
        pWin->get_tree_view().set_cursor_safe(node("list"));
        const size_t numSteps = bridge()->getUndoStackDescriptions().size();
        ASSERT_TRUE(pWin->file_save(false));
        pWin->rotate_todo_status(pWin->curr_buffer(), 6);
        EXPECT_TRUE(is_marked());
        EXPECT_EQ("☐ one\n☑ two", pWin->curr_buffer()->get_text().raw());
        EXPECT_EQ(numSteps + 1u, bridge()->getUndoStackDescriptions().size());
        pWin->rotate_todo_status(pWin->curr_buffer(), 0);
        bridge()->undo();
        EXPECT_EQ("☐ one\n☑ two", pWin->curr_buffer()->get_text().raw());
        bridge()->undo();
        EXPECT_EQ("☐ one\n☐ two", pWin->curr_buffer()->get_text().raw());
        bridge()->redo();
        save_if_marked();
        EXPECT_EQ("☐ one\n☑ two", text_in_file("list"));
    });
}

// Each computer counts its own days of use
TEST_F(MarkedChangesTest, TimelineEntriesOfAnotherComputer)
{
    run([this]() {
        pConfig->timelineMaxUseDays = 30;
        pConfig->timelineUseDay = 500;
        const gint64 now = std::time(nullptr);
        std::vector<CtTimelineEntry> entries(3);
        for (size_t i = 0; i < entries.size(); ++i) {
            entries[i].nodeId = static_cast<gint64>(i) + 1;
            entries[i].actionType = "INS";
            entries[i].useDay = 3;
        }
        entries[0].timestamp = now - 60;
        entries[1].timestamp = now - 31 * 24 * 60 * 60;
        entries[2].timestamp = now - 29 * 24 * 60 * 60;
        pWin->get_timeline_panel()->load_entries(entries);
        std::set<gint64> kept;
        for (const CtTimelineEntry& entry : pWin->get_timeline_panel()->get_all_entries()) kept.insert(entry.nodeId);
        EXPECT_EQ((std::set<gint64>{1, 3}), kept);
        pConfig->timelineMaxUseDays = 0;
    });
}

// An attached file that cannot be read
TEST_F(MarkedChangesTest, AttachAFileThatCannotBeRead)
{
    run([this]() {
        add("d", "attach", "text");
        show(node("attach"));
        const fs::path gone = folder / "gone.txt";
        write_file(gone, "text");
#ifdef _WIN32
        fs::remove(gone);
#else
        ASSERT_EQ(0, ::chmod(gone.c_str(), 0));
        if (std::ifstream{gone.string()}.good()) GTEST_SKIP() << "this user can read every file";
#endif
        const size_t numWidgets = node("attach").get_anchored_widgets().size();
        dialogs.clear();
        EXPECT_NO_THROW(actions()->embfile_insert_path(gone.string()));
        pump();
        EXPECT_NE(std::string::npos, dialogs.find("could not be imported")) << dialogs;
        EXPECT_EQ(numWidgets, node("attach").get_anchored_widgets().size());
    });
}

// Sizes that no program writes: the page opens, and a PDF has all its pages
TEST_F(MarkedChangesTest, DamagedAndVeryLargeSizes)
{
    run([this]() {
        const gint64 id = add("d", "sizes");
        const auto f_png = [](const int width, const int height) {
            auto pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, width, height);
            pixbuf->fill(0xff0000ff);
            gchar* pBuffer{nullptr};
            gsize size{0};
            pixbuf->save_to_buffer(pBuffer, size, "png");
            const std::string encoded = Glib::Base64::encode(std::string{pBuffer, size});
            g_free(pBuffer);
            return encoded;
        };
        CtNodeContent content;
        for (const char* value : {"2000000000", "99999999999999999999", "-5", "wide"}) {
            CtWidgetDesc picture{CtAnchWidgType::ImagePng, {{"display_width", value}, {"display_height", value}, {"link", ""}}};
            picture.contentData = f_png(4, 3);
            content.insertWidget(0, picture);
            CtWidgetDesc code{CtAnchWidgType::CodeBox, {{"frame_width", value}, {"frame_height", value}, {"width_in_pixels", "1"}, {"syntax_highlighting", "sh"}}};
            code.contentData = "ls";
            content.insertWidget(0, code);
        }
        CtWidgetDesc large{CtAnchWidgType::ImagePng, {{"link", ""}}};
        large.contentData = f_png(40000, 2);
        content.insertWidget(0, large);
        pWin->get_tree_view().set_cursor_safe(node("sizes"));
        const auto model = bridge()->getDocumentModel();
        bridge()->setPendingCursorPos(0);
        bridge()->pushNodeCommand(std::make_unique<TextEditCommand>(model, id, CtNodeContent{}, content, 0, 0));
        pump();
        EXPECT_EQ(9u, node("sizes").get_anchored_widgets().size());
        ASSERT_TRUE(pWin->file_save(false));
        reopen(path);
        pWin->get_tree_view().set_cursor_safe(node("sizes"));
        pump();
        EXPECT_EQ(9u, node("sizes").get_anchored_widgets().size());
        dialogs.clear();
        actions()->export_to_pdf_auto(folder.string(), true/*overwrite*/);
        const std::string pdf = file_content(folder / "saved.ctbx.pdf");
        EXPECT_NE(std::string::npos, pdf.find("%%EOF")) << pdf.size();
        EXPECT_EQ("", dialogs);
    });
}

// The numbers of a drawing have a point in the files, also with a language that writes a comma
TEST_F(MarkedChangesTest, DrawingsWithADecimalComma)
{
    run([this]() {
        const std::string before{setlocale(LC_NUMERIC, nullptr)};
        auto restore = scope_guard([&](void*) { setlocale(LC_NUMERIC, before.c_str()); });
        bool hasComma{false};
        for (const char* name : {"en_DK.UTF-8", "de_DE.UTF-8", "es_ES.UTF-8", "fr_FR.UTF-8", "de_DE", "German_Germany.1252"}) {
            hasComma = setlocale(LC_NUMERIC, name) and std::to_string(1.5).find(',') != std::string::npos;
            if (hasComma) break;
        }
        if (not hasComma) setlocale(LC_NUMERIC, before.c_str());
        if (not hasComma) spdlog::warn("no language with a decimal comma: only the point is tested");
        const gint64 id = add("d", "drawing");
        CtDrawingCanvas canvas;
        canvas.x = 10.25; canvas.y = 20.5; canvas.width = 300.75; canvas.height = 150.125;
        CtDrawingStroke stroke;
        stroke.lineWidth = 2.5;
        stroke.points = {{1.5, 2.25}, {30.75, 40.5}};
        canvas.strokes = {stroke};
        bridge()->executeCommand(std::make_unique<AddCanvasCommand>(bridge()->getDocumentModel(), id, canvas));
        ASSERT_TRUE(pWin->file_save(false));
        for (const auto& item : std::vector<std::pair<const char*, CtDocType>>{{"comma.ctbx", CtDocType::SQLite}, {"comma.ctdx", CtDocType::XML}}) {
            ASSERT_TRUE(pWin->file_save_as((folder / item.first).string(), item.second, "")) << dialogs;
            const std::vector<CtDrawingCanvas> canvases = node("drawing").get_drawing_canvases();
            ASSERT_EQ(1u, canvases.size()) << item.first;
            EXPECT_DOUBLE_EQ(10.25, canvases[0].x);
            EXPECT_DOUBLE_EQ(150.125, canvases[0].height);
            ASSERT_EQ(2u, canvases[0].strokes.at(0).points.size()) << item.first;
            EXPECT_DOUBLE_EQ(30.75, canvases[0].strokes[0].points[1].x);
            EXPECT_DOUBLE_EQ(40.5, canvases[0].strokes[0].points[1].y);
            EXPECT_DOUBLE_EQ(2.5, canvases[0].strokes[0].lineWidth);
        }
        EXPECT_NE(std::string::npos, file_content(folder / "comma.ctdx").find("10.25"));
    });
}

// ─── The end of the session, other programs and damaged documents ───────────────

class RecoveryTest : public MarkedChangesTest
{
protected:
    // Only the number of a node has a place in the tree
    std::string text_of(const fs::path& filepath, const char* name)
    {
        CtMainWin* const pOther = open_other(filepath);
        const CtTreeIter iter = pOther->get_tree_store().get_node_from_node_name(name);
        const std::string ret = iter ? iter.get_node_text_buffer()->get_text().raw() : "no node";
        close_window(pOther);
        return ret;
    }
};

// The computer is shut down: the changes are saved without a question
TEST_F(RecoveryTest, EndOfTheSession)
{
    run([this]() {
        pConfig->autosaveOn = true;
        dialogs.clear();
        bridge()->beginTextEditSession(node("d").get_node_id());
        pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), "logout ");
        pWin->file_save_without_questions();
        EXPECT_EQ("", dialogs);
        EXPECT_TRUE(pWin->rescued_as().empty());
        EXPECT_FALSE(pWin->get_file_save_needed());
        EXPECT_EQ(0u, text_in_file("d").find("logout first "));
    });
}

#ifndef _WIN32 // there an open file cannot be deleted
// The file cannot take them: they go in a copy
TEST_F(RecoveryTest, EndOfTheSessionWithoutTheFile)
{
    run([this]() {
        dialogs.clear();
        pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), "logout ");
        ASSERT_TRUE(fs::remove(path));
        pWin->file_save_without_questions();
        EXPECT_EQ("", dialogs);
        const fs::path rescued = pWin->rescued_as();
        ASSERT_TRUE(fs::is_regular_file(rescued)) << rescued.string();
        EXPECT_FALSE(fs::exists(path));
        EXPECT_NE(std::string::npos, rescued.string().find("_rescued_"));
        EXPECT_EQ(path.string(), pConfig->get_original_of_rescued(rescued).value_or(""));
        EXPECT_EQ(1u, pConfig->rescuedUntold.count(rescued.string()));
        struct stat info;
        ASSERT_EQ(0, ::stat(rescued.c_str(), &info));
        EXPECT_EQ(0u, info.st_mode & 077u); // it can be a document of a private folder
        EXPECT_EQ(0u, text_of(rescued, "d").find("logout first "));
        (void)fs::remove(rescued);
        pConfig->rescuedDocs.erase(rescued.string());
        pConfig->rescuedUntold.erase(rescued.string());
    });
}
#endif // !_WIN32

// Another program has changed the file: a question before the save, and then the file is the complete document
TEST_F(RecoveryTest, FileOfAnotherProgram)
{
    run([this]() {
        for (const bool answer : {false, true}) {
            SCOPED_TRACE(answer);
            (void)query(path, "UPDATE node SET name='theirs' WHERE name='b'");
            bridge()->beginTextEditSession(node("d").get_node_id());
            pWin->curr_buffer()->insert(pWin->curr_buffer()->begin(), "mine ");
            otherDialogs = 0;
            otherAnswer = answer ? Gtk::RESPONSE_YES : Gtk::RESPONSE_CANCEL;
            dialogs.clear();
            (void)pWin->file_save(false);
            EXPECT_EQ(1, otherDialogs);
            EXPECT_EQ("", dialogs);
            EXPECT_EQ(answer ? "b|" : "theirs|", query(path, "SELECT name FROM node WHERE name='theirs' OR name='b'"));
            EXPECT_EQ(answer, not query(path, "SELECT 1 FROM node WHERE name='d' AND txt LIKE '%mine %'").empty());
        }
    });
}

// Nodes that have no place in the tree of a damaged document are shown, and nobody gets their numbers
TEST_F(RecoveryTest, NodesWithoutAPlace)
{
    run([this]() {
        const gint64 lostId = add("d", "lost", "lost text");
        ASSERT_TRUE(pWin->file_save(false));
        (void)query(path, ("DELETE FROM children WHERE node_id=" + std::to_string(lostId)).c_str());
        dialogs.clear();
        reopen(path);
        EXPECT_NE(std::string::npos, dialogs.find("had no place in the tree: 1")) << dialogs;
        ASSERT_TRUE(node("lost"));
        EXPECT_EQ("Recovered Nodes", node("lost").parent().get_node_name());
        EXPECT_EQ("lost text", node("lost").get_node_text_buffer()->get_text().raw());
        EXPECT_NE(lostId, pWin->get_tree_store().node_id_get());
        type("lost", "");
        pWin->update_window_save_needed(CtSaveNeededUpdType::book);
        ASSERT_TRUE(pWin->file_save(false));
        EXPECT_EQ("lost text", text_in_file("lost"));
    });
}

// A page that is empty of nodes is a document too
TEST_F(RecoveryTest, DocumentWithoutNodes)
{
    run([this]() {
        while (CtTreeIter first = pWin->get_tree_store().get_ct_iter_first()) delete_node(first);
        EXPECT_TRUE(is_marked());
        ASSERT_TRUE(pWin->file_save(false));
        reopen(path);
        EXPECT_FALSE(pWin->get_tree_store().get_ct_iter_first());
        EXPECT_EQ(path.string(), pWin->get_ct_storage()->get_file_path().string());
    });
}

// An import is one step
TEST_F(RecoveryTest, UndoOfAnImport)
{
    run([this]() {
        add("d", "parent", "parent text");
        add("parent", "child", "child text");
        ASSERT_TRUE(pWin->file_save(false));
        const fs::path source = folder / "source.ctbx";
        ASSERT_TRUE(fs::copy_file(path, source));
        ASSERT_TRUE(pWin->file_open(UT::testCtbDocPath, "", "", "", true/*is_reload*/));
        const std::string before = pWin->get_tree_store().treeview_get_tree_expanded_collapsed_string(pWin->get_tree_view());
        const size_t numBefore = pWin->get_tree_store().get_store()->children().size();
        pWin->get_ct_storage()->add_nodes_from_storage(source, Gtk::TreeModel::iterator{}, false/*is_folder*/);
        EXPECT_GT(pWin->get_tree_store().get_store()->children().size(), numBefore);
        EXPECT_EQ(1u, bridge()->getUndoStackDescriptions().size());
        bridge()->undo();
        EXPECT_EQ(numBefore, pWin->get_tree_store().get_store()->children().size());
        EXPECT_FALSE(node("child"));
        bridge()->redo();
        ASSERT_TRUE(node("child"));
        EXPECT_EQ("child text", node("child").get_node_text_buffer()->get_text().raw());
    });
}

// Text that is dragged from the page into a cell leaves the page, and both are one undo each way
TEST_F(RecoveryTest, TextDraggedIntoACell)
{
    run([this]() {
        add("d", "drag", "before word after");
        const gint64 id = node("drag").get_node_id();
        pWin->get_tree_view().set_cursor_safe(node("drag"));
        const auto model = bridge()->getDocumentModel();
        CtNodeContent content = model->getNodeById(id)->getContent();
        CtWidgetDesc table{CtAnchWidgType::TableRich, {{"col_min", "60"}, {"col_max", "60"}, {"justification", "left"}, {"char_offset", "17"}}};
        table.richTableData = {{CtCellContent{}, CtCellContent{}}};
        table.richTableData[0][0].textSpans = {CtTextSpan{"cell"}};
        content.insertWidget(static_cast<int>(content.length()), table);
        bridge()->setPendingCursorPos(0);
        bridge()->pushNodeCommand(std::make_unique<TextEditCommand>(model, id, model->getNodeById(id)->getContent(), content, 0, 0));
        pump();
        ASSERT_EQ(1u, node("drag").get_anchored_widgets().size());
        const auto f_cell = [&]() -> CtTextView& {
            return dynamic_cast<CtTableRich*>(node("drag").get_anchored_widgets().front())->getRichCell(0, 0)->get_text_view();
        };
        CtTextView& page = pWin->get_text_view();
        page.set_dragged(7, 12);
        ASSERT_TRUE(f_cell().drop_text(page, 4, true/*is_move*/));
        pump();
        EXPECT_EQ("before after", str::replace(pWin->curr_buffer()->get_text(), "\xEF\xBF\xBC", "").raw());
        EXPECT_EQ("cellword ", f_cell().get_buffer()->get_text().raw());
        bridge()->undo(); // one step
        pump();
        EXPECT_EQ("before word after", str::replace(pWin->curr_buffer()->get_text(), "\xEF\xBF\xBC", "").raw());
        EXPECT_EQ("cell", f_cell().get_buffer()->get_text().raw());
    });
}
