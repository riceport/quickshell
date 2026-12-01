#include "wm_link.hpp"

#include <windows.h>
#include <sddl.h>

#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <qbytearray.h>
#include <qmetaobject.h>
#include <qobject.h>
#include <qstring.h>

namespace qs::hyprland::ipc {

namespace {

constexpr size_t MAX_QUEUED_EVENTS = 4096;
constexpr DWORD RECONNECT_MS = 2000;

std::mutex queueMutex;
std::condition_variable queueReady;
std::deque<QByteArray> queue;
bool connected = false;
bool broken = false;

std::wstring pipeBase() {
	std::wstring sid = L"unknown";
	HANDLE token = nullptr;
	if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
		DWORD size = 0;
		GetTokenInformation(token, TokenUser, nullptr, 0, &size);
		std::vector<BYTE> buffer(size);
		LPWSTR text = nullptr;
		if (size != 0 && GetTokenInformation(token, TokenUser, buffer.data(), size, &size)
		    && ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid, &text))
		{
			sid = text;
			LocalFree(text);
		}
		CloseHandle(token);
	}
	DWORD session = 0;
	ProcessIdToSessionId(GetCurrentProcessId(), &session);
	return L"\\\\.\\pipe\\riceport-wm." + sid + L"." + std::to_wstring(session);
}

bool writeAll(HANDLE pipe, const QByteArray& data) {
	qsizetype offset = 0;
	while (offset < data.size()) {
		DWORD written = 0;
		if (!WriteFile(pipe, data.constData() + offset, static_cast<DWORD>(data.size() - offset), &written, nullptr))
			return false;
		offset += written;
	}
	return true;
}

void markBroken() {
	{
		std::lock_guard lock(queueMutex);
		broken = true;
	}
	queueReady.notify_all();
}

} // namespace

WmLink* WmLink::instance() {
	static auto* link = new WmLink();
	return link;
}

void WmLink::start() {
	static std::once_flag started;
	std::call_once(started, [this] { std::thread([this] { this->run(); }).detach(); });
}

void WmLink::publish(const QByteArray& name, const QByteArray& data) {
	auto line = QByteArray("E ") + name + ">>" + data;
	line.replace('\n', ' ');
	line.append('\n');
	{
		std::lock_guard lock(queueMutex);
		if (!connected || queue.size() >= MAX_QUEUED_EVENTS) return;
		queue.push_back(std::move(line));
	}
	queueReady.notify_one();
}

void WmLink::run() {
	const auto base = pipeBase();
	for (;;) {
		auto* output = CreateFileW((base + L".provider").c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (output == INVALID_HANDLE_VALUE) {
			Sleep(RECONNECT_MS);
			continue;
		}
		auto* input = CreateFileW((base + L".provider-in").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (input == INVALID_HANDLE_VALUE) {
			CloseHandle(output);
			Sleep(RECONNECT_MS);
			continue;
		}
		{
			std::lock_guard lock(queueMutex);
			connected = true;
			broken = false;
			queue.clear();
		}

		std::thread reader([this, input, output] {
			std::string buffer;
			char chunk[4096];
			DWORD read = 0;
			while (ReadFile(input, chunk, sizeof(chunk), &read, nullptr) && read > 0) {
				buffer.append(chunk, read);
				size_t newline = 0;
				while ((newline = buffer.find('\n')) != std::string::npos) {
					const auto line = buffer.substr(0, newline);
					buffer.erase(0, newline + 1);
					if (line.size() < 4 || line[0] != 'D' || line[1] != ' ') continue;
					const auto space = line.find(' ', 2);
					if (space == std::string::npos) continue;
					const auto id = QByteArray::fromStdString(line.substr(2, space - 2));
					const auto request = QString::fromStdString(line.substr(space + 1));
					QMetaObject::invokeMethod(this, [this, request] { emit this->dispatchRequested(request); }, Qt::QueuedConnection);
					{
						std::lock_guard lock(queueMutex);
						queue.push_back("R " + id + " ok\n");
					}
					queueReady.notify_one();
				}
			}
			markBroken();
		});

		for (;;) {
			std::unique_lock lock(queueMutex);
			queueReady.wait(lock, [] { return !queue.empty() || broken; });
			if (broken) break;
			auto line = std::move(queue.front());
			queue.pop_front();
			lock.unlock();
			if (!writeAll(output, line)) break;
		}

		{
			std::lock_guard lock(queueMutex);
			connected = false;
			queue.clear();
		}
		CloseHandle(output);
		CancelSynchronousIo(reader.native_handle());
		CloseHandle(input);
		reader.join();
		Sleep(RECONNECT_MS);
	}
}

} // namespace qs::hyprland::ipc
