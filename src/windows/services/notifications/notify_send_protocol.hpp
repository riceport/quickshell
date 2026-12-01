#pragma once

namespace qs::windows::services::notifications {

inline constexpr wchar_t NOTIFICATION_BUS_CLASS[] = L"QuickshellNotificationBus";
inline constexpr unsigned long NOTIFY_SEND_MAGIC = 0x514e5331;

struct NotifySendOption {
	char shortName;
	const char* longName;
	bool takesValue;
};

inline constexpr NotifySendOption NOTIFY_SEND_OPTIONS[] = {
    {'u', "urgency",     true },
    {'t', "expire-time", true },
    {'a', "app-name",    true },
    {'i', "icon",        true },
    {'c', "category",    true },
    {'h', "hint",        true },
    {'A', "action",      true },
    {'r', "replace-id",  true },
    {'e', "transient",   false},
    {'p', "print-id",    false},
    {'w', "wait",        false},
};

}
