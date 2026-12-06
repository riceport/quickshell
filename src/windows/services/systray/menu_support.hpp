#pragma once

#include <qt_windows.h>

namespace qs::windows::services::systray {

[[nodiscard]] bool parkHookLoadedIn(DWORD pid);

} // namespace qs::windows::services::systray