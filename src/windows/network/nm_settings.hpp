#pragma once

#include <qobject.h>
#include <qqmlintegration.h>
#include <qstring.h>
#include <qtmetamacros.h>
#include <qvariant.h>

namespace qs::network {

///! A NetworkManager connection settings profile.
class NMSettings: public QObject {
	Q_OBJECT;
	QML_ELEMENT;
	QML_UNCREATABLE("");
	Q_PROPERTY(QString id READ id CONSTANT);
	Q_PROPERTY(QString uuid READ uuid CONSTANT);

public:
	explicit NMSettings(QObject* parent = nullptr): QObject(parent) {}

	Q_INVOKABLE void clearSecrets() {}
	Q_INVOKABLE void forget() {}
	Q_INVOKABLE void write(const QVariantMap& /*settings*/) {}
	Q_INVOKABLE QVariantMap read() { return {}; }

	[[nodiscard]] QString id() const { return {}; }
	[[nodiscard]] QString uuid() const { return {}; }
};

} // namespace qs::network
