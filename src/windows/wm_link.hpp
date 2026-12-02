#pragma once

#include <functional>

#include <qbytearray.h>
#include <qobject.h>
#include <qstring.h>

namespace qs::windows {

class WmLink: public QObject {
	Q_OBJECT;

public:
	static WmLink* instance();

	void start();
	void setRequestHandler(std::function<QByteArray(const QString&)> handler);

private:
	QByteArray answer(const QString& request);
	std::function<QByteArray(const QString&)> handler;

	WmLink() = default;
	void run();
};

} // namespace qs::windows
