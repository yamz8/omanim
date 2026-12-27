#include "quit.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QSocketNotifier>
#include <csignal>
#include <fcntl.h>
#include <unistd.h>

namespace {

int ends[2] = {-1, -1};

// Hardly anything may be called from a signal handler, but write() may, and
// the event loop takes it from there.
void wake(int) {
    const char byte = 1;
    [[maybe_unused]] const auto written = write(ends[1], &byte, 1);
}

} // namespace

void quitOnSignals(QEventLoop *loop) {
    // Closed in the Typst processes this app starts.
    if (pipe2(ends, O_CLOEXEC | O_NONBLOCK) != 0)
        return;
    QObject *context = loop ? static_cast<QObject *>(loop) : qApp;
    auto *notifier = new QSocketNotifier(ends[0], QSocketNotifier::Read, context);
    QObject::connect(notifier, &QSocketNotifier::activated, context, [loop] {
        char byte;
        while (read(ends[0], &byte, 1) > 0) {
        }
        // A command-line render runs its own loop without calling app.exec().
        if (loop)
            loop->quit();
        else
            QCoreApplication::quit();
    });
    struct sigaction action = {};
    action.sa_handler = wake;
    action.sa_flags = SA_RESTART;
    for (const int signal : {SIGTERM, SIGHUP, SIGINT})
        sigaction(signal, &action, nullptr);
}
