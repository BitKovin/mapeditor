#pragma once
// exporting/export_worker -- the export in a process of its own.
//
// A compile takes whatever memory the level needs, and the graphics driver may crash instead of reporting that there is none left; nothing inside a process
// survives that. So the editor starts itself once more with --export-worker: that process does the work, may use the memory the editor can spare, and when it
// dies the editor says so and goes on. The request travels in a temporary file, progress and result as lines on the worker's standard output.
// Thread: runInWorker blocks its caller (the ExportJob thread).
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include <core/exporter.h>

#include "exporting/export_worker_main.h"

namespace native::exporting {

// Runs the export in a worker. Never throws: what went wrong is in the result. `memoryLimit`: bytes the worker may commit, 0 = what can be spared
// (workerMemoryLimit). Only what makeExportRequest fills in is passed on; lighting.json is read again by the worker.
core::ExportResult runInWorker(const std::filesystem::path& exe, const core::ExportRequest& request, const core::ProgressFn& progress, const std::function<bool()>& cancelled,
                               uint64_t memoryLimit = 0);

// How much of `available` bytes (RAM and page file still free) a worker gets: enough stays free for the editor to go on working.
uint64_t workerMemoryLimit(uint64_t available);

// What to tell the person about a worker that ended without a result.
std::string workerCrashText(uint32_t exitCode, const std::string& stage);

} // namespace native::exporting
