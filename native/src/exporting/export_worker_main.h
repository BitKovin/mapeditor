#pragma once
// exporting/export_worker_main -- what a program's main() needs of the export worker (export_worker.h); no Core headers, so it goes with any other include.
#include <filesystem>

namespace native::exporting {

// main() calls this first: true when this process is a worker; `exitCode` is what main() returns then.
bool exportWorkerMain(int argc, char** argv, int& exitCode);

// The program the worker is started from: one whose main() calls exportWorkerMain. Empty (the default) = ExportJob exports inside this process.
void setWorkerExe(std::filesystem::path exe);
std::filesystem::path workerExe();

} // namespace native::exporting
