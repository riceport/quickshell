#pragma once

#include <qt_windows.h>

#include <qlist.h>
#include <qnamespace.h>
#include <qobject.h>
#include <qpointer.h>
#include <qstring.h>
#include <qtclasshelpermacros.h>
#include <qtimer.h>
#include <qtypes.h>

#include "../../../core/model.hpp"
#include "../../../core/qsmenu.hpp"

namespace qs::windows::services::systray {

class SystemTrayItem;
class TrayMenu;
struct OwnMenuItem;

struct TrayMenuItemData {
	QString text;
	bool separator = false;
	bool enabled = true;
	bool radio = false;
	bool checked = false;
	bool checkable = false;
	UINT id = 0;
	HMENU submenu = nullptr;
};

[[nodiscard]] QString cleanMenuText(const QString& text);
[[nodiscard]] QList<TrayMenuItemData> readMenuItems(HMENU menu);

class TrayMenuEntry: public menu::QsMenuEntry {
	Q_OBJECT;

public:
	explicit TrayMenuEntry(TrayMenu* owner, QObject* parent, HMENU parentMenu, int position, const TrayMenuItemData& data);

	[[nodiscard]] bool isSeparator() const override { return this->data.separator; }
	[[nodiscard]] bool enabled() const override { return this->data.enabled; }
	[[nodiscard]] QString text() const override { return this->data.text; }
	[[nodiscard]] menu::QsMenuButtonType::Enum buttonType() const override;
	[[nodiscard]] Qt::CheckState checkState() const override;
	[[nodiscard]] bool hasChildren() const override { return !this->mChildren.valueList().isEmpty(); }
	[[nodiscard]] ObjectModel<menu::QsMenuEntry>* children() override;

	void fill(HMENU menu, int depth);
	void fill(const QList<OwnMenuItem>& items);

	TrayMenu* owner;
	HMENU parentMenu;
	int position;
	TrayMenuItemData data;

private:
	ObjectModel<TrayMenuEntry> mChildren {this};
};

class TrayMenu: public menu::QsMenuHandle {
	Q_OBJECT;

public:
	explicit TrayMenu(SystemTrayItem* item);
	~TrayMenu() override;
	Q_DISABLE_COPY_MOVE(TrayMenu);

	void refHandle() override;
	void unrefHandle() override;
	[[nodiscard]] menu::QsMenuEntry* menu() override;

	[[nodiscard]] DWORD ownerPid() const;
	void onReport(LONG reportSeq, HMENU menu);
	void choose(TrayMenuEntry* entry);
	void finish();
	void ownMenuShown(HWND window);
	[[nodiscard]] bool inFamily(DWORD pid) const { return this->family.contains(pid); }

private:
	void request();
	void clear();
	void onTimeout();
	void onOwnMenuRead(const QList<OwnMenuItem>& items);
	void chooseOwn(const QList<int>& path);
	void closeOwnMenu();
	void applyPendingChoice();

	SystemTrayItem* item;
	quint32 refcount = 0;
	LONG seq = 0;
	bool waiting = false;
	TrayMenuEntry* root = nullptr;
	QList<int> pendingChoice;
	QTimer timeout;
	int attempts = 0;
	QList<DWORD> family;
	HWND ownWindow = nullptr;
	quint64 ownToken = 0;
	bool ownBusy = false;
};

class TrayMenuBridge: public QObject {
	Q_OBJECT;

public:
	static TrayMenuBridge* instance();

	[[nodiscard]] bool ready() const { return this->sink != nullptr; }
	void wait(TrayMenu* menu);
	void stopWaiting(TrayMenu* menu);

private:
	explicit TrayMenuBridge();
	static LRESULT CALLBACK windowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
	void onReport(LONG seq, HMENU menu);
	void onOwnMenu(DWORD pid, HWND window);

	HWND sink = nullptr;
	QPointer<TrayMenu> waiting;
};

} // namespace qs::windows::services::systray
