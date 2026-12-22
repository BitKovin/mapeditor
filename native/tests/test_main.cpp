// native_tests entry point: doctest plus one QApplication (offscreen platform unless QT_QPA_PLATFORM is set) so UI tests can
// create real widgets without a visible window.
#ifdef NATIVE_TEST_WORKER   // native_tests; native_graph_tests is built without the exporter
#include <string>

#include "exporting/export_worker_main.h"
#endif

#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <QApplication>
#include <QtGlobal>

#ifdef NATIVE_TEST_WORKER
namespace {
// What a compile must not do to the editor: test_exporting.cpp asks a worker to die like this.
#pragma warning(push)
#pragma warning(disable : 4717)
int overflowTheStack(volatile int depth) {
    volatile char frame[4096];
    frame[0] = static_cast<char>(depth);
    return overflowTheStack(depth + 1) + frame[0];
}
#pragma warning(pop)
} // namespace
#endif

int main(int argc, char** argv) {
#ifdef NATIVE_TEST_WORKER
    int workerExit = 0;
    if (argc > 1 && std::string(argv[1]) == "--export-worker") {
        const QByteArray die = qgetenv("NATIVE_TEST_WORKER_DIES");
        if (die == "stack") return overflowTheStack(0);
        if (die == "driver") *reinterpret_cast<volatile int*>(static_cast<uintptr_t>(8)) = 1;
    }
    if (native::exporting::exportWorkerMain(argc, argv, workerExit)) return workerExit;   // the export worker tests start this program again
#endif
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication qtApp(argc, argv);
    doctest::Context ctx;
    ctx.applyCommandLine(argc, argv);
    return ctx.run();
}
