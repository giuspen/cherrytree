/*
 * ct_ocr.cc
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

#include "ct_ocr.h"

#ifdef HAVE_NCNN

#include "ct_logging.h"
#include "ct_treestore.h"
#include "ct_image.h"
#include "ct_filesystem.h"
#include "config.h"

#include "ocr_engine.h"

#include <opencv2/core/mat.hpp>
#include <opencv2/core/utility.hpp>
#include <opencv2/imgcodecs.hpp>

#include <fstream>
#include <algorithm>
#include <thread>
#include <unistd.h>
#include <fcntl.h>
#if defined(_WIN32)
#include <clocale>
#include <io.h>
#include <windows.h>
#else
#include <pthread.h>
#include <sched.h>
#endif

namespace {

// All the files that the engine loads
constexpr const char* MODEL_FILES[]{"PP_OCRv6_tiny_det.param", "PP_OCRv6_tiny_det.bin",
                                    "PP_LCNet_x0_25_textline_ori.param", "PP_LCNet_x0_25_textline_ori.bin",
                                    "PP_OCRv6_tiny_rec.param", "PP_OCRv6_tiny_rec.bin", "ppocr_keys_v6_tiny.txt"};

// The characters that PP_OCRv6_tiny_rec tells apart, one in each line of ppocr_keys_v6_tiny.txt. With
// another number of lines the engine starts, and finds no text in any image
constexpr int NUM_CHARACTERS{6906};

bool has_all_characters(const std::string& keysPath)
{
    std::string keys;
    try {
        keys = Glib::file_get_contents(keysPath);
    }
    catch (Glib::Error&) {
        return false;
    }
    return NUM_CHARACTERS == std::count(keys.begin(), keys.end(), '\n') + (keys.empty() or '\n' == keys.back() ? 0 : 1);
}

// Hides what the OCR libraries write to the standard error
class StderrSilencer
{
public:
    StderrSilencer()
    {
#if defined(_WIN32)
        if (_fileno(stderr) < 0) return; // no console: there is nothing to hide
        const char* const nullDevice{"NUL"};
#else
        const char* const nullDevice{"/dev/null"};
#endif
        _savedStderr = dup(STDERR_FILENO);
        const int devNull = open(nullDevice, O_WRONLY);
        if (devNull >= 0) { dup2(devNull, STDERR_FILENO); close(devNull); }
    }
    ~StderrSilencer()
    {
        if (_savedStderr >= 0) { dup2(_savedStderr, STDERR_FILENO); close(_savedStderr); }
    }
    StderrSilencer(const StderrSilencer&) = delete;
    StderrSilencer& operator=(const StderrSilencer&) = delete;

private:
    int _savedStderr{-1};
};

} // namespace

CtOcrManager::CtOcrManager(const std::string& modelDir)
 : _modelDir{modelDir}
{
    spdlog::info("CtOcrManager: loading models from {}", _modelDir);
    dispatcherFailed.connect([this]() { if (_hasFailed) _drop_waiting(); });
    _workerThread = std::thread(&CtOcrManager::_worker_func, this);
}

CtOcrManager::~CtOcrManager()
{
    _shutDown = true;
    {
        std::lock_guard<std::mutex> lock(_workerMutex);
        _hasWork = true;
    }
    _workerCv.notify_one();
    if (_workerThread.joinable()) {
        _workerThread.join();
    }
    _drop_waiting();
    if (not _runtimeConfigPath.empty()) {
        fs::remove(_runtimeConfigPath);
    }
}

void CtOcrManager::_drop_waiting()
{
    while (auto optItem = _workQueue.try_pop_front()) {
        delete *optItem;
    }
    _pendingCount = 0;
    _totalEnqueued = 0;
}

void CtOcrManager::try_again()
{
    if (not _hasFailed) return;
    _workerThread.join(); // it has ended
    _drop_waiting();
    _hasFailed = false;
    _workerThread = std::thread(&CtOcrManager::_worker_func, this);
}

bool CtOcrManager::enqueue(const std::string& pngBlob, gint64 nodeId, CtImagePng* pImagePng, bool priority)
{
    if (_hasFailed) return true; // nothing to wait for
    auto* pItem = new CtOcrWorkItem{pngBlob, nodeId, pImagePng->getOffset(), priority};
    const bool pushed = priority ? _workQueue.push_front(pItem, true/*force*/) : _workQueue.push_back(pItem);
    if (not pushed) {
        delete pItem;
        return false;
    }
    _pendingCount++;
    _totalEnqueued++;
    {
        std::lock_guard<std::mutex> lock(_workerMutex);
        _hasWork = true;
    }
    _workerCv.notify_one();
    return true;
}

void CtOcrManager::enqueue_all_missing(CtTreeStore& treeStore)
{
    size_t count = 0;
    treeStore.get_store()->foreach_iter([&](const Gtk::TreeModel::iterator& iter) -> bool {
        CtTreeIter ctIter = treeStore.to_ct_tree_iter(iter);
        for (const CtNodeImage& image : ctIter.get_images_png()) {
            if (not image.pImagePng->get_ocr_boxes().empty()) continue;
            enqueue(image.pImagePng->get_raw_blob(), ctIter.get_node_id(), image.pImagePng);
            ++count;
        }
        return false; // continue iteration
    });
    spdlog::info("CtOcrManager: enqueued {} images for OCR", count);
}

void CtOcrManager::enqueue_all(CtTreeStore& treeStore)
{
    size_t count = 0;
    treeStore.get_store()->foreach_iter([&](const Gtk::TreeModel::iterator& iter) -> bool {
        CtTreeIter ctIter = treeStore.to_ct_tree_iter(iter);
        for (const CtNodeImage& image : ctIter.get_images_png()) {
            enqueue(image.pImagePng->get_raw_blob(), ctIter.get_node_id(), image.pImagePng);
            ++count;
        }
        return false;
    });
    spdlog::info("CtOcrManager: re-enqueued {} images for OCR", count);
}

/*static*/std::string CtOcrManager::model_dir()
{
    return fs::get_cherrytree_datadir().string() + "/data/ocr_models";
}

/*static*/bool CtOcrManager::is_available(const std::string& modelDir)
{
    for (const char* name : MODEL_FILES) {
        const std::string filepath = modelDir + "/" + name;
        if (not fs::is_regular_file(filepath)) {
            spdlog::info("CtOcrManager::is_available: no {}", filepath);
            return false;
        }
    }
    return true;
}

size_t CtOcrManager::pending_count() const
{
    return _pendingCount;
}

size_t CtOcrManager::total_enqueued() const
{
    return _totalEnqueued;
}

/*static*/void CtOcrManager::make_current_thread_background()
{
#if defined(__linux__)
    // one core, also for the threads started by this one, which inherit this
    unsigned numCpus = std::thread::hardware_concurrency();
    if (numCpus > 1) {
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        CPU_SET(numCpus - 1, &cpuset);
        pthread_setaffinity_np(pthread_self(), sizeof(cpu_set_t), &cpuset);
    }
    struct sched_param sp = {};
    sp.sched_priority = 0;
    pthread_setschedparam(pthread_self(), SCHED_BATCH, &sp);
#else
#if defined(_WIN32)
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
#elif defined(__APPLE__)
    // for long work whose progress is shown; there is no way to choose the core
    pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
    // other threads would not inherit this and could use all the cores: let OpenCV start none
    cv::setNumThreads(0);
#endif
}

void CtOcrManager::_worker_func()
{
    make_current_thread_background();

#if defined(_WIN32)
    // the OCR libraries open the files with the functions of the C library, which take the
    // paths, here in UTF-8, in the encoding of the locale: use UTF-8 in this thread only
    _configthreadlocale(_ENABLE_PER_THREAD_LOCALE);
    setlocale(LC_CTYPE, ".UTF-8");
    _modelDir = fs::path{_modelDir}.string_unix(); // a backslash is an escape in the configuration
    _runtimeConfigPath = fs::path{Glib::get_tmp_dir()}.string_unix() + "/ct_ocr_config_" + std::to_string(getpid()) + ".json";
#else
    _runtimeConfigPath = "/tmp/ct_ocr_config_" + std::to_string(getpid()) + ".json";
#endif
    {
        std::ofstream f(_runtimeConfigPath);
        f << "{\n"
          << R"(  "save": false,)" << "\n"
          << R"(  "det": {)" << "\n"
          << R"(    "infer_threads": 1,)" << "\n"
          << R"(    "model_path": ")" << _modelDir << R"(/PP_OCRv6_tiny_det",)" << "\n"
          << R"(    "padding": 0,)" << "\n"
          << R"(    "max_side_len": 768,)" << "\n"
          << R"(    "box_thres": 0.45,)" << "\n"
          << R"(    "bitmap_thres": 0.2,)" << "\n"
          << R"(    "unclip_ratio": 1.4,)" << "\n"
          << R"(    "fp16": false)" << "\n"
          << "  },\n"
          << R"(  "cls": {)" << "\n"
          << R"(    "infer_threads": 1,)" << "\n"
          << R"(    "reco_threads": 1,)" << "\n"
          << R"(    "model_path": ")" << _modelDir << R"(/PP_LCNet_x0_25_textline_ori",)" << "\n"
          << R"(    "enable": true,)" << "\n"
          << R"(    "most_angle": true,)" << "\n"
          << R"(    "fp16": false)" << "\n"
          << "  },\n"
          << R"(  "rec": {)" << "\n"
          << R"(    "infer_threads": 1,)" << "\n"
          << R"(    "reco_threads": 1,)" << "\n"
          << R"(    "model_path": ")" << _modelDir << R"(/PP_OCRv6_tiny_rec",)" << "\n"
          << R"(    "keys_path": ")" << _modelDir << R"(/ppocr_keys_v6_tiny.txt",)" << "\n"
          << R"(    "fp16": false)" << "\n"
          << "  }\n"
          << "}\n";
    }

    _pOcrEngine = std::make_unique<OCR::OCREngine>();
    {
        bool ok{has_all_characters(_modelDir + "/ppocr_keys_v6_tiny.txt")};
        if (ok) {
            StderrSilencer stderrSilencer;
            // an exception that leaves the thread ends the program
            try { ok = _pOcrEngine->Initialize(_runtimeConfigPath); }
            catch (const std::exception& e) {
                spdlog::error("CtOcrManager: {}", e.what());
                ok = false;
            }
        }
        if (not ok) {
            spdlog::error("CtOcrManager: failed to initialize OCR engine from {}", _modelDir);
            _pOcrEngine.reset();
            _hasFailed = true;
            dispatcherFailed.emit();
            return;
        }
        spdlog::info("CtOcrManager: OCR engine initialized");
    }

    while (not _shutDown) {
        auto optItem = _workQueue.try_pop_front();
        if (not optItem) {
            std::unique_lock<std::mutex> lock(_workerMutex);
            _workerCv.wait(lock, [this]{ return _hasWork.load() or _shutDown.load(); });
            _hasWork = false;
            continue;
        }
        CtOcrWorkItem* pItem = *optItem;
        if (pItem->priority) {
            spdlog::info("CtOcrManager: processing PRIORITY rescan for image at offset {} in node {}", pItem->charOffset, pItem->nodeId);
        }
        OcrData ocrData;
        try { ocrData = _run_ocr(pItem->pngBlob); }
        catch (const std::exception& e) {
            // e.g. a line of text longer than 32767 pixels. It counts as an image without text, so that it is not tried again each time
            spdlog::error("CtOcrManager: an image of the node {} cannot be read: {}", pItem->nodeId, e.what());
            ocrData = OcrData{"", "0,0"};
        }

        CtOcrResult result;
        result.nodeId = pItem->nodeId;
        result.pngBlob = std::move(pItem->pngBlob);
        result.ocrText = std::move(ocrData.text);
        result.ocrBoxes = std::move(ocrData.boxes);
        resultQueue.push_back(result);
        _pendingCount--;
        delete pItem;

        dispatcherOcrResult.emit();
    }
    spdlog::info("CtOcrManager: worker thread stopped");
}

CtOcrManager::OcrData CtOcrManager::_run_ocr(const std::string& pngBlob)
{
    if (not _pOcrEngine or pngBlob.empty()) {
        return {};
    }

    std::vector<uchar> buf(pngBlob.begin(), pngBlob.end());
    cv::Mat image = cv::imdecode(buf, cv::IMREAD_COLOR);
    if (image.empty()) {
        spdlog::warn("CtOcrManager: failed to decode image blob ({} bytes)", pngBlob.size());
        return {};
    }

    std::vector<OCR::OCRResult> results;
    {
        StderrSilencer stderrSilencer;
        results = _pOcrEngine->Run(image);
    }

    OcrData data;
    std::string boxes = std::to_string(image.cols) + "," + std::to_string(image.rows);
    int pos = 0;
    for (const auto& res : results) {
        if (not data.text.empty()) {
            data.text += " ";
            pos++;
        }
        int startPos = pos;
        data.text += res.line.text;
        int endPos = pos + static_cast<int>(Glib::ustring{res.line.text}.size());
        pos = endPos;
        if (res.box.points.size() == 4) {
            boxes += ";";
            boxes += std::to_string(startPos) + "," + std::to_string(endPos);
            for (const auto& pt : res.box.points) {
                boxes += "," + std::to_string(pt.x) + "," + std::to_string(pt.y);
            }
        }
    }
    data.boxes = boxes;
    return data;
}

#endif // HAVE_NCNN
