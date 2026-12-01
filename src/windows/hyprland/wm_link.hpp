#pragma once

#include <qbytearray.h>
#include <qobject.h>

namespace qs::hyprland::ipc {

class WmLink: public QObject {
	Q_OBJECT;

public:
	static WmLink* instance();

	void start();
	void publish(const QByteArray& name, const QByteArray& data);

signals:
	void dispatchRequested(const QString& request);

private:
	WmLink() = default;
	void run();
};

} // namespace qs::hyprland::ipc
