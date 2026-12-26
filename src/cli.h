#pragma once

#include <QStringList>

// The commands that need no window, for scripts and agents.
namespace Cli {

// Whether these arguments (without the program's name) are one of them.
bool handles(const QStringList &arguments);
// Runs it with a QGuiApplication up, and returns the exit code.
int run(const QStringList &arguments);

} // namespace Cli
