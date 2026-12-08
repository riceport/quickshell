#pragma once

#include <qelapsedtimer.h>
#include <qlist.h>
#include <qobject.h>
#include <qpointer.h>
#include <qquickitem.h>
#include <qtmetamacros.h>

namespace qs::windows {

class MirrorWindow;
class WinPanelWindow;

class BackgroundBlur: public QObject {
	Q_OBJECT;

public:
	static BackgroundBlur* instance();

	void track(WinPanelWindow* panel);

private:
	BackgroundBlur();

	struct Layer {
		QPointer<WinPanelWindow> panel;
		QPointer<QQuickItem> item;
		int passes = 0;
	};

	void watchWindow(MirrorWindow* window);
	void scheduleRefresh();
	void refresh();
	void onFrame();
	void updatePatches(Layer& layer) const;
	[[nodiscard]] bool live() const;
	void keepLive();
	void attach(Layer& layer, int passes);
	static void detach(Layer& layer);

	QList<Layer> layers;
	bool pending = false;
	int moving = 0;
	QElapsedTimer lastMove;
};

} // namespace qs::windows
