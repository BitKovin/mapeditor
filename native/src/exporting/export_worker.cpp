// exporting/export_worker -- see export_worker.h.
#include "exporting/export_worker.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <new>
#include <vector>

#include <core/lighting_service.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace native::exporting {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

std::mutex g_exeMutex;
fs::path g_exe;

constexpr const char* kFlag = "--export-worker";
constexpr const char* kMark = "@export ";   // the lines that are ours: libraries write to the standard output too
constexpr uint64_t kMB = 1024 * 1024;

const char* const kUnaffected = " The map and the editor are not affected.";

std::string pathText(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
fs::path pathFrom(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

json requestJson(const core::ExportRequest& r) {
    return {{"assetsRoot", pathText(r.assetsRoot)}, {"mapPath", r.mapPath}, {"format", r.format}, {"outPath", r.outPath},
            {"bake", r.bake}, {"maxBakeSeconds", r.maxBakeSeconds}, {"document", r.document}};
}

core::ExportRequest requestFrom(json j) {
    core::ExportRequest r;
    r.assetsRoot = pathFrom(j.at("assetsRoot").get<std::string>());
    r.mapPath = j.at("mapPath").get<std::string>();
    r.format = j.at("format").get<std::string>();
    r.outPath = j.at("outPath").get<std::string>();
    r.bake = j.at("bake").get<bool>();
    r.maxBakeSeconds = j.at("maxBakeSeconds").get<double>();
    r.document = std::move(j.at("document"));
    r.lighting = core::LightingService::loadOptions(r.assetsRoot / "lighting.json");
    return r;
}

core::ExportResult resultFrom(const json& j) {
    core::ExportResult r;
    r.ok = j.value("ok", false);
    r.cancelled = j.value("cancelled", false);
    r.error = j.value("error", std::string());
    r.warnings = j.value("warnings", std::vector<std::string>());
    r.format = j.value("format", r.format);
    r.bspPath = j.value("bsp", std::string());
    r.lightmapDir = j.value("lightmaps", std::string());
    r.seconds = j.value("seconds", 0.0);
    r.bakeSeconds = j.value("bakeSeconds", 0.0);
    r.device = j.value("device", std::string());
    if (const auto s = j.find("stats"); s != j.end() && s->is_object()) {
        r.stats.surfaces = s->value("surfaces", size_t(0));
        r.stats.brushes = s->value("brushes", size_t(0));
        r.stats.models = s->value("models", size_t(0));
        r.stats.clusters = s->value("clusters", size_t(0));
        r.stats.leafs = s->value("leafs", size_t(0));
        r.stats.lightmapPages = s->value("lightmapPages", size_t(0));
        r.stats.visSeconds = s->value("visSeconds", 0.0);
        r.stats.visDevice = s->value("visDevice", std::string());
    }
    return r;
}

} // namespace

void setWorkerExe(fs::path exe) {
    std::lock_guard<std::mutex> lock(g_exeMutex);
    g_exe = std::move(exe);
}
fs::path workerExe() {
    std::lock_guard<std::mutex> lock(g_exeMutex);
    return g_exe;
}

uint64_t workerMemoryLimit(uint64_t available) {
    const uint64_t keep = std::clamp<uint64_t>(available / 5, 512 * kMB, 3072 * kMB);   // for the editor and the rest of the system
    return std::max<uint64_t>(available > keep ? available - keep : 0, 256 * kMB);
}

std::string workerCrashText(uint32_t exitCode, const std::string& stage) {
    const std::string at = stage.empty() ? std::string() : " (at \"" + stage + "\")";
    char code[16];
    std::snprintf(code, sizeof(code), "0x%08X", exitCode);
    switch (exitCode) {
        case 0xC0000017u:   // STATUS_NO_MEMORY
        case 0xC000012Du:   // STATUS_COMMITMENT_LIMIT
            return "not enough memory (RAM) to finish the export" + at + ": close other programs, or make the lightmaps coarser." + kUnaffected;
        case 0xC00000FDu: return "the export ran out of stack space" + at + "; this is a bug in the editor." + kUnaffected;
        case 0xC0000005u:
        case 0xC0000409u:
        case 0xC0000374u:
            return "the export process crashed" + at + ", code " + code + ". This is often the graphics driver running out of video memory: close games and other programs that use the graphics card, then try again." +
                   kUnaffected;
        default: return "the export process ended unexpectedly" + at + ", code " + code + "." + kUnaffected;
    }
}

#ifdef _WIN32

namespace {

struct Handle {
    HANDLE h = nullptr;
    Handle() = default;
    explicit Handle(HANDLE v) : h(v == INVALID_HANDLE_VALUE ? nullptr : v) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { close(); }
    void close() { if (h) CloseHandle(h); h = nullptr; }
};

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// The request file, removed when the export is over.
struct TempFile {
    fs::path path;
    ~TempFile() { std::error_code ec; if (!path.empty()) fs::remove(path, ec); }
};

core::ExportResult failed(const core::ExportRequest& request, std::string why) {
    core::ExportResult r;
    r.format = request.format;
    r.error = std::move(why);
    return r;
}

core::ExportResult runWorker(const fs::path& exe, const core::ExportRequest& request, const core::ProgressFn& progress, const std::function<bool()>& cancelled, uint64_t memoryLimit) {
    static std::atomic<unsigned> counter{0};
    TempFile file;
    file.path = fs::temp_directory_path() / ("mapeditor_export_" + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(counter++) + ".json");
    {
        std::ofstream out(file.path, std::ios::binary);
        out << requestJson(request);
        out.close();
        if (!out) return failed(request, "cannot write " + pathText(file.path));
    }

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    Handle readEnd, writeEnd;
    if (!CreatePipe(&readEnd.h, &writeEnd.h, &inherit, 0)) return failed(request, "cannot start the export process (no pipe)");
    SetHandleInformation(readEnd.h, HANDLE_FLAG_INHERIT, 0);
    Handle cancel(CreateEventW(&inherit, TRUE, FALSE, nullptr));
    Handle null(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr));
    if (!cancel.h || !null.h) return failed(request, "cannot start the export process (no event)");

    // The job ends the worker when the editor goes away, and stops it from taking the memory the editor needs to go on
    Handle job(CreateJobObjectW(nullptr, nullptr));
    if (!job.h) return failed(request, "cannot start the export process (no job)");
    if (!memoryLimit) {
        MEMORYSTATUSEX ms{};
        ms.dwLength = sizeof(ms);
        memoryLimit = workerMemoryLimit(GlobalMemoryStatusEx(&ms) ? ms.ullAvailPageFile : ~uint64_t(0) / 2);
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_JOB_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    limits.JobMemoryLimit = static_cast<SIZE_T>(memoryLimit);
    if (!SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return failed(request, "cannot start the export process (no memory limit)");

    // only these handles go to the worker
    HANDLE shared[] = {writeEnd.h, cancel.h, null.h};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> attributes(size);
    auto* list = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if (!InitializeProcThreadAttributeList(list, 1, 0, &size)) return failed(request, "cannot start the export process (no attribute list)");
    UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, shared, sizeof(shared), nullptr, nullptr);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdInput = null.h;
    si.StartupInfo.hStdOutput = writeEnd.h;
    si.StartupInfo.hStdError = null.h;
    si.lpAttributeList = list;
    std::wstring command = L"\"" + exe.wstring() + L"\" " + wide(kFlag) + L" \"" + file.path.wstring() + L"\" " + std::to_wstring(reinterpret_cast<uintptr_t>(cancel.h));
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(exe.wstring().c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED | CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                                        &si.StartupInfo, &pi);
    const DWORD startError = started ? 0 : GetLastError();
    DeleteProcThreadAttributeList(list);
    if (!started) return failed(request, "cannot start the export process " + pathText(exe) + " (error " + std::to_string(startError) + ")");
    Handle process(pi.hProcess), thread(pi.hThread);
    if (!AssignProcessToJobObject(job.h, process.h)) {
        const DWORD error = GetLastError();
        TerminateProcess(process.h, 1);
        return failed(request, "cannot start the export process (error " + std::to_string(error) + ")");
    }
    ResumeThread(thread.h);
    writeEnd.close();   // the worker's copy is the only one left

    core::ExportResult result = failed(request, {});
    bool haveResult = false;
    std::string buffer, stage;
    auto take = [&](const std::string& line) {
        if (line.rfind(kMark, 0) != 0) return;
        const json j = json::parse(line.substr(std::char_traits<char>::length(kMark)), nullptr, false);
        if (!j.is_object()) return;
        if (j.contains("stage")) {
            stage = j.value("stage", std::string());
            if (progress) progress(stage, j.value("fraction", 0.0));
        } else {
            result = resultFrom(j);
            haveResult = true;
        }
    };
    auto drain = [&] {
        for (DWORD waiting = 0; PeekNamedPipe(readEnd.h, nullptr, 0, nullptr, &waiting, nullptr) && waiting;) {
            char chunk[4096];
            DWORD got = 0;
            if (!ReadFile(readEnd.h, chunk, std::min<DWORD>(waiting, sizeof(chunk)), &got, nullptr) || !got) return;
            buffer.append(chunk, got);
            for (size_t end; (end = buffer.find('\n')) != std::string::npos; buffer.erase(0, end + 1)) take(buffer.substr(0, end));
        }
    };
    for (bool running = true; running;) {
        running = WaitForSingleObject(process.h, 20) == WAIT_TIMEOUT;
        drain();
        if (cancelled && cancelled()) SetEvent(cancel.h);
    }
    if (haveResult) return result;
    DWORD exitCode = 0;
    GetExitCodeProcess(process.h, &exitCode);
    if (cancelled && cancelled()) result.cancelled = true;
    result.error = workerCrashText(exitCode, stage);
    return result;
}

} // namespace

core::ExportResult runInWorker(const fs::path& exe, const core::ExportRequest& request, const core::ProgressFn& progress, const std::function<bool()>& cancelled, uint64_t memoryLimit) {
    try {
        return runWorker(exe, request, progress, cancelled, memoryLimit);
    } catch (const std::bad_alloc&) {
        return failed(request, std::string("not enough memory (RAM) to start the export.") + kUnaffected);
    } catch (const std::exception& e) {
        return failed(request, e.what());
    }
}

bool exportWorkerMain(int argc, char** argv, int& exitCode) {
    if (argc < 4 || std::string(argv[1]) != kFlag) return false;
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);   // a crash is reported by the editor, not by a dialog of this hidden process
    _set_abort_behavior(0, _WRITE_ABORT_MSG);
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    const HANDLE cancel = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(std::strtoull(argv[3], nullptr, 10)));
    std::mutex m;   // progress comes from helper threads too
    auto send = [&](const json& j) {
        const std::string line = std::string("\n") + kMark + j.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
        std::lock_guard<std::mutex> lock(m);
        DWORD written = 0;
        WriteFile(out, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    };
    core::ExportResult r;
    std::string stage;
    int percent = -1;
    std::mutex progressMutex;
    try {
        // the path as Windows has it: argv is in the system's code page
        int count = 0;
        fs::path file;
        if (LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &count)) {
            if (count > 2) file = wargv[2];
            LocalFree(wargv);
        }
        core::ExportRequest request;
        {
            std::ifstream in(file, std::ios::binary);
            if (!in) throw std::runtime_error("cannot read the export request");
            request = requestFrom(json::parse(in));
        }
        r = core::exporterFor(request.format).run(
            request,
            [&](const std::string& s, double f) {
                if (s == "done") return;   // reported on failure too: `stage` stays the one that failed
                {   // some stages report thousands of steps
                    std::lock_guard<std::mutex> lock(progressMutex);
                    const int p = static_cast<int>(f * 100);
                    if (s == stage && p == percent) return;
                    stage = s;
                    percent = p;
                }
                send({{"stage", s}, {"fraction", f}});
            },
            [&] { return WaitForSingleObject(cancel, 0) == WAIT_OBJECT_0; });
    } catch (const std::exception& e) {
        r.ok = false;
        r.error = e.what();
    }
    if (!r.ok && !r.cancelled && (r.error == std::bad_alloc().what() || r.error == std::bad_array_new_length().what())) r.error = workerCrashText(0xC0000017u, stage);
    send(r.toJson());
    exitCode = r.ok ? 0 : 1;
    return true;
}

#else

core::ExportResult runInWorker(const fs::path&, const core::ExportRequest& request, const core::ProgressFn& progress, const std::function<bool()>& cancelled, uint64_t) {
    return core::exporterFor(request.format).run(request, progress, cancelled);
}
bool exportWorkerMain(int, char**, int&) { return false; }

#endif

} // namespace native::exporting
