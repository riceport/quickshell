#pragma once

#include <functional>

#include <qt_windows.h>

#include <qlist.h>
#include <qobject.h>
#include <qstring.h>
#include <qtclasshelpermacros.h>
#include <qthread.h>

namespace qs::windows::services::systray {

struct OwnMenuItem {
	QString text;
	bool separator = false;
	bool enabled = true;
	bool checkable = false;
	bool radio = false;
	bool checked = false;
	bool branch = false;
	QList<OwnMenuItem> children;
};

class OwnMenuReader: public QObject {
	Q_OBJECT;

public:
	static OwnMenuReader* instance();
	~OwnMenuReader() override;
	Q_DISABLE_COPY_MOVE(OwnMenuReader);

	void read(HWND window, std::function<void(QList<OwnMenuItem>)> done);
	void choose(HWND window, const QList<int>& path, std::function<void(bool)> done);

private:
	explicit OwnMenuReader();

	QThread thread;
	QObject* worker = nullptr;
};

} // namespace qs::windows::services::systray
