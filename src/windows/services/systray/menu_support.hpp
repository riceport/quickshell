#pragma once

#include <qt_windows.h>

#include <qstring.h>

namespace qs::windows::services::systray {

[[nodiscard]] bool importsWindowsMenus(const QString& exePath);
[[nodiscard]] bool isElectronApp(const QString& exePath);
[[nodiscard]] bool parkHookLoadedIn(DWORD pid);
[[nodiscard]] bool knownWithoutMenu(const QString& exePath);
void rememberWithoutMenu(const QString& exePath);

} // namespace qs::windows::services::systray
