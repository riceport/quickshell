#include "browser_policies.hpp"

#include <array>
#include <string>
#include <vector>

#include <qcoreapplication.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qfilesystemwatcher.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qlogging.h>
#include <qloggingcategory.h>
#include <qmap.h>
#include <qobject.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qt_windows.h>
#include <qtimer.h>

#include "runtime.hpp"

namespace qs::windows {

namespace {
Q_LOGGING_CATEGORY(logBrowserPolicies, "quickshell.windows.browserpolicies", QtWarningMsg);

constexpr auto BOOKKEEPING_KEY = L"Software\\Riceport\\BrowserPolicies";

struct Browser {
	const char* linuxDir;
	const wchar_t* policyKey;
	const char* executable;
};

constexpr std::array BROWSERS {
    Browser {"etc/chromium/policies/managed", L"Software\\Policies\\Chromium", "Chromium/Application/chrome.exe"},
    Browser {"etc/brave/policies/managed", L"Software\\Policies\\BraveSoftware\\Brave", "BraveSoftware/Brave-Browser/Application/brave.exe"},
    Browser {"etc/opt/chrome/policies/managed", L"Software\\Policies\\Google\\Chrome", "Google/Chrome/Application/chrome.exe"},
};

bool installed(const Browser& browser) {
	for (const auto* base: {"ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"}) {
		const auto dir = qEnvironmentVariable(base);
		if (!dir.isEmpty() && QFileInfo::exists(QDir::fromNativeSeparators(dir) + u'/' + QString::fromLatin1(browser.executable))) {
			return true;
		}
	}
	return false;
}

QString policyDir(const Browser& browser) {
	return riceport::runtime::linuxRoot() + u'/' + QString::fromLatin1(browser.linuxDir);
}

QMap<QString, QJsonValue> readPolicies(const QString& dir) {
	QMap<QString, QJsonValue> policies;
	auto files = QDir(dir).entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
	for (const auto& name: files) {
		QFile file(QDir(dir).filePath(name));
		if (!file.open(QIODevice::ReadOnly)) continue;
		const auto document = QJsonDocument::fromJson(file.readAll());
		if (!document.isObject()) {
			qCWarning(logBrowserPolicies) << "Ignoring policy file that is not a JSON object:" << file.fileName();
			continue;
		}
		const auto object = document.object();
		for (auto it = object.begin(); it != object.end(); ++it) policies.insert(it.key(), it.value());
	}
	return policies;
}

std::wstring wide(const QString& text) { return text.toStdWString(); }

void writeString(HKEY key, const QString& name, const QString& value) {
	const auto data = wide(value);
	RegSetValueExW(key, wide(name).c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(data.c_str()),
	               static_cast<DWORD>((data.size() + 1) * sizeof(wchar_t)));
}

void writeDword(HKEY key, const QString& name, DWORD value) {
	RegSetValueExW(key, wide(name).c_str(), 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value));
}

QStringList readBookkeeping(const wchar_t* policyKey) {
	HKEY key = nullptr;
	if (RegOpenKeyExW(HKEY_CURRENT_USER, BOOKKEEPING_KEY, 0, KEY_READ, &key) != ERROR_SUCCESS) return {};
	DWORD type = 0;
	DWORD size = 0;
	QStringList names;
	if (RegQueryValueExW(key, policyKey, nullptr, &type, nullptr, &size) == ERROR_SUCCESS && type == REG_MULTI_SZ && size > 0) {
		std::vector<wchar_t> data(size / sizeof(wchar_t) + 2, L'\0');
		if (RegQueryValueExW(key, policyKey, nullptr, nullptr, reinterpret_cast<BYTE*>(data.data()), &size) == ERROR_SUCCESS) {
			for (const auto* entry = data.data(); *entry != L'\0'; entry += wcslen(entry) + 1) {
				names.append(QString::fromWCharArray(entry));
			}
		}
	}
	RegCloseKey(key);
	return names;
}

void writeBookkeeping(const wchar_t* policyKey, const QStringList& names) {
	HKEY key = nullptr;
	if (RegCreateKeyExW(HKEY_CURRENT_USER, BOOKKEEPING_KEY, 0, nullptr, 0, KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
		return;
	}
	if (names.isEmpty()) {
		RegDeleteValueW(key, policyKey);
	} else {
		std::wstring data;
		for (const auto& name: names) data += wide(name) + L'\0';
		data += L'\0';
		RegSetValueExW(key, policyKey, 0, REG_MULTI_SZ, reinterpret_cast<const BYTE*>(data.c_str()),
		               static_cast<DWORD>(data.size() * sizeof(wchar_t)));
	}
	RegCloseKey(key);
}

void removeEntry(HKEY key, const QString& entry) {
	if (entry.startsWith(u'/')) RegDeleteTreeW(key, wide(entry.mid(1)).c_str());
	else RegDeleteValueW(key, wide(entry).c_str());
}

QString writeEntry(HKEY key, const QString& name, const QJsonValue& value) {
	if (value.isArray()) {
		RegDeleteTreeW(key, wide(name).c_str());
		HKEY list = nullptr;
		if (RegCreateKeyExW(key, wide(name).c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &list, nullptr) != ERROR_SUCCESS) return {};
		auto index = 1;
		for (const auto& item: value.toArray()) {
			const auto itemName = QString::number(index++);
			if (item.isString()) writeString(list, itemName, item.toString());
			else writeString(list, itemName, QString::fromUtf8(QJsonDocument(item.toObject()).toJson(QJsonDocument::Compact)));
		}
		RegCloseKey(list);
		return u'/' + name;
	}
	RegDeleteTreeW(key, wide(name).c_str());
	if (value.isBool()) writeDword(key, name, value.toBool() ? 1 : 0);
	else if (value.isDouble()) writeDword(key, name, static_cast<DWORD>(value.toInteger()));
	else if (value.isString()) writeString(key, name, value.toString());
	else if (value.isObject()) writeString(key, name, QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact)));
	else return {};
	return name;
}

void sync(const Browser& browser) {
	const auto previous = readBookkeeping(browser.policyKey);
	const auto policies = installed(browser) ? readPolicies(policyDir(browser)) : QMap<QString, QJsonValue>();
	if (policies.isEmpty() && previous.isEmpty()) return;

	HKEY key = nullptr;
	if (RegCreateKeyExW(HKEY_CURRENT_USER, browser.policyKey, 0, nullptr, 0, KEY_READ | KEY_WRITE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
		qCWarning(logBrowserPolicies) << "Could not open the policy key for" << browser.linuxDir;
		return;
	}
	QStringList written;
	for (auto it = policies.cbegin(); it != policies.cend(); ++it) {
		const auto entry = writeEntry(key, it.key(), it.value());
		if (!entry.isEmpty()) written.append(entry);
	}
	for (const auto& entry: previous) {
		if (!written.contains(entry)) removeEntry(key, entry);
	}
	RegCloseKey(key);
	writeBookkeeping(browser.policyKey, written);
}

class BrowserPolicies: public QObject {
public:
	BrowserPolicies(): QObject(QCoreApplication::instance()) {
		this->debounce.setSingleShot(true);
		this->debounce.setInterval(300);
		QObject::connect(&this->debounce, &QTimer::timeout, this, [this] { this->apply(); });
		QObject::connect(&this->watcher, &QFileSystemWatcher::fileChanged, this, [this] { this->schedule(); });
		QObject::connect(&this->watcher, &QFileSystemWatcher::directoryChanged, this, [this] { this->schedule(); });
		for (const auto& browser: BROWSERS) {
			if (installed(browser)) QDir().mkpath(policyDir(browser));
		}
		this->rewatch();
		this->debounce.start();
	}

private:
	void schedule() {
		this->rewatch();
		this->debounce.start();
	}

	void rewatch() {
		for (const auto& browser: BROWSERS) {
			const auto dir = policyDir(browser);
			if (!QFileInfo(dir).isDir()) continue;
			if (!this->watcher.directories().contains(dir)) this->watcher.addPath(dir);
			for (const auto& name: QDir(dir).entryList({QStringLiteral("*.json")}, QDir::Files)) {
				const auto file = QDir(dir).filePath(name);
				if (!this->watcher.files().contains(file)) this->watcher.addPath(file);
			}
		}
	}

	void apply() {
		for (const auto& browser: BROWSERS) sync(browser);
	}

	QFileSystemWatcher watcher;
	QTimer debounce;
};

} // namespace

void startBrowserPolicies() {
	static auto* policies = new BrowserPolicies();
	Q_UNUSED(policies);
}

} // namespace qs::windows
