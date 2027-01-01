/*
 * tests_ocr_gui.cpp
 *
 * Tests of the application while it reads the text in images: the reading is background
 * work and must leave the user interface as fluid as without it, on every system.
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

#ifdef HAVE_NCNN

#include "ct_actions.h"
#include "ct_app.h"
#include "ct_command_bridge.h"
#include "ct_image.h"
#include "ct_main_win.h"
#include "ct_misc_utils.h"
#include "ct_ocr.h"
#include "ct_storage_control.h"
#include "ct_table.h"
#include "tests_common.h"

#include <algorithm>
#include <functional>
#include <thread>
#include <vector>

#include <glib/gstdio.h>

#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/resource.h>
#if defined(__linux__)
#include <malloc.h>
#include <sched.h>
#endif
#endif

namespace {

constexpr int kNodesWithImages{3};
constexpr int kImagesPerNode{16};
constexpr int kImages{kNodesWithImages * kImagesPerNode};

// scripts/ci_report_tests.py shows these lines
void print_measure(const std::string& text)
{
    std::cout << "[ MEASURE  ] " << text << std::endl;
}

double now_ms()
{
    return g_get_monotonic_time() / 1000.0;
}

// Processor time used so far by all the threads of the program
double process_cpu_ms()
{
#if defined(_WIN32)
    FILETIME creation, exit, kernel, user;
    GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user);
    auto f_ms = [](const FILETIME& ft) {
        return ((static_cast<guint64>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime) / 10000.0;
    };
    return f_ms(kernel) + f_ms(user);
#else
    struct rusage usage;
    getrusage(RUSAGE_SELF, &usage);
    auto f_ms = [](const struct timeval& tv) { return tv.tv_sec * 1000.0 + tv.tv_usec / 1000.0; };
    return f_ms(usage.ru_utime) + f_ms(usage.ru_stime);
#endif
}

#ifndef __APPLE__ // it has no way to do this
// Leave the user interface and the reading of the images on one processor core, the worst
// case for the user interface
bool share_one_core()
{
#if defined(_WIN32)
    return SetProcessAffinityMask(GetCurrentProcess(), 1);
#else
    // the core that the reading of the images uses
    cpu_set_t cpuset;
    CPU_ZERO(&cpuset);
    CPU_SET(std::thread::hardware_concurrency() - 1, &cpuset);
    return 0 == sched_setaffinity(0, sizeof(cpu_set_t), &cpuset);
#endif
}
#endif

struct Times
{
    std::vector<double> ms;

    double percentile(const double fraction) const
    {
        if (ms.empty()) return 0;
        std::vector<double> sorted{ms};
        std::sort(sorted.begin(), sorted.end());
        return sorted[std::min(sorted.size() - 1, static_cast<size_t>(fraction * sorted.size()))];
    }
    std::string str() const
    {
        return fmt::format("{} times, median {:.1f} ms, 95% {:.1f} ms, 99% {:.1f} ms, longest {:.1f} ms",
                           ms.size(), percentile(0.5), percentile(0.95), percentile(0.99), percentile(1));
    }
};

// A document of a few nodes full of screenshots, none of them read yet
fs::path write_document(const fs::path& dir)
{
    // a page of text as large as a usual screenshot, made of the small test images
    auto rPage = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 1200, 800);
    rPage->fill(0xffffffff);
    int y{0};
    for (const char* name : {"ocr_test_hello.png", "ocr_test_invoice.png", "ocr_test_mixed.png", "ocr_test_dark_bg.png", "ocr_test_colored.png"}) {
        auto rPart = Gdk::Pixbuf::create_from_file(Glib::build_filename(UT::unitTestsDataDir, name));
        for (const int x : {0, 600}) {
            rPart->copy_area(0, 0, rPart->get_width(), rPart->get_height(), rPage, x, y);
        }
        y += rPart->get_height();
    }
    // each image with a dot of its own color: a text that is read goes to all the equal images of a node
    auto f_encoded_image = [&rPage](const int number)->std::string {
        Gdk::Pixbuf::create_subpixbuf(rPage, 1190, 790, 4, 4)->fill(0x000000ff | (static_cast<guint32>(number) << 8));
        gchar* pBuffer{nullptr};
        gsize bufferSize{0};
        rPage->save_to_buffer(pBuffer, bufferSize, "png");
        g_autofree gchar* pBase64 = g_base64_encode(reinterpret_cast<const guchar*>(pBuffer), bufferSize);
        g_free(pBuffer);
        return pBase64;
    };

    std::string xml{"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cherrytree>"};
    auto f_node = [&](const int id, const std::string& name, const std::string& content) {
        xml += fmt::format("<node name=\"{}\" unique_id=\"{}\" prog_lang=\"custom-colors\" tags=\"\" readonly=\"0\" "
                           "custom_icon_id=\"0\" is_bold=\"0\" foreground=\"\" ts_creation=\"0\" ts_lastsave=\"0\">{}</node>",
                           name, id, content);
    };
    f_node(1, "typing", "<rich_text>typing\n</rich_text>");
    for (int node = 0; node < kNodesWithImages; ++node) {
        std::string content{"<rich_text>images</rich_text>"};
        for (int image = 0; image < kImagesPerNode; ++image) {
            content += fmt::format("<encoded_png char_offset=\"{}\" justification=\"left\" link=\"\">{}</encoded_png>", 6 + image,
                                   f_encoded_image(node * kImagesPerNode + image));
        }
        f_node(2 + node, fmt::format("images{}", node), content);
    }
    xml += "</cherrytree>\n";
    const fs::path filepath = dir / "ocr_scan.ctdx";
    g_file_set_contents(filepath.c_str(), xml.c_str(), xml.size(), nullptr);
    return filepath;
}

// A document of two nodes without images
fs::path write_document_no_images(const fs::path& dir)
{
    std::string xml{"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cherrytree>"};
    int id{0};
    for (const char* name : {"typing", "other"}) {
        xml += fmt::format("<node name=\"{}\" unique_id=\"{}\" prog_lang=\"custom-colors\" tags=\"\" readonly=\"0\" "
                           "custom_icon_id=\"0\" is_bold=\"0\" foreground=\"\" ts_creation=\"0\" ts_lastsave=\"0\">"
                           "<rich_text>page\n</rich_text></node>", name, ++id);
    }
    xml += "</cherrytree>\n";
    const fs::path filepath = dir / "no_images.ctdx";
    g_file_set_contents(filepath.c_str(), xml.c_str(), xml.size(), nullptr);
    return filepath;
}

using WriteDocument = std::function<fs::path(const fs::path&)>;

class TestOcrScanApp : public CtApp
{
public:
    TestOcrScanApp(std::function<void(CtMainWin*)> steps, WriteDocument f_write)
     : CtApp{"_test_ocr_scan", Gio::APPLICATION_NON_UNIQUE}
     , _steps{std::move(steps)}
     , _f_write{std::move(f_write)}
    {
        _no_gui = true;
    }

private:
    void on_activate() final
    {
        _on_startup();
        auto quitGuard = scope_guard([this](void*) { quit(); });
        // a window with its user interface: without it no image is read
        CtMainWin* pWin = _create_window(false/*no_gui*/);
        g_autofree gchar* pDir = g_dir_make_tmp("ct_ocr_XXXXXX", nullptr);
        const fs::path dir{pDir};
        const fs::path document = _f_write(dir);
        auto windowGuard = scope_guard([&](void*) {
            pWin->force_exit() = true;
            remove_window(*pWin);
            fs::remove_all(dir);
        });
        pWin->resize(900, 600);
        pWin->show_all();
        ASSERT_TRUE(pWin->file_open(document, "typing"/*node*/, ""/*anchor*/, ""/*password*/));
        ASSERT_TRUE(pWin->curr_tree_iter());
        ASSERT_EQ("typing", pWin->curr_tree_iter().get_node_name());
        _steps(pWin);
    }

    std::function<void(CtMainWin*)> _steps;
    WriteDocument _f_write;
};

// Without using the processor while there is nothing to do
void run_events_once()
{
    if (gtk_events_pending()) gtk_main_iteration_do(false);
    else g_usleep(500);
}

void run_events_for(const double ms)
{
    const double end = now_ms() + ms;
    while (now_ms() < end) run_events_once();
}

bool run_events_until(const double timeoutMs, const std::function<bool()>& f_done)
{
    const double end = now_ms() + timeoutMs;
    while (not f_done()) {
        if (now_ms() > end) return false;
        run_events_once();
    }
    return true;
}

void draw_now(CtMainWin* pWin)
{
    while (gtk_events_pending()) gtk_main_iteration_do(false);
    pWin->get_text_view().mm().queue_draw();
    if (auto rWindow = pWin->get_window()) rWindow->process_updates(true/*update_children*/);
}

// How long the user waits for each character typed to be on the screen. A key is pressed every
// 16 ms, also while the user interface is busy: the wait counts from there
void type_for(CtMainWin* pWin, const double ms, Times& times, const std::function<bool()>& f_go_on = []{ return true; })
{
    auto& textView = pWin->get_text_view().mm();
    const double end = now_ms() + ms;
    double keyPress = now_ms();
    int typed{0};
    while (now_ms() < end and f_go_on()) {
        while (now_ms() < keyPress) run_events_once();
        auto rBuffer = textView.get_buffer();
        rBuffer->insert(rBuffer->end(), ++typed % 60 ? "x" : "\n");
        textView.scroll_to(rBuffer->get_insert());
        draw_now(pWin);
        times.ms.push_back(now_ms() - keyPress);
        keyPress = std::max(keyPress + 16, now_ms());
    }
}

// How long the user waits for each node selected to be on the screen
void switch_nodes(CtMainWin* pWin, const int rounds, Times& times)
{
    for (int i = 0; i < rounds * (1 + kNodesWithImages); ++i) {
        CtTreeIter iter = pWin->get_tree_store().get_node_from_node_id(1 + (i + 1) % (1 + kNodesWithImages));
        const double start = now_ms();
        pWin->get_tree_view().set_cursor_safe(static_cast<Gtk::TreeModel::iterator>(iter));
        draw_now(pWin);
        times.ms.push_back(now_ms() - start);
        run_events_for(50);
    }
}

int count_read(CtMainWin* pWin, std::string* pWrongText = nullptr)
{
    int numRead{0};
    for (int node = 0; node < kNodesWithImages; ++node) {
        CtTreeIter iter = pWin->get_tree_store().get_node_from_node_id(2 + node);
        for (auto* pWidget : iter.get_anchored_widgets_fast()) {
            auto* pImage = dynamic_cast<CtImagePng*>(pWidget);
            if (not pImage or pImage->get_ocr_boxes().empty()) continue;
            ++numRead;
            if (pWrongText and std::string::npos == pImage->get_ocr_text().raw().find("12345")) {
                *pWrongText = pImage->get_ocr_text();
            }
        }
    }
    return numRead;
}

// The scan starts 3 s after the document is open
bool wait_scan_start(CtMainWin* pWin)
{
    return run_events_until(60000, [&]{
        auto* pOcr = pWin->get_ocr_manager();
        return pOcr and pOcr->total_enqueued() == static_cast<size_t>(kImages) and pOcr->pending_count() < static_cast<size_t>(kImages);
    });
}

void run_app(std::function<void(CtMainWin*)> steps, WriteDocument f_write = write_document)
{
    if (not CtOcrManager::is_available()) GTEST_SKIP() << "OCR models not available";
    TestOcrScanApp app{std::move(steps), std::move(f_write)};
    app.run(0, nullptr);
}

// The longest pause that is not noticed as a stutter
constexpr double kNoticeableMs{100};

void expect_as_fluid(const char* what, const Times& without, const Times& during)
{
    print_measure(fmt::format("{} without a scan: {}", what, without.str()));
    print_measure(fmt::format("{} during a scan: {}", what, during.str()));
    // one more frame at 60 per second, at most, on machines where drawing is slow already
    EXPECT_LE(during.percentile(0.5), without.percentile(0.5) + 8);
    EXPECT_LE(during.percentile(0.95), without.percentile(0.95) + 16);
    EXPECT_LE(during.percentile(0.99), std::max(kNoticeableMs, without.percentile(0.99) + 16));
}

} // namespace

TEST(OcrScanGui, TypingIsAsFluidDuringAScan)
{
    run_app([](CtMainWin* pWin) {
        Times without, during;
        type_for(pWin, 2000, without);
        ASSERT_TRUE(wait_scan_start(pWin));
        type_for(pWin, 6000, during, [&]{ return pWin->get_ocr_manager()->pending_count() > 0; });
        ASSERT_GT(during.ms.size(), 50u);
        expect_as_fluid("typing", without, during);
    });
}

TEST(OcrScanGui, SwitchingNodesIsAsFluidDuringAScan)
{
    run_app([](CtMainWin* pWin) {
        Times first, without, during;
        switch_nodes(pWin, 1, first); // loads the nodes
        switch_nodes(pWin, 5, without);
        ASSERT_EQ(0u, pWin->get_ocr_manager()->total_enqueued()) << "the scan started too early to compare";
        ASSERT_TRUE(wait_scan_start(pWin));
        switch_nodes(pWin, 12, during);
        ASSERT_GT(pWin->get_ocr_manager()->pending_count(), 0u) << "the scan ended too early to compare";
        expect_as_fluid("switching nodes", without, during);
    });
}

TEST(OcrScanGui, ScanUsesOneCoreAndReadsAllImages)
{
    run_app([](CtMainWin* pWin) {
        ASSERT_TRUE(wait_scan_start(pWin));
        const double cpuStart = process_cpu_ms();
        const double start = now_ms();
        const size_t pendingStart = pWin->get_ocr_manager()->pending_count();
        ASSERT_TRUE(run_events_until(120000, [&]{ return pWin->get_ocr_manager()->pending_count() == 0; }));
        const double elapsed = now_ms() - start;
        const double cpu = process_cpu_ms() - cpuStart;
        print_measure(fmt::format("{} images, {:.0f} ms each, {:.2f} cores used", pendingStart, elapsed / pendingStart, cpu / elapsed));
        // the rest is the user interface, which shows the progress
        EXPECT_LE(cpu / elapsed, 1.25);

        std::string wrongText;
        EXPECT_TRUE(run_events_until(10000, [&]{ return count_read(pWin) == kImages; })) << count_read(pWin) << " of " << kImages;
        count_read(pWin, &wrongText);
        EXPECT_EQ("", wrongText);
        EXPECT_NE(std::string::npos, pWin->get_status_bar().ocrLabel.get_text().raw().find(fmt::format("{0}/{0}", kImages)));
    });
}

TEST(OcrScanGui, ModelsInAFolderWithLettersOfOtherLanguages)
{
    run_app([](CtMainWin* pWin) {
        g_autofree gchar* pDir = g_dir_make_tmp("ct_модели_é_XXXXXX", nullptr);
        ASSERT_TRUE(pDir);
        const fs::path modelDir{pDir};
        auto dirGuard = scope_guard([&](void*) { fs::remove_all(modelDir); });
        const fs::path sourceDir = fs::get_cherrytree_datadir() / "data" / "ocr_models";
        for (const char* name : {"PP_LCNet_x0_25_textline_ori.bin", "PP_LCNet_x0_25_textline_ori.param",
                                 "PP_OCRv6_tiny_det.bin", "PP_OCRv6_tiny_det.param",
                                 "PP_OCRv6_tiny_rec.bin", "PP_OCRv6_tiny_rec.param", "ppocr_keys_v6_tiny.txt"}) {
            ASSERT_TRUE(fs::copy_file(sourceDir / name, modelDir / name)) << name;
        }
        CtImagePng* pImage{nullptr};
        for (auto* pWidget : pWin->get_tree_store().get_node_from_node_id(2).get_anchored_widgets_fast()) {
            pImage = dynamic_cast<CtImagePng*>(pWidget);
            if (pImage) break;
        }
        ASSERT_TRUE(pImage);
        CtOcrManager ocrManager{modelDir.string()};
        ASSERT_TRUE(ocrManager.enqueue(pImage->get_raw_blob(), 2, pImage));
        ASSERT_TRUE(run_events_until(30000, [&]{ return not ocrManager.resultQueue.empty(); }));
        const std::string text = ocrManager.resultQueue.pop_front().ocrText;
        EXPECT_NE(std::string::npos, text.find("12345")) << "got: " << text;
    });
}

namespace {

const std::vector<std::string> MODEL_FILES{"PP_LCNet_x0_25_textline_ori.bin", "PP_LCNet_x0_25_textline_ori.param",
                                           "PP_OCRv6_tiny_det.bin", "PP_OCRv6_tiny_det.param",
                                           "PP_OCRv6_tiny_rec.bin", "PP_OCRv6_tiny_rec.param", "ppocr_keys_v6_tiny.txt"};

// A copy of the models, to damage it
class ModelsCopy
{
public:
    ModelsCopy()
    {
        g_autofree gchar* pDir = g_dir_make_tmp("ct_models_XXXXXX", nullptr);
        _dir = pDir;
        for (const std::string& name : MODEL_FILES) repair(name);
    }
    ~ModelsCopy() { fs::remove_all(_dir); }
    std::string dir() const { return _dir.string(); }
    void remove(const std::string& name) { EXPECT_TRUE(fs::remove(_dir / name)); }
    void cut_in_half(const std::string& name)
    {
        const std::string content = Glib::file_get_contents((_dir / name).string());
        g_file_set_contents((_dir / name).c_str(), content.data(), content.size() / 2, nullptr);
    }
    void repair(const std::string& name)
    {
        if (fs::exists(_dir / name)) remove(name);
        EXPECT_TRUE(fs::copy_file(fs::get_cherrytree_datadir() / "data" / "ocr_models" / name, _dir / name));
    }

private:
    fs::path _dir;
};

CtImagePng* first_image(CtMainWin* pWin)
{
    for (auto* pWidget : pWin->get_tree_store().get_node_from_node_id(2).get_anchored_widgets_fast()) {
        if (auto* pImage = dynamic_cast<CtImagePng*>(pWidget)) return pImage;
    }
    return nullptr;
}

} // namespace

TEST(OcrScanGui, DamagedFilesGiveAnErrorAndNoResult)
{
    run_app([](CtMainWin* pWin) {
        CtImagePng* pImage = first_image(pWin);
        ASSERT_TRUE(pImage);
        ModelsCopy models;
        for (const std::string& name : MODEL_FILES) {
            SCOPED_TRACE(name);
            models.cut_in_half(name);
            CtOcrManager ocrManager{models.dir()};
            (void)ocrManager.enqueue(pImage->get_raw_blob(), 2, pImage);
            EXPECT_TRUE(run_events_until(10000, [&]{ return ocrManager.has_failed(); }));
            run_events_for(200);
            EXPECT_TRUE(ocrManager.resultQueue.empty()) << "read: '" << ocrManager.resultQueue.pop_front().ocrText << "'";
            models.repair(name);
        }
    });
}

TEST(OcrScanGui, NotAvailableWithoutOneOfTheFiles)
{
    run_app([](CtMainWin*) {
        ModelsCopy models;
        EXPECT_TRUE(CtOcrManager::is_available(models.dir()));
        for (const std::string& name : MODEL_FILES) {
            models.remove(name);
            EXPECT_FALSE(CtOcrManager::is_available(models.dir())) << name;
            models.repair(name);
        }
        EXPECT_TRUE(CtOcrManager::is_available(models.dir()));
    });
}

// Closes the dialogs that open, and keeps their texts
class DialogTexts
{
public:
    DialogTexts()
    {
        _timer = Glib::signal_timeout().connect([this]() {
            for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
                auto* pDialog = dynamic_cast<Gtk::MessageDialog*>(pWindow);
                if (not pDialog or not pDialog->is_visible()) continue;
                if (auto* pLabel = dynamic_cast<Gtk::Label*>(pDialog->get_message_area()->get_children().front())) {
                    texts.push_back(pLabel->get_text());
                }
                pDialog->response(Gtk::RESPONSE_CLOSE);
            }
            return true;
        }, 50);
    }
    ~DialogTexts() { _timer.disconnect(); }
    std::vector<std::string> texts;

private:
    sigc::connection _timer;
};

TEST(OcrScanGui, DamagedModelsAreToldToTheUserOnly)
{
    run_app([](CtMainWin* pWin) {
        CtImagePng* pImage = first_image(pWin);
        ASSERT_TRUE(pImage);
        ModelsCopy models;
        models.cut_in_half("ppocr_keys_v6_tiny.txt");
        pWin->set_ocr_model_dir(models.dir());
        DialogTexts dialogs;

        // the scan that starts alone: no dialog, no text and nothing in the status bar
        CtOcrManager* pOcr = pWin->get_ocr_manager();
        ASSERT_TRUE(pOcr);
        ASSERT_TRUE(run_events_until(10000, [&]{ return pOcr->has_failed(); }));
        run_events_for(4000);
        EXPECT_EQ(0u, dialogs.texts.size());
        EXPECT_EQ(0u, pOcr->pending_count());
        EXPECT_EQ(0, count_read(pWin));
        EXPECT_FALSE(pWin->get_status_bar().ocrLabel.is_visible());

        // a command of the user: an error, and the text that was read before stays
        pImage->set_ocr_text("before");
        pImage->set_ocr_boxes("10,10");
        pWin->get_ct_actions()->reocr_all_images();
        ASSERT_TRUE(run_events_until(10000, [&]{ return not dialogs.texts.empty(); }));
        run_events_for(300);
        ASSERT_EQ(1u, dialogs.texts.size());
        EXPECT_NE(std::string::npos, dialogs.texts.front().find(models.dir())) << dialogs.texts.front();
        EXPECT_FALSE(pWin->get_status_bar().ocrLabel.is_visible());
        EXPECT_EQ("before", pImage->get_ocr_text().raw());

        // the files are repaired
        models.repair("ppocr_keys_v6_tiny.txt");
        pWin->get_ct_actions()->reocr_all_images();
        EXPECT_TRUE(run_events_until(120000, [&]{ return pOcr->pending_count() == 0 and pOcr->resultQueue.empty(); }));
        EXPECT_EQ(kImages, count_read(pWin));
        EXPECT_EQ(1u, dialogs.texts.size());
    });
}

TEST(OcrScanGui, ClosingBeforeTheScanStarts)
{
#if defined(__GLIBC__)
    // overwrite the memory that is freed, so that using a closed window does not work by luck
    mallopt(M_PERTURB, 165);
    auto perturbGuard = scope_guard([](void*) { mallopt(M_PERTURB, 0); });
#endif
    run_app([](CtMainWin*) {});
    if (::testing::Test::IsSkipped()) return;
    // the time when the scan of the closed window would have started
    run_events_for(3500);
}

TEST(OcrScanGui, ClosingDuringAScanIsQuick)
{
    double closeStart{0};
    run_app([&](CtMainWin* pWin) {
        ASSERT_TRUE(wait_scan_start(pWin));
        ASSERT_GT(pWin->get_ocr_manager()->pending_count(), 10u);
        closeStart = now_ms();
    });
    if (::testing::Test::IsSkipped()) return;
    // only the image being read is waited for
    const double closeMs = now_ms() - closeStart;
    print_measure(fmt::format("closed in {:.0f} ms", closeMs));
    EXPECT_LT(closeMs, 3000);
}

#ifndef __APPLE__
TEST(OcrScanGui, TypingComesFirstOnASharedCore)
{
    // in a process of its own: the limit to one core stays until its end
    ::testing::FLAGS_gtest_death_test_style = "threadsafe";
    EXPECT_EXIT({
        run_app([](CtMainWin* pWin) {
            Times without, during;
            ASSERT_TRUE(share_one_core());
            type_for(pWin, 2000, without);
            ASSERT_TRUE(wait_scan_start(pWin));
            type_for(pWin, 6000, during, [&]{ return pWin->get_ocr_manager()->pending_count() > 0; });
            ASSERT_GT(during.ms.size(), 50u);
            expect_as_fluid("typing", without, during);
        });
        std::exit(::testing::Test::HasFailure() ? 1 : 0);
    }, ::testing::ExitedWithCode(0), "");
}
#endif

// ---- images in the cells of rich tables

namespace {

constexpr int kTableOffset{5}; // after the text of the page

Glib::RefPtr<Gdk::Pixbuf> invoice_pixbuf()
{
    return Gdk::Pixbuf::create_from_file(Glib::build_filename(UT::unitTestsDataDir, "ocr_test_invoice.png"));
}

CtTableRich* find_table(CtMainWin* pWin)
{
    for (auto* pWidget : pWin->get_tree_store().get_node_from_node_id(1).get_anchored_widgets_fast()) {
        if (auto pTable = dynamic_cast<CtTableRich*>(pWidget)) return pTable;
    }
    return nullptr;
}

// The image is always in the last cell
CtImagePng* find_image(CtMainWin* pWin)
{
    CtTableRich* pTable = find_table(pWin);
    if (not pTable) return nullptr;
    for (auto* pWidget : pTable->getRichCell(1, 1)->getEmbeddedWidgets()) {
        if (auto pImage = dynamic_cast<CtImagePng*>(pWidget)) return pImage;
    }
    return nullptr;
}

std::string image_text(CtMainWin* pWin)
{
    CtImagePng* pImage = find_image(pWin);
    return pImage ? pImage->get_ocr_text().raw() : "no image";
}

bool image_is_read(CtMainWin* pWin)
{
    return std::string::npos != image_text(pWin).find("12345");
}

// The page gets a table of two rows and two columns, the first row higher than the window
void insert_table(CtMainWin* pWin, const bool withImage)
{
    std::vector<std::vector<CtCellContent>> data(2, std::vector<CtCellContent>(2));
    std::string lines{"line"};
    for (int i = 0; i < 80; ++i) lines += "\nline";
    data[0][0].textSpans.push_back(CtTextSpan{lines});
    data[1][1].textSpans.push_back(CtTextSpan{"word"});
    if (withImage) {
        CtImagePng image{pWin, invoice_pixbuf(), "", 4, ""};
        data[1][1].embeddedWidgets.push_back(image.to_widget_desc(4));
    }
    auto pTable = new CtTableRich{pWin, data, 400, kTableOffset, "", CtTableColWidths{}};
    pTable->insertInTextBuffer(pWin->curr_buffer());
    CtTreeIter iter = pWin->curr_tree_iter();
    pWin->get_tree_store().addAnchoredWidgets(iter, {pTable}, &pWin->get_text_view().mm());
    pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/);
}

CtTableCommon* find_any_table(CtMainWin* pWin)
{
    for (auto* pWidget : pWin->get_tree_store().get_node_from_node_id(1).get_anchored_widgets_fast()) {
        if (auto pTable = dynamic_cast<CtTableCommon*>(pWidget)) return pTable;
    }
    return nullptr;
}

struct FileType
{
    const char* name;
    CtDocType   docType;
};

// Opens again the document, with the table, from a file of the type
void save_as_and_open(CtMainWin* pWin, const FileType& fileType, const std::string& node)
{
    const fs::path filepath = pWin->get_ct_storage()->get_file_path().parent_path() / fileType.name;
    pWin->file_save_as(filepath.string(), fileType.docType, "");
    ASSERT_FALSE(pWin->get_file_save_needed());
    ASSERT_TRUE(pWin->file_open(filepath, node, ""/*anchor*/, ""/*password*/));
    ASSERT_TRUE(find_any_table(pWin));
}

template<class T> void find_widgets(Gtk::Widget* pWidget, std::vector<T*>& found)
{
    if (auto pFound = dynamic_cast<T*>(pWidget)) found.push_back(pFound);
    if (auto pContainer = dynamic_cast<Gtk::Container*>(pWidget)) {
        for (Gtk::Widget* pChild : pContainer->get_children()) find_widgets(pChild, found);
    }
}

// The visible dialog with a button, or toggle button, of this text
template<class T> T* find_button_in_dialogs(const Glib::ustring& label)
{
    for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
        if (not dynamic_cast<Gtk::Dialog*>(pWindow) or not pWindow->get_visible()) continue;
        std::vector<T*> buttons;
        find_widgets(pWindow, buttons);
        for (T* pButton : buttons) {
            if (pButton->get_label() == label) return pButton;
        }
    }
    return nullptr;
}

// Search in all the nodes with the search window, as the user does
void search(const Glib::ustring& text, CtMainWin* pWin, const Glib::ustring& range)
{
    pWin->get_ct_actions()->find_in_multiple_nodes();
    auto pRange = find_button_in_dialogs<Gtk::RadioButton>(range);
    ASSERT_TRUE(pRange);
    pRange->set_active(true);
    auto pTextInImages = find_button_in_dialogs<Gtk::CheckButton>(_("Text in Images"));
    ASSERT_TRUE(pTextInImages);
    pTextInImages->set_active(true);
    auto pDialog = dynamic_cast<Gtk::Dialog*>(pRange->get_toplevel());
    ASSERT_TRUE(pDialog);
    std::vector<Gtk::Entry*> entries;
    find_widgets(pDialog, entries);
    ASSERT_FALSE(entries.empty());
    entries.front()->set_text(text);
    dynamic_cast<Gtk::Button*>(pDialog->get_widget_for_response(Gtk::RESPONSE_ACCEPT))->clicked();
    run_events_for(300);
}

void expect_match_shown(CtMainWin* pWin)
{
    EXPECT_EQ("typing", pWin->curr_tree_iter().get_node_name());
    CtImagePng* pImage = find_image(pWin);
    ASSERT_TRUE(pImage);
    const int highlightY = pImage->get_highlight_display_y();
    ASSERT_GE(highlightY, 0);
    int x{0}, y{-1};
    Gtk::TextView& textView = pWin->get_text_view().mm();
    // a slow computer may still be laying out the page
    (void)run_events_until(5000, [&]{ return pImage->translate_coordinates(textView, 0, highlightY, x, y) and y >= 0 and y <= textView.get_allocated_height(); });
    EXPECT_GE(y, 0);
    EXPECT_LE(y, textView.get_allocated_height());
    EXPECT_EQ(1u, find_table(pWin)->current_row());
    EXPECT_EQ(1u, find_table(pWin)->current_column());
}

} // namespace

class OcrInTableFilesGui : public ::testing::TestWithParam<FileType> {};

INSTANTIATE_TEST_SUITE_P(FileTypes, OcrInTableFilesGui, ::testing::Values(
    FileType{"table.ctbx", CtDocType::SQLite},
    FileType{"table.ctdx", CtDocType::XML},
    FileType{"table_dir", CtDocType::MultiFile}));

TEST_P(OcrInTableFilesGui, IsReadWhenOpenedThenSavedAndFound)
{
    run_app([&](CtMainWin* pWin) {
        insert_table(pWin, true/*withImage*/);
        save_as_and_open(pWin, GetParam(), "other");
        if (::testing::Test::HasFatalFailure()) return;
        EXPECT_EQ("", image_text(pWin));
        const auto f_missing = [&]{ return pWin->get_ct_storage()->get_storage_entity()->get_nodes_with_images_missing_ocr(); };
        if (CtDocType::SQLite == GetParam().docType) { EXPECT_EQ(std::vector<gint64>{1}, f_missing()); }

        ASSERT_TRUE(run_events_until(30000, [&]{ return image_is_read(pWin); })) << image_text(pWin);
        EXPECT_TRUE(pWin->get_file_save_needed());
        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        if (CtDocType::SQLite == GetParam().docType) { EXPECT_EQ(std::vector<gint64>{}, f_missing()); }

        const fs::path filepath = pWin->get_ct_storage()->get_file_path();
        ASSERT_TRUE(pWin->file_open(filepath, "other"/*node*/, ""/*anchor*/, ""/*password*/));
        EXPECT_TRUE(image_is_read(pWin)) << image_text(pWin);
        EXPECT_FALSE(pWin->get_file_save_needed());

        search("12345", pWin, _("First in All Range"));
        if (::testing::Test::HasFatalFailure()) return;
        expect_match_shown(pWin);

        ASSERT_FALSE(pWin->get_file_save_needed()); // it would ask
        ASSERT_TRUE(pWin->file_open(filepath, "other"/*node*/, ""/*anchor*/, ""/*password*/));
        search("12345", pWin, _("All, List Matches"));
        if (::testing::Test::HasFatalFailure()) return;
        Gtk::TreeView* pMatches{nullptr};
        for (Gtk::Window* pWindow : Gtk::Window::list_toplevels()) {
            if (not dynamic_cast<Gtk::Dialog*>(pWindow) or not pWindow->get_visible()) continue;
            std::vector<Gtk::TreeView*> treeViews;
            find_widgets(pWindow, treeViews);
            if (not treeViews.empty()) pMatches = treeViews.front();
        }
        ASSERT_TRUE(pMatches);
        ASSERT_EQ(1u, pMatches->get_model()->children().size());
        pMatches->set_cursor(Gtk::TreePath{"0"});
        run_events_for(300);
        expect_match_shown(pWin);
        dynamic_cast<Gtk::Dialog*>(pMatches->get_toplevel())->close();
        run_events_for(100);
        EXPECT_LT(find_image(pWin)->get_highlight_display_y(), 0);
    }, write_document_no_images);
}

TEST(OcrInTableGui, RescanInTheDialogEnds)
{
    run_app([](CtMainWin* pWin) {
        insert_table(pWin, true/*withImage*/);
        run_events_for(200);
        pWin->get_ct_actions()->curr_image_anchor = find_image(pWin);
        pWin->get_ct_actions()->image_edit();
        run_events_for(200);
        auto pShow = find_button_in_dialogs<Gtk::ToggleButton>(_("Show OCR Text"));
        auto pRescan = find_button_in_dialogs<Gtk::Button>(_("Rescan OCR"));
        ASSERT_TRUE(pShow and pRescan);
        EXPECT_FALSE(pShow->get_sensitive());
        pRescan->clicked();
        EXPECT_TRUE(run_events_until(30000, [&]{ return pShow->get_sensitive(); }));
        EXPECT_TRUE(image_is_read(pWin)) << image_text(pWin);
        pShow->set_active(true);
        EXPECT_GE(find_image(pWin)->get_highlight_display_y(), 0);
        dynamic_cast<Gtk::Dialog*>(pRescan->get_toplevel())->response(Gtk::RESPONSE_REJECT);
        run_events_for(100);
    }, write_document_no_images);
}

TEST(OcrInTableGui, NewImageIsReadAndUndoKeepsTheText)
{
    run_app([](CtMainWin* pWin) {
        insert_table(pWin, false/*withImage*/);
        save_as_and_open(pWin, FileType{"table.ctbx", CtDocType::SQLite}, "typing");
        if (::testing::Test::HasFatalFailure()) return;
        run_events_for(3300); // the scan after opening finds nothing
        CtActions* pActions = pWin->get_ct_actions();
        CtCommandBridge* pBridge = pWin->get_command_bridge();
        CtTableRich* pTable = find_table(pWin);
        pTable->set_current_row_column(1, 1);
        pTable->grab_focus();
        pActions->curr_table_anchor = pTable;
        pBridge->beginWidgetEdit(1, pTable, 1, 1);
        run_events_for(50);
        const auto f_num_steps = [&]{ return pBridge->getUndoStackDescriptions().size(); };
        const size_t stepsBefore = f_num_steps();
        auto rCellBuffer = pTable->get_buffer(1, 1);
        rCellBuffer->place_cursor(rCellBuffer->end());
        pActions->image_insert_png(rCellBuffer->end(), invoice_pixbuf(), "", "");
        EXPECT_EQ("", image_text(pWin));
        EXPECT_EQ(stepsBefore + 1, f_num_steps());
        ASSERT_TRUE(run_events_until(30000, [&]{ return image_is_read(pWin); })) << image_text(pWin);

        // the text that was read is no step of its own, neither by itself nor with the next change
        pBridge->flushRichCellSession();
        pBridge->commitRichCellFormatChange("nothing");
        EXPECT_EQ(stepsBefore + 1, f_num_steps());
        rCellBuffer->place_cursor(rCellBuffer->end());
        rCellBuffer->insert_at_cursor("typed ");
        pBridge->flushRichCellSession();
        EXPECT_EQ(stepsBefore + 2, f_num_steps());

        pActions->requested_step_back(); // the word
        EXPECT_EQ(stepsBefore + 1, f_num_steps());
        EXPECT_TRUE(image_is_read(pWin)) << image_text(pWin);
        pActions->requested_step_ahead();
        EXPECT_TRUE(image_is_read(pWin)) << image_text(pWin);
        pActions->requested_step_back();
        pActions->requested_step_back(); // the image
        EXPECT_EQ(stepsBefore, f_num_steps());
        EXPECT_EQ("no image", image_text(pWin));
        run_events_for(50);
        pActions->requested_step_ahead();
        EXPECT_TRUE(run_events_until(30000, [&]{ return image_is_read(pWin); })) << image_text(pWin);

        // an undo of a step made before the image was read
        rCellBuffer = find_table(pWin)->get_buffer(1, 1);
        rCellBuffer->place_cursor(rCellBuffer->end());
        pActions->requested_step_back();
        EXPECT_EQ("no image", image_text(pWin));
        pActions->requested_step_ahead();
        pBridge->beginWidgetEdit(1, find_table(pWin), 1, 1);
        rCellBuffer->insert_at_cursor("typed ");
        pBridge->flushRichCellSession();
        ASSERT_TRUE(run_events_until(30000, [&]{ return image_is_read(pWin); })) << image_text(pWin);
        pActions->requested_step_back();
        EXPECT_TRUE(image_is_read(pWin)) << image_text(pWin);
    }, write_document_no_images);
}

// Another window is the active one when the image arrives: the image belongs in the cell with the cursor.
TEST(OcrInTableGui, NewImageGoesToTheCellInAnInactiveWindow)
{
    run_app([](CtMainWin* pWin) {
        insert_table(pWin, false/*withImage*/);
        CtTableRich* pTable = find_table(pWin);
        pTable->set_current_row_column(1, 1);
        pTable->grab_focus();
        pWin->get_ct_actions()->curr_table_anchor = pTable;
        pWin->get_command_bridge()->beginWidgetEdit(1, pTable, 1, 1);
        run_events_for(50);

        GdkEvent* pEvent = gdk_event_new(GDK_FOCUS_CHANGE);
        pEvent->focus_change.window = GDK_WINDOW(g_object_ref(pWin->get_window()->gobj()));
        pEvent->focus_change.in = FALSE;
        gtk_widget_event(GTK_WIDGET(pWin->gobj()), pEvent);
        gdk_event_free(pEvent);
        ASSERT_FALSE(pTable->curr_cell_text_view().mm().has_focus());

        const size_t widgetsInPage = pWin->curr_tree_iter().get_anchored_widgets_fast().size();
        pWin->get_ct_actions()->image_insert_png(pTable->get_buffer(1, 1)->end(), invoice_pixbuf(), "", "");
        EXPECT_EQ("", image_text(pWin)); // in the cell, not read yet
        EXPECT_EQ(widgetsInPage, pWin->curr_tree_iter().get_anchored_widgets_fast().size());
    }, write_document_no_images);
}

// ---- tables higher than the window

namespace {

constexpr char kWord[]{"zebra"}; // in the last cell only

void insert_high_table(CtMainWin* pWin, const CtAnchWidgType type)
{
    std::string lines{"line"};
    for (int i = 0; i < 80; ++i) lines += "\nline";
    const std::vector<std::vector<std::string>> texts{{"head", "head"}, {lines, "one"}, {"two", kWord}};
    CtAnchoredWidget* pTable{nullptr};
    if (CtAnchWidgType::TableRich == type) {
        std::vector<std::vector<CtCellContent>> data;
        for (const auto& row : texts) {
            data.emplace_back(row.size());
            for (size_t col = 0; col < row.size(); ++col) data.back()[col].textSpans.push_back(CtTextSpan{row[col]});
        }
        pTable = new CtTableRich{pWin, data, 200, kTableOffset, "", CtTableColWidths{}};
    }
    else {
        CtTableMatrix matrix;
        for (const auto& row : texts) {
            matrix.emplace_back();
            for (const std::string& text : row) {
                matrix.back().push_back(CtAnchWidgType::TableLight == type ? static_cast<void*>(new Glib::ustring{text}) :
                                        static_cast<void*>(new CtTextCell{pWin, text, CtConst::TABLE_CELL_TEXT_ID}));
            }
        }
        if (CtAnchWidgType::TableLight == type) pTable = new CtTableLight{pWin, matrix, 200, kTableOffset, "", CtTableColWidths{}};
        else pTable = new CtTableHeavy{pWin, matrix, 200, kTableOffset, "", CtTableColWidths{}};
    }
    pTable->insertInTextBuffer(pWin->curr_buffer());
    CtTreeIter iter = pWin->curr_tree_iter();
    pWin->get_tree_store().addAnchoredWidgets(iter, {pTable}, &pWin->get_text_view().mm());
    pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf, false/*new_machine_state*/);
}

// Where the last cell is in the window, from the top of the page that is on the screen
double last_cell_y(CtMainWin* pWin)
{
    CtTableCommon* pTable = find_any_table(pWin);
    const std::optional<int> yInTable = pTable ? pTable->get_cell_text_y(2, 1, 0) : std::nullopt;
    int x{0}, y{0};
    if (not yInTable or not pTable->translate_coordinates(pWin->get_text_view().mm(), 0, *yInTable, x, y)) return -1;
    return y;
}

void expect_last_cell_shown(CtMainWin* pWin)
{
    // a slow computer may still be laying out the page
    (void)run_events_until(5000, [&]{ return last_cell_y(pWin) >= 0 and last_cell_y(pWin) <= pWin->get_text_view().mm().get_allocated_height(); });
    EXPECT_GE(last_cell_y(pWin), 0);
    EXPECT_LE(last_cell_y(pWin), pWin->get_text_view().mm().get_allocated_height());
}

void scroll_page_to(CtMainWin* pWin, const double value)
{
    pWin->getScrolledwindowText().get_vadjustment()->set_value(value);
    run_events_for(200);
}

} // namespace

class HighTableGui : public ::testing::TestWithParam<CtAnchWidgType> {};

INSTANTIATE_TEST_SUITE_P(TableTypes, HighTableGui, ::testing::Values(
    CtAnchWidgType::TableRich, CtAnchWidgType::TableHeavy, CtAnchWidgType::TableLight));

TEST_P(HighTableGui, SearchShowsTheCell)
{
    TestOcrScanApp app{[&](CtMainWin* pWin) {
        insert_high_table(pWin, GetParam());
        // Windows does not replace a file that is open: another name for each one
        for (const auto& [range, fileName] : {std::make_pair("First in All Range", "high1.ctbx"), std::make_pair("All, List Matches", "high2.ctbx")}) {
            SCOPED_TRACE(range);
            save_as_and_open(pWin, FileType{fileName, CtDocType::SQLite}, "other");
            if (::testing::Test::HasFatalFailure()) return;
            search(kWord, pWin, _(range));
            if (::testing::Test::HasFatalFailure()) return;
            EXPECT_EQ("typing", pWin->curr_tree_iter().get_node_name());
            expect_last_cell_shown(pWin);
        }
    }, write_document_no_images};
    app.run(0, nullptr);
}

TEST_P(HighTableGui, UndoAndRedoStayAtTheCell)
{
    TestOcrScanApp app{[&](CtMainWin* pWin) {
        insert_high_table(pWin, GetParam());
        save_as_and_open(pWin, FileType{"high.ctbx", CtDocType::SQLite}, "typing");
        if (::testing::Test::HasFatalFailure()) return;
        run_events_for(500);
        CtCommandBridge* pBridge = pWin->get_command_bridge();
        // the cell in the middle of the page: the end of the page can be far below it
        auto vadj = pWin->getScrolledwindowText().get_vadjustment();
        scroll_page_to(pWin, 1e6);
        scroll_page_to(pWin, vadj->get_value() + last_cell_y(pWin) - vadj->get_page_size() / 2);
        expect_last_cell_shown(pWin);
        const double scrollPos = vadj->get_value();
        ASSERT_GT(scrollPos, 0);

        CtTableCommon* pTable = find_any_table(pWin);
        pTable->set_current_row_column(2, 1);
        pBridge->beginWidgetEdit(1, pTable, 2, 1);
        if (auto pLight = dynamic_cast<CtTableLight*>(pTable)) pLight->set_cell_text(2, 1, "changed");
        else pTable->getCellAt(2, 1)->get_buffer()->insert_at_cursor("changed ");
        pBridge->endWidgetEdit();
        ASSERT_TRUE(pBridge->canUndo());

        pWin->get_ct_actions()->requested_step_back();
        run_events_for(500);
        expect_last_cell_shown(pWin);
        EXPECT_NEAR(scrollPos, pWin->getScrolledwindowText().get_vadjustment()->get_value(), 40);
        pWin->get_ct_actions()->requested_step_ahead();
        run_events_for(500);
        expect_last_cell_shown(pWin);

        // from another part of the page
        scroll_page_to(pWin, 0);
        EXPECT_GT(last_cell_y(pWin), pWin->get_text_view().mm().get_allocated_height());
        pWin->get_ct_actions()->requested_step_back();
        run_events_for(500);
        expect_last_cell_shown(pWin);
    }, write_document_no_images};
    app.run(0, nullptr);
}

// ---- the window for a new table

namespace {

// Insert > Insert Table: f_choose changes the choices in the window before OK
CtTableCommon* insert_table_with_window(CtMainWin* pWin, std::function<void()> f_choose)
{
    bool closed{false};
    Glib::signal_timeout().connect([&]{
        auto pRich = find_button_in_dialogs<Gtk::CheckButton>(_("Rich Table (supports bold, italic, images, etc.)"));
        if (not pRich) return true; // not open yet
        f_choose();
        dynamic_cast<Gtk::Dialog*>(pRich->get_toplevel())->response(Gtk::RESPONSE_ACCEPT);
        closed = true;
        return false;
    }, 50);
    pWin->get_ct_actions()->table_insert();
    EXPECT_TRUE(closed);
    run_events_for(100);
    return find_any_table(pWin);
}

Gtk::CheckButton* check_button(const char* label)
{
    auto pButton = find_button_in_dialogs<Gtk::CheckButton>(_(label));
    EXPECT_TRUE(pButton) << label;
    return pButton;
}

constexpr char kRich[]{"Rich Table (supports bold, italic, images, etc.)"};
constexpr char kLight[]{"Lightweight Interface (much faster for large tables)"};
constexpr char kCsv[]{"Import from CSV File"};

} // namespace

class NewTableGui : public ::testing::TestWithParam<std::tuple<int/*rows*/, bool/*untick rich*/, CtAnchWidgType>> {};

INSTANTIATE_TEST_SUITE_P(Choices, NewTableGui, ::testing::Values(
    std::make_tuple(3, false, CtAnchWidgType::TableRich),
    std::make_tuple(20, false, CtAnchWidgType::TableRich),
    std::make_tuple(3, true, CtAnchWidgType::TableHeavy),
    std::make_tuple(20, true, CtAnchWidgType::TableLight)));

TEST_P(NewTableGui, TypeOfTheTable)
{
    const auto [numRows, untickRich, type] = GetParam();
    TestOcrScanApp app{[numRows=numRows, untickRich=untickRich, type=type](CtMainWin* pWin) {
        pWin->get_ct_config()->tableRows = numRows;
        pWin->get_ct_config()->tableColumns = 3;
        CtTableCommon* pTable = insert_table_with_window(pWin, [untickRich]{
            EXPECT_TRUE(check_button(kRich)->get_active());
            EXPECT_FALSE(check_button(kLight)->get_active());
            check_button(kCsv)->set_active(true);
            EXPECT_TRUE(check_button(kRich)->get_sensitive());
            check_button(kCsv)->set_active(false);
            if (untickRich) check_button(kRich)->set_active(false);
        });
        ASSERT_TRUE(pTable);
        EXPECT_EQ(type, pTable->get_type());
        EXPECT_EQ(static_cast<size_t>(numRows), pTable->get_num_rows());
        EXPECT_EQ(3u, pTable->get_num_columns());
        ASSERT_TRUE(pWin->get_command_bridge()->canUndo());
        pWin->get_ct_actions()->requested_step_back();
        run_events_for(100);
        EXPECT_FALSE(find_any_table(pWin));
    }, write_document_no_images};
    app.run(0, nullptr);
}

TEST(NewTableCsv, CellsOfRichTable)
{
    g_autofree gchar* pDir = g_dir_make_tmp("ct_csv_XXXXXX", nullptr);
    const fs::path dir{pDir};
    const std::string filepath = (dir / "table.csv").string();
    Glib::file_set_contents(filepath, "\"name\",\"a, b\",\"\"\n\"one\"\n\"è\",\"two\",\"three\",\"out\"\n");
    const auto cells = CtTableRich::cells_from_csv(filepath);
    Glib::file_set_contents(filepath, "");
    EXPECT_TRUE(CtTableRich::cells_from_csv(filepath).empty());
    fs::remove_all(dir);

    std::vector<std::vector<std::string>> texts;
    for (const auto& row : cells) {
        texts.emplace_back();
        for (const CtCellContent& cell : row) {
            texts.back().emplace_back();
            for (const auto& span : cell.textSpans) texts.back().back() += span.text;
        }
    }
    const std::vector<std::vector<std::string>> expected{{"name", "a, b", ""}, {"one", "", ""}, {"è", "two", "three"}};
    EXPECT_EQ(expected, texts);
}

#endif // HAVE_NCNN
