#pragma once

#include <vector>

#include <qt_windows.h>
#include <physicalmonitorenumerationapi.h>

namespace qs::windows::sys {

struct PhysicalMonitors {
	explicit PhysicalMonitors(HMONITOR monitor) {
		if (monitor == nullptr) {
			this->error = ERROR_INVALID_HANDLE;
			return;
		}
		DWORD count = 0;
		if (!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &count)) {
			this->error = GetLastError();
			return;
		}
		if (count == 0) {
			this->error = ERROR_NOT_FOUND;
			return;
		}
		this->monitors.resize(count);
		if (!GetPhysicalMonitorsFromHMONITOR(monitor, count, this->monitors.data())) {
			this->error = GetLastError();
			this->monitors.clear();
		}
	}

	~PhysicalMonitors() {
		if (!this->monitors.empty()) {
			DestroyPhysicalMonitors(static_cast<DWORD>(this->monitors.size()), this->monitors.data());
		}
	}

	PhysicalMonitors(const PhysicalMonitors&) = delete;
	PhysicalMonitors& operator=(const PhysicalMonitors&) = delete;

	std::vector<PHYSICAL_MONITOR> monitors;
	DWORD error = ERROR_SUCCESS;
};

}
