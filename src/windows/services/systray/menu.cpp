#include "menu.hpp"

#include <string>

#include <qt_windows.h>

#include <qlogging.h>
#include <qloggingcategory.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qstring.h>

#include "../../../core/logcat.hpp"
#include "item.hpp"
#include "tray_menu_link.hpp"

namespace qs::windows::services::systray {

namespace {

QS_LOGGING_CATEGORY(logTrayMenu, "quickshell.windows.systray.menu", QtWarningMsg);

constexpr int REPORT_TIMEOUT_MS = 1500;
constexpr int MAX_DEPTH = 8;
constexpr const wchar_t* SINK_CLASS = L"RiceportTrayMenuSink";

} // namespace

QString cleanMenuText(const QString& text) {
	auto visible = text;
	auto tab = visible.indexOf(u'\t');
	if (tab != -1) visible.truncate(tab);

	QString clean;
	clean.reserve(visible.size());
	for (qsizetype i = 0; i < visible.size(); i++) {
		if (visible.at(i) != u'&') {
			clean.append(visible.at(i));
			continue;
		}
		if (i + 1 < visible.size() && visible.at(i + 1) == u'&') {
			clean.append(u'&');
			i++;
		}
	}
	return clean.trimmed();
}

QList<TrayMenuItemData> readMenuItems(HMENU menu) {
	QList<TrayMenuItemData> items;
	const auto count = GetMenuItemCount(menu);
	for (int i = 0; i < count; i++) {
		MENUITEMINFOW info {};
		info.cbSize = sizeof(info);
		info.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
		if (GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &info) == FALSE) continue;

		QString text;
		if (info.cch > 0) {
			std::wstring buffer(info.cch + 1, L'\0');
			info.dwTypeData = buffer.data();
			info.cch++;
			if (GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &info) != FALSE) {
				text = QString::fromWCharArray(buffer.c_str());
			}
		}

		items.append(TrayMenuItemData {
		    .text = cleanMenuText(text),
		    .separator = (info.fType & MFT_SEPARATOR) != 0,
		    .enabled = (info.fState & MFS_DISABLED) == 0,
		    .radio = (info.fType & MFT_RADIOCHECK) != 0,
		    .checked = (info.fState & MFS_CHECKED) != 0,
		    .id = info.wID,
		    .submenu = info.hSubMenu,
		});
	}
	return items;
}

TrayMenuEntry::TrayMenuEntry(
    TrayMenu* owner,
    QObject* parent,
    HMENU parentMenu,
    int position,
    const TrayMenuItemData& data
)
    : menu::QsMenuEntry(parent)
    , owner(owner)
    , parentMenu(parentMenu)
    , position(position)
    , data(data) {
	QObject::connect(this, &menu::QsMenuEntry::triggered, this, [this]() {
		if (this->data.separator || !this->data.enabled || this->data.submenu != nullptr) return;
		this->owner->choose(this);
	});
}

menu::QsMenuButtonType::Enum TrayMenuEntry::buttonType() const {
	if (this->data.radio) return menu::QsMenuButtonType::RadioButton;
	if (this->data.checked) return menu::QsMenuButtonType::CheckBox;
	return menu::QsMenuButtonType::None;
}

Qt::CheckState TrayMenuEntry::checkState() const {
	return this->data.checked ? Qt::Checked : Qt::Unchecked;
}

ObjectModel<menu::QsMenuEntry>* TrayMenuEntry::children() {
	return reinterpret_cast<ObjectModel<menu::QsMenuEntry>*>(&this->mChildren); // NOLINT
}

void TrayMenuEntry::fill(HMENU menu, int depth) {
	if (menu == nullptr || depth > MAX_DEPTH) return;
	const auto items = readMenuItems(menu);
	for (qsizetype i = 0; i < items.size(); i++) {
		auto* entry = new TrayMenuEntry(this->owner, this, menu, static_cast<int>(i), items.at(i));
		if (items.at(i).submenu != nullptr) entry->fill(items.at(i).submenu, depth + 1);
		this->mChildren.insertObject(entry);
	}
}

TrayMenu::TrayMenu(SystemTrayItem* item): menu::QsMenuHandle(item), item(item) {
	this->timeout.setSingleShot(true);
	this->timeout.setInterval(REPORT_TIMEOUT_MS);
	QObject::connect(&this->timeout, &QTimer::timeout, this, &TrayMenu::onTimeout);
}

TrayMenu::~TrayMenu() {
	if (this->seq != 0) traymenu::answer(this->seq, nullptr, -1, 0);
	TrayMenuBridge::instance()->stopWaiting(this);
}

DWORD TrayMenu::ownerPid() const {
	DWORD pid = 0;
	GetWindowThreadProcessId(this->item->ownerWindow(), &pid);
	return pid;
}

menu::QsMenuEntry* TrayMenu::menu() { return this->root; }

void TrayMenu::refHandle() {
	this->refcount++;
	if (this->refcount == 1) this->request();
}

void TrayMenu::unrefHandle() {
	if (this->refcount == 0) return;
	this->refcount--;
	if (this->refcount != 0) return;
	if (!this->pendingChoice.isEmpty() && this->waiting) {
		this->clear();
		return;
	}
	this->pendingChoice.clear();
	this->finish();
	this->clear();
}

void TrayMenu::request() {
	if (this->waiting || this->seq != 0) return;
	if (!TrayMenuBridge::instance()->ready() || !traymenu::available()) {
		qCInfo(logTrayMenu) << "Tray menus can't be read: the park DLL isn't there";
		return;
	}

	const auto pid = this->ownerPid();
	if (pid == 0 || !this->item->hasCallback()) return;

	this->waiting = true;
	TrayMenuBridge::instance()->wait(this);
	traymenu::want(pid);
	this->item->requestMenu();
	this->timeout.start();
	qCDebug(logTrayMenu) << "Asked" << this->item->executable() << "for its menu";
}

void TrayMenu::onTimeout() {
	if (!this->waiting) return;
	this->waiting = false;
	this->pendingChoice.clear();
	TrayMenuBridge::instance()->stopWaiting(this);
	qCInfo(logTrayMenu) << this->item->executable() << "didn't hand over its menu in time";
}

void TrayMenu::onReport(LONG reportSeq, HMENU menu) {
	this->timeout.stop();
	this->waiting = false;

	if (this->refcount == 0 && this->pendingChoice.isEmpty()) {
		traymenu::answer(reportSeq, nullptr, -1, 0);
		return;
	}

	this->seq = reportSeq;
	this->clear();
	this->root = new TrayMenuEntry(this, this, nullptr, -1, TrayMenuItemData {});
	this->root->fill(menu, 0);
	qCDebug(logTrayMenu) << "Read" << this->root->children()->valueList().size() << "entries from"
	                     << this->item->executable();

	if (!this->pendingChoice.isEmpty()) {
		auto path = this->pendingChoice;
		this->pendingChoice.clear();
		TrayMenuEntry* entry = this->root;
		for (auto index: path) {
			auto list = entry->children()->valueList();
			if (index < 0 || index >= list.size()) {
				entry = nullptr;
				break;
			}
			entry = static_cast<TrayMenuEntry*>(list.at(index)); // NOLINT
		}
		if (entry != nullptr && entry != this->root) this->choose(entry);
		else this->finish();
	}

	if (this->refcount == 0) {
		this->finish();
		this->clear();
		return;
	}

	emit this->menuChanged();
}

void TrayMenu::choose(TrayMenuEntry* entry) {
	if (this->seq == 0) {
		QList<int> path;
		for (auto* at = entry; at != nullptr && at->position >= 0;
		     at = qobject_cast<TrayMenuEntry*>(at->parent()))
		{
			path.prepend(at->position);
		}
		this->pendingChoice = path;
		qCDebug(logTrayMenu) << "Menu of" << this->item->executable() << "is being asked again, choice"
		                     << entry->data.text << "waits for it";
		this->request();
		return;
	}

	const auto pid = this->ownerPid();
	if (pid != 0) AllowSetForegroundWindow(pid);
	traymenu::answer(this->seq, entry->parentMenu, entry->position, entry->data.id);
	qCDebug(logTrayMenu) << "Chose" << entry->data.text << "id" << entry->data.id << "position"
	                     << entry->position << "in" << this->item->executable() << "seq" << this->seq;
	this->seq = 0;
}

void TrayMenu::ownMenuShown() {
	qCInfo(logTrayMenu) << this->item->executable() << "draws its own menu, so dots get none from it";
	this->finish();
	this->item->markWithoutMenu();
}

void TrayMenu::finish() {
	this->timeout.stop();
	if (this->waiting) {
		this->waiting = false;
		TrayMenuBridge::instance()->stopWaiting(this);
	}
	if (this->seq != 0) {
		traymenu::answer(this->seq, nullptr, -1, 0);
		this->seq = 0;
	}
}

void TrayMenu::clear() {
	if (this->root == nullptr) return;
	auto* old = this->root;
	this->root = nullptr;
	emit this->menuChanged();
	old->deleteLater();
}

TrayMenuBridge* TrayMenuBridge::instance() {
	static auto* bridge = new TrayMenuBridge();
	return bridge;
}

TrayMenuBridge::TrayMenuBridge() {
	auto* instance = GetModuleHandleW(nullptr);
	WNDCLASSEXW windowClass {};
	windowClass.cbSize = sizeof(windowClass);
	windowClass.lpfnWndProc = &TrayMenuBridge::windowProc;
	windowClass.hInstance = instance;
	windowClass.lpszClassName = SINK_CLASS;
	RegisterClassExW(&windowClass);

	this->sink =
	    CreateWindowExW(0, SINK_CLASS, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, nullptr);
	if (this->sink == nullptr) {
		qCWarning(logTrayMenu) << "Could not create the tray menu window:" << GetLastError();
		return;
	}
	traymenu::setSink(this->sink);
	traymenu::setTrace(logTrayMenu().isDebugEnabled());
}

LRESULT CALLBACK TrayMenuBridge::windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
	if (msg == traymenu::reportMessage()) {
		instance()->onReport(static_cast<LONG>(wParam), reinterpret_cast<HMENU>(lParam)); // NOLINT
		return 0;
	}
	if (msg == traymenu::ownMenuMessage()) {
		instance()->onOwnMenu(static_cast<DWORD>(wParam));
		return 0;
	}
	return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void TrayMenuBridge::wait(TrayMenu* menu) {
	if (this->waiting != nullptr && this->waiting != menu) this->waiting->finish();
	this->waiting = menu;
}

void TrayMenuBridge::stopWaiting(TrayMenu* menu) {
	if (this->waiting == menu) this->waiting = nullptr;
}

void TrayMenuBridge::onOwnMenu(DWORD pid) {
	auto* target = this->waiting.data();
	if (target == nullptr || pid != target->ownerPid()) return;
	target->ownMenuShown();
}

void TrayMenuBridge::onReport(LONG reportSeq, HMENU menu) {
	traymenu::Report report;
	if (!traymenu::active(reportSeq, &report)) return;

	DWORD pid = 0;
	GetWindowThreadProcessId(report.owner, &pid);

	auto* target = this->waiting.data();
	this->waiting = nullptr;
	if (target == nullptr || pid != target->ownerPid()) {
		qCDebug(logTrayMenu) << "Nobody asked for the menu of process" << pid;
		traymenu::answer(reportSeq, nullptr, -1, 0);
		return;
	}
	target->onReport(reportSeq, menu);
}

} // namespace qs::windows::services::systray
