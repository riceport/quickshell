#pragma once

#include <functional>

#include <qbytearray.h>
#include <qobject.h>
#include <qstring.h>

namespace qs::hyprland::ipc {

class WmLink: public QObject {
	Q_OBJECT;

public:
	static WmLink* instance();

	void start();
	void publish(const QByteArray& name, const QByteArray& data);
	void setRequestHandler(std::function<QByteArray(const QString&)> handler);

private:
	QByteArray answer(const QString& request);
	std::function<QByteArray(const QString&)> handler;

	WmLink() = default;
	void run();
};

} // namespace qs::hyprland::ipc
