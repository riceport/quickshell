#include "linuxprofile.hpp"

#include <algorithm>
#include <cstddef>

#include <qbytearray.h>
#include <qcryptographichash.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qstandardpaths.h>
#include <qt_windows.h>
#include <winioctl.h>

namespace qs {

namespace {

QString openedDirectoryPath(const std::wstring& path) {
	auto* handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
	                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	if (handle == INVALID_HANDLE_VALUE) return {};
	const auto size = GetFinalPathNameByHandleW(handle, nullptr, 0, FILE_NAME_NORMALIZED);
	std::wstring resolved(size, L'\0');
	const auto length = size == 0 ? 0
	                              : GetFinalPathNameByHandleW(handle, resolved.data(), size, FILE_NAME_NORMALIZED);
	CloseHandle(handle);
	return length != 0 && length < size ? QString::fromWCharArray(resolved.data(), length) : QString();
}

bool junction(const QString& path, const QString& target) {
	const auto name = QDir::toNativeSeparators(path).toStdWString();
	const auto printed = QDir::toNativeSeparators(QFileInfo(target).absoluteFilePath()).toStdWString();
	if (printed.size() < 3 || printed[1] != L':') return false;
	const auto matchesTarget = [&] {
		const auto existing = openedDirectoryPath(name);
		return !existing.isEmpty() && existing.compare(openedDirectoryPath(printed), Qt::CaseInsensitive) == 0;
	};
	if (GetFileAttributesW(name.c_str()) != INVALID_FILE_ATTRIBUTES) return matchesTarget();
	if (!QDir().mkpath(QFileInfo(path).absolutePath())) return false;
	const auto substitute = L"\\??\\" + printed;
	const auto substituteBytes = substitute.size() * sizeof(wchar_t);
	const auto printedBytes = printed.size() * sizeof(wchar_t);
	const auto printOffset = substituteBytes + sizeof(wchar_t);
	const auto size = printOffset + printedBytes + sizeof(wchar_t);
	if (size > MAXIMUM_REPARSE_DATA_BUFFER_SIZE - 16) return false;

	struct MountPoint {
		DWORD tag;
		WORD length;
		WORD reserved;
		WORD substituteOffset;
		WORD substituteLength;
		WORD printOffset;
		WORD printLength;
		wchar_t names[(MAXIMUM_REPARSE_DATA_BUFFER_SIZE - 16) / sizeof(wchar_t)];
	};
	MountPoint data {};
	data.tag = IO_REPARSE_TAG_MOUNT_POINT;
	data.length = static_cast<WORD>(8 + size);
	data.substituteLength = static_cast<WORD>(substituteBytes);
	data.printOffset = static_cast<WORD>(printOffset);
	data.printLength = static_cast<WORD>(printedBytes);
	std::copy(substitute.begin(), substitute.end(), data.names);
	std::copy(printed.begin(), printed.end(), data.names + substitute.size() + 1);

	if (!CreateDirectoryW(name.c_str(), nullptr)) {
		return matchesTarget();
	}
	auto* handle = CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
	                           FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
	bool created = false;
	if (handle != INVALID_HANDLE_VALUE) {
		DWORD returned = 0;
		created = DeviceIoControl(handle, FSCTL_SET_REPARSE_POINT, &data,
		                          static_cast<DWORD>(offsetof(MountPoint, names) + size),
		                          nullptr, 0, &returned, nullptr) != FALSE;
		CloseHandle(handle);
	}
	if (!created) RemoveDirectoryW(name.c_str());
	return created;
}

void writeDefault(const QString& path, const QByteArray& data) {
	QFile file(path);
	if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) file.write(data);
}

QByteArray tomlPath(const QString& path) {
	QJsonArray array {path};
	auto json = QJsonDocument(array).toJson(QJsonDocument::Compact);
	return json.mid(1, json.size() - 2);
}

void prepareMatugen(const QDir& config, const QDir& state) {
	const auto directory = QDir(config.filePath(QStringLiteral("matugen")));
	const auto palette = directory.filePath(QStringLiteral("riceport-colors.json"));
	if (!QDir().mkpath(directory.path())) return;
	QJsonObject colors;
	const auto roles = QByteArray(
	    "background error error_container inverse_on_surface inverse_primary inverse_surface on_background on_error "
	    "on_error_container on_primary on_primary_container on_primary_fixed on_primary_fixed_variant on_secondary "
	    "on_secondary_container on_secondary_fixed on_secondary_fixed_variant on_surface on_surface_variant on_tertiary "
	    "on_tertiary_container on_tertiary_fixed on_tertiary_fixed_variant outline outline_variant primary primary_container "
	    "primary_fixed primary_fixed_dim scrim secondary secondary_container secondary_fixed secondary_fixed_dim shadow surface "
	    "surface_bright surface_container surface_container_high surface_container_highest surface_container_low "
	    "surface_container_lowest surface_dim surface_tint surface_variant tertiary tertiary_container tertiary_fixed tertiary_fixed_dim"
	);
	for (const auto& role: roles.split(' ')) {
		colors.insert(QString::fromLatin1(role), QString::fromLatin1("{{ colors." + role + ".default.hex }}"));
	}
	writeDefault(palette, QJsonDocument(colors).toJson());
	writeDefault(directory.filePath(QStringLiteral("config.toml")),
	             "[config]\n\n[config.wallpaper]\nset = false\ncommand = \"\"\n\n[templates.quickshell]\ninput_path = " + tomlPath(palette)
	                 + "\noutput_path = " + tomlPath(state.filePath(QStringLiteral("user/generated/colors.json"))) + "\n");
}

}

QHash<QString, QString> linuxProfilePaths(const QString& root, const QString& configPath) {
	QHash<QString, QString> paths;
	const QDir xdg(root + QStringLiteral("/riceport/xdg"));
	const QDir state(QStandardPaths::writableLocation(QStandardPaths::StateLocation));
	const QDir cache(QStandardPaths::writableLocation(QStandardPaths::CacheLocation));
	const QDir config(QStandardPaths::writableLocation(QStandardPaths::ConfigLocation));
	const auto stateHome = xdg.filePath(QStringLiteral("state"));
	const auto cacheHome = xdg.filePath(QStringLiteral("cache"));

	if (QDir().mkpath(state.filePath(QStringLiteral("user/generated")))
	    && junction(stateHome + QStringLiteral("/quickshell"), state.path())) {
		paths.insert(QStringLiteral("XDG_STATE_HOME"), stateHome);
	}
	if (QDir().mkpath(cache.path()) && junction(cacheHome + QStringLiteral("/quickshell"), cache.path())) {
		paths.insert(QStringLiteral("XDG_CACHE_HOME"), cacheHome);
	}
	if (configPath.isEmpty()) return paths;

	const auto id = QCryptographicHash::hash(configPath.toUtf8(), QCryptographicHash::Sha256).toHex().first(20);
	const QDir configHome(xdg.filePath(QStringLiteral("config/") + QString::fromLatin1(id)));
	const auto shell = QFileInfo(configPath).absolutePath();
	if (!junction(configHome.filePath(QStringLiteral("quickshell/ii")), shell)) return paths;
	for (const auto& name: {QStringLiteral("illogical-impulse"), QStringLiteral("matugen"), QStringLiteral("hypr")}) {
		const auto target = config.filePath(name);
		if (!QDir().mkpath(target) || !junction(configHome.filePath(name), target)) return paths;
	}
	QDir().mkpath(config.filePath(QStringLiteral("hypr/custom/scripts")));
	prepareMatugen(config, state);
	paths.insert(QStringLiteral("XDG_CONFIG_HOME"), configHome.path());
	return paths;
}

}
