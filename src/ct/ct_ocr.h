/*
 * ct_ocr.h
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

#pragma once

#ifdef HAVE_NCNN

#include <string>
#include <memory>
#include <thread>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <glibmm/ustring.h>
#include <glibmm/dispatcher.h>
#include "ct_types.h"

class CtTreeStore;
class CtImagePng;

namespace OCR { class OCREngine; }

struct CtOcrWorkItem {
    std::string pngBlob;
    gint64      nodeId;
    int         charOffset{0};
    bool        priority{false};
};

struct CtOcrResult {
    gint64         nodeId;
    std::string    pngBlob; // the image that was read
    Glib::ustring  ocrText;
    std::string    ocrBoxes;
};

class CtOcrManager
{
public:
    CtOcrManager(const std::string& modelDir);
    ~CtOcrManager();

    bool enqueue(const std::string& pngBlob, gint64 nodeId, CtImagePng* pImagePng, bool priority = false);
    void enqueue_all_missing(CtTreeStore& treeStore);
    void enqueue_all(CtTreeStore& treeStore);

    static std::string model_dir();
    // The models are installed
    static bool is_available(const std::string& modelDir = model_dir());
    // The models do not work: no image is waiting any more and none will be read
    bool has_failed() const { return _hasFailed; }
    // After has_failed(): load the models again, the files may have been repaired
    void try_again();
    // Keep the work of the calling thread out of the way of the user interface: it uses one
    // core at most, and gives way to the threads of the user interface
    static void make_current_thread_background();
    size_t pending_count() const;
    size_t total_enqueued() const;

    Glib::Dispatcher dispatcherOcrResult;
    Glib::Dispatcher dispatcherFailed;
    ThreadSafeDEQueue<CtOcrResult, 256> resultQueue;

    struct OcrData {
        Glib::ustring text;
        std::string boxes;
    };

private:
    void _worker_func();
    void _drop_waiting();
    OcrData _run_ocr(const std::string& pngBlob);

    ThreadSafeDEQueue<CtOcrWorkItem*, 1024> _workQueue;
    std::thread _workerThread;
    std::atomic<bool> _shutDown{false};
    std::atomic<bool> _hasWork{false};
    std::atomic<bool> _hasFailed{false};
    std::mutex _workerMutex;
    std::condition_variable _workerCv;
    std::atomic<size_t> _pendingCount{0};
    std::atomic<size_t> _totalEnqueued{0};
    std::string _modelDir;
    std::string _runtimeConfigPath;
    std::unique_ptr<OCR::OCREngine> _pOcrEngine;
};

#endif // HAVE_NCNN
