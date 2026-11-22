#pragma once
#include <functional>

#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#include <dwmapi.h>
#include <qhash.h>
#include <qlist.h>
#include <qobject.h>
#include <qrect.h>
#include <qt_windows.h>
#include <qtclasshelpermacros.h>

namespace qs::windows {

bool hasWindowBackdrop(HWND hwnd);
class WindowMotion: public QObject {
	Q_OBJECT;

public:
	static WindowMotion* instance();
	Q_DISABLE_COPY_MOVE(WindowMotion);

	bool begin(
	    HWND hwnd,
	    const QRect& from,
	    const QRect& to,
	    const QRect& parked,
	    bool pop = false,
	    bool still = false,
	    bool callerPlaces = false
	);
	void retarget(HWND hwnd, const QRect& to, const QRect& parked);
	void cancel(HWND hwnd);
	void alignLayout(const QHash<HWND, QRect>& tiles);
	[[nodiscard]] bool moving(HWND hwnd) const;
	[[nodiscard]] static bool travelsAsStill(HWND hwnd);

signals:
	void landed(HWND hwnd, QRect frame);

private:
	explicit WindowMotion(QObject* parent);
	~WindowMotion() override;

	struct Entry {
		HWND hwnd = nullptr;
		HTHUMBNAIL thumbnail = nullptr;
		HWND snapshot = nullptr;
		QSize snapshotSize;
		QRect from;
		QRect to;
		QRect current;
		QRect parked;
		bool pop = false;
		bool callerPlaces = false;
		std::chrono::steady_clock::time_point start;
		bool waiting = true;
		bool done = false;
		int depth = 0;
		double progress = 0;
		HWND hold = nullptr;
		HTHUMBNAIL holdThumbnail = nullptr;
		QPoint holdOffset;
		std::chrono::steady_clock::time_point holdStart;
		bool retargeted = false;
	};

	bool ensureCover();
	void placeCover(HWND above);
	void closeCover();
	void run();
	void onFrameDone();
	void layout(Entry& entry, double progress);
	void restack();
	void placeCoverUnderPanels();
	HWND sharedShot();
	void dropShot(HWND shot);
	HWND shot = nullptr;
	QRect shotRect;
	std::chrono::steady_clock::time_point shotAt;
	QHash<HWND, int> shotRefs;
	bool placeSceneThumbnail(HWND hwnd, HTHUMBNAIL thumbnail, const QRect& tile = {});
	void updateHoles();
	static void moveTo(HWND hwnd, const QRect& frame, bool wait);
	HRESULT updateThumbnail(HTHUMBNAIL thumbnail, HWND source, DWM_THUMBNAIL_PROPERTIES props, bool preserveEdges);
	void unregisterThumbnail(HTHUMBNAIL thumbnail);
	void release(const Entry& entry);
	void releaseHold(const Entry& entry);

	QHash<HTHUMBNAIL, std::array<HTHUMBNAIL, 3>> thumbnailEdges;
	std::mutex thumbnailMutex;

	HWND cover = nullptr;
	QRect coverRect;
	QList<Entry> entries;
	QList<Entry> lingering;
	QHash<HWND, HTHUMBNAIL> scene;
	QHash<HWND, QRect> sceneTiles;
	int landingLive = 0;
	QList<Entry> handoff;
	mutable std::mutex mutex;
	std::thread worker;
	std::atomic<bool> stop = false;
	std::atomic<bool> donePending = false;
};

class WindowPop {
public:
	static void popIn(HWND hwnd);
	static int popOut(HWND hwnd);
	static void start(HWND hwnd, bool in);
	static bool closeOut(HWND hwnd, const std::function<void()>& close);
	static void popInAt(HWND hwnd, const QRect& frame, const std::function<void()>& land);
};

} // namespace qs::windows
