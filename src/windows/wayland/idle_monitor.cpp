#include "idle_monitor.hpp"

#include <algorithm>
#include <cmath>

#include <qtypes.h>
#include <windows.h>
#include <powerbase.h>

namespace qs::windows::wayland {

namespace {

constexpr int IDLE_POLL_MS = 200;
constexpr int MAX_WAIT_MS = 1000;
constexpr int MIN_WAIT_MS = 50;

quint32 lastInputTick() {
	LASTINPUTINFO info {.cbSize = sizeof(LASTINPUTINFO), .dwTime = 0};
	if (!GetLastInputInfo(&info)) return GetTickCount();
	return info.dwTime;
}

bool displayRequired() {
	EXECUTION_STATE state = 0;
	if (CallNtPowerInformation(SystemExecutionState, nullptr, 0, &state, sizeof(state)) != 0) return false;
	return (state & ES_DISPLAY_REQUIRED) != 0;
}

} // namespace

IdleMonitor::IdleMonitor(QObject* parent): QObject(parent) {
	this->timer.setSingleShot(true);
	QObject::connect(&this->timer, &QTimer::timeout, this, &IdleMonitor::check);
	QObject::connect(this, &IdleMonitor::enabledChanged, this, &IdleMonitor::restart);
	QObject::connect(this, &IdleMonitor::timeoutChanged, this, &IdleMonitor::restart);
	QObject::connect(this, &IdleMonitor::respectInhibitorsChanged, this, &IdleMonitor::restart);
	this->activityTick = lastInputTick();
	QTimer::singleShot(0, this, &IdleMonitor::restart);
}

void IdleMonitor::restart() {
	this->activityTick = lastInputTick();
	this->bIsIdle = false;
	this->check();
}

void IdleMonitor::check() {
	if (!this->bEnabled.value()) {
		this->timer.stop();
		this->bIsIdle = false;
		return;
	}

	const auto now = GetTickCount();
	const auto input = lastInputTick();
	if (static_cast<qint32>(input - this->activityTick) > 0) {
		this->activityTick = input;
		this->bIsIdle = false;
	}

	if (this->bIsIdle.value()) {
		this->timer.start(IDLE_POLL_MS);
		return;
	}

	if (this->bRespectInhibitors.value() && displayRequired()) {
		this->activityTick = now;
		this->timer.start(MAX_WAIT_MS);
		return;
	}

	const auto timeoutMs = static_cast<qint64>(std::llround(std::max(0.0, this->bTimeout.value()) * 1000.0));
	const auto idleMs = static_cast<qint64>(now - this->activityTick);
	if (idleMs >= timeoutMs) {
		this->bIsIdle = true;
		this->timer.start(IDLE_POLL_MS);
		return;
	}

	this->timer.start(static_cast<int>(std::clamp<qint64>(timeoutMs - idleMs, MIN_WAIT_MS, MAX_WAIT_MS)));
}

} // namespace qs::windows::wayland
