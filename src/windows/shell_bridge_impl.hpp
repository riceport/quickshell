#pragma once

#include <functional>

#include <qbytearray.h>

namespace qs::windows {

void installShellBridge();
void setEventPublisher(std::function<void(const QByteArray&, const QByteArray&)> publisher);

}
