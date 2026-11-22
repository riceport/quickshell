#include "window_motion.hpp"
#include "util.hpp"
#include <algorithm>
#include <cmath>
#include <functional>

#include <qcoreapplication.h>
#include <qloggingcategory.h>
#include <qpointer.h>
#include <qtimer.h>

#include "desktop_slide.hpp"

namespace qs::windows {

Q_LOGGING_CATEGORY(logMotion, "quickshell.windows.motion", QtWarningMsg);

namespace {

constexpr double MOVE_MS = 300;
constexpr double HOLD_MS = 50;
constexpr double SHOT_REUSE_MS = 100;
constexpr double CURVE_X1 = 0.05;
constexpr double CURVE_Y1 = 0.7;
constexpr double CURVE_X2 = 0.1;
constexpr double CURVE_Y2 = 1.0;
constexpr auto* COVER_CLASS = L"QuickshellWindowMotion";
constexpr COLORREF COVER_KEY = RGB(255, 0, 255);
constexpr double TAKEOFF_TIMEOUT_MS = 0;
constexpr int REPAINT_SETTLE_MS = 33;
constexpr int LINGER_MS = 400;
constexpr int LAND_HANDOFF_MS = 20;
constexpr int COVER_LINGER_MS = 0;

void cropThumbnail(DWM_THUMBNAIL_PROPERTIES& props) {
	auto& source = props.rcSource;
	auto& destination = props.rcDestination;
	auto width = std::min(source.right - source.left, destination.right - destination.left);
	auto height = std::min(source.bottom - source.top, destination.bottom - destination.top);
	if (width <= 0 || height <= 0) {
		props.fVisible = FALSE;
		return;
	}
	source.right = source.left + width;
	source.bottom = source.top + height;
	destination.right = destination.left + width;
	destination.bottom = destination.top + height;
}

struct ThumbnailSlices {
	std::array<DWM_THUMBNAIL_PROPERTIES, 4> parts {};
	size_t count = 0;
};

ThumbnailSlices splitThumbnail(DWM_THUMBNAIL_PROPERTIES props, LONG edge) {
	const auto source = props.rcSource;
	cropThumbnail(props);

	ThumbnailSlices slices;
	if (!props.fVisible) {
		slices.parts[slices.count++] = props;
		return slices;
	}

	auto width = props.rcSource.right - props.rcSource.left;
	auto height = props.rcSource.bottom - props.rcSource.top;
	auto right = props.rcSource.right < source.right ? std::min(edge, width / 2) : 0L;
	auto bottom = props.rcSource.bottom < source.bottom ? std::min(edge, height / 2) : 0L;
	const auto destination = props.rcDestination;
	auto rows = bottom == 0 ? 1 : 2;
	auto columns = right == 0 ? 1 : 2;
	for (auto y = 0; y < rows; ++y) {
		for (auto x = 0; x < columns; ++x) {
			auto partWidth = x == 0 ? width - right : right;
			auto partHeight = y == 0 ? height - bottom : bottom;
			auto sourceX = x == 0 ? source.left : source.right - right;
			auto sourceY = y == 0 ? source.top : source.bottom - bottom;
			auto destX = x == 0 ? destination.left : destination.right - right;
			auto destY = y == 0 ? destination.top : destination.bottom - bottom;
			props.rcSource = {sourceX, sourceY, sourceX + partWidth, sourceY + partHeight};
			props.rcDestination = {destX, destY, destX + partWidth, destY + partHeight};
			slices.parts[slices.count++] = props;
		}
	}
	return slices;
}

double bezierAt(double a, double b, double t) {
	auto u = 1.0 - t;
	return 3 * u * u * t * a + 3 * u * t * t * b + t * t * t;
}

bool paintsOnlyOnScreen(HWND hwnd) {
	wchar_t cls[64] {};
	GetClassNameW(hwnd, cls, 64);
	return wcsncmp(cls, L"Chrome_WidgetWin_", 17) == 0;
}

HWND snapshotOf(const QRect& frame) {
	auto width = frame.width();
	auto height = frame.height();
	if (width <= 0 || height <= 0) return nullptr;

	static const auto* className = []() {
		WNDCLASSW wc {};
		wc.lpfnWndProc = DefWindowProcW;
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.lpszClassName = L"QuickshellMotionSnapshot";
		RegisterClassW(&wc);
		return L"QuickshellMotionSnapshot";
	}();
	auto x = GetSystemMetrics(SM_XVIRTUALSCREEN) - width - 100;
	auto* host = CreateWindowExW(
	    WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
	    className,
	    L"",
	    WS_POPUP,
	    x,
	    frame.top(),
	    width,
	    height,
	    nullptr,
	    nullptr,
	    GetModuleHandleW(nullptr),
	    nullptr
	);
	if (host == nullptr) return nullptr;

	auto* screen = GetDC(nullptr);
	BITMAPINFO info {};
	info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
	info.bmiHeader.biWidth = width;
	info.bmiHeader.biHeight = -height;
	info.bmiHeader.biPlanes = 1;
	info.bmiHeader.biBitCount = 32;
	void* raw = nullptr;
	auto* bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &raw, nullptr, 0);
	auto* dc = CreateCompatibleDC(screen);
	auto* old = SelectObject(dc, bitmap);
	BitBlt(dc, 0, 0, width, height, screen, frame.x(), frame.y(), SRCCOPY);
	GdiFlush();
	auto* bits = static_cast<quint32*>(raw);
	for (qsizetype i = 0; i < static_cast<qsizetype>(width) * height; i++)
		bits[i] |= 0xff000000; // NOLINT

	POINT origin {x, frame.top()};
	SIZE size {width, height};
	POINT source {0, 0};
	BLENDFUNCTION blend {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
	UpdateLayeredWindow(host, screen, &origin, &size, dc, &source, 0, &blend, ULW_ALPHA);
	SelectObject(dc, old);
	DeleteDC(dc);
	DeleteObject(bitmap);
	ReleaseDC(nullptr, screen);
	ShowWindow(host, SW_SHOWNOACTIVATE);
	return host;
}

} // namespace

bool WindowMotion::travelsAsStill(HWND hwnd) { return paintsOnlyOnScreen(hwnd); }

namespace {

double ease(double x) {
	auto lo = 0.0;
	auto hi = 1.0;
	for (auto i = 0; i < 40; i++) {
		auto mid = (lo + hi) / 2;
		if (bezierAt(CURVE_X1, CURVE_X2, mid) < x) lo = mid;
		else hi = mid;
	}
	return bezierAt(CURVE_Y1, CURVE_Y2, (lo + hi) / 2);
}

constexpr int CLOSE_GIVE_BACK_MS = 1500;

QRect lerp(const QRect& a, const QRect& b, double t) {
	auto mix = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
	return QRect(
	    QPoint(mix(a.left(), b.left()), mix(a.top(), b.top())),
	    QSize(std::max(1, mix(a.width(), b.width())), std::max(1, mix(a.height(), b.height())))
	);
}

bool isAbove(HWND window, HWND reference) {
	for (auto* hwnd = GetWindow(reference, GW_HWNDPREV); hwnd != nullptr;
	     hwnd = GetWindow(hwnd, GW_HWNDPREV))
	{
		if (hwnd == window) return true;
	}
	return false;
}

QPointer<WindowMotion> MOTION; // NOLINT

} // namespace

WindowMotion* WindowMotion::instance() {
	if (MOTION.isNull()) MOTION = new WindowMotion(QCoreApplication::instance());
	return MOTION.data();
}

WindowMotion::WindowMotion(QObject* parent): QObject(parent) {}

WindowMotion::~WindowMotion() {
	this->stop.store(true);
	if (this->worker.joinable()) this->worker.join();
	for (const auto& entry: this->entries) {
		if (!IsWindow(entry.hwnd)) continue;
		moveTo(entry.hwnd, entry.to, true);
		if (entry.retargeted && travelsAsStill(entry.hwnd)) {
			SetWindowPos(entry.hwnd, nullptr, 0, 0, 0, 0,
			    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
			RedrawWindow(entry.hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
		}
	}
	this->closeCover();
}

bool WindowMotion::moving(HWND hwnd) const {
	auto lock = std::lock_guard(this->mutex);
	return std::ranges::any_of(this->entries, [hwnd](const Entry& e) { return e.hwnd == hwnd; });
}

bool WindowMotion::ensureCover() {
	if (this->cover != nullptr) return true;

	static auto registered = false; // NOLINT
	auto* instance = GetModuleHandleW(nullptr);
	if (!registered) {
		WNDCLASSEXW cls {};
		cls.cbSize = sizeof(cls);
		cls.lpfnWndProc = &DefWindowProcW;
		cls.hInstance = instance;
		cls.hbrBackground = CreateSolidBrush(COVER_KEY);
		cls.lpszClassName = COVER_CLASS;
		registered = RegisterClassExW(&cls) != 0;
	}

	this->coverRect = QRect(
	    GetSystemMetrics(SM_XVIRTUALSCREEN),
	    GetSystemMetrics(SM_YVIRTUALSCREEN) + 1,
	    std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN)),
	    std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN) - 1)
	);
	this->cover = CreateWindowExW(
	    WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
	    COVER_CLASS,
	    L"",
	    WS_POPUP,
	    this->coverRect.x(),
	    this->coverRect.y(),
	    this->coverRect.width(),
	    this->coverRect.height(),
	    nullptr,
	    nullptr,
	    instance,
	    nullptr
	);
	if (this->cover == nullptr) return false;
	SetLayeredWindowAttributes(this->cover, COVER_KEY, 255, LWA_COLORKEY);
	BOOL noTransitions = TRUE;
	DwmSetWindowAttribute(
	    this->cover,
	    DWMWA_TRANSITIONS_FORCEDISABLED,
	    &noTransitions,
	    sizeof(noTransitions)
	);
	return true;
}

void WindowMotion::placeCover(HWND above) {
	if (this->cover == nullptr || !IsWindowVisible(this->cover) || isAbove(above, this->cover)) {
		auto* previous = GetWindow(above, GW_HWNDPREV);
		if (previous == this->cover) return;
		SetWindowPos(
		    this->cover,
		    previous != nullptr ? previous : HWND_TOP,
		    0,
		    0,
		    0,
		    0,
		    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER
		);
	}
}

void WindowMotion::moveTo(HWND hwnd, const QRect& frame, bool wait) {
	RECT raw {};
	RECT bounds {};
	if (!GetWindowRect(hwnd, &raw)) return;
	if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
		bounds = raw;
	auto left = bounds.left - raw.left;
	auto top = bounds.top - raw.top;
	auto right = raw.right - bounds.right;
	auto bottom = raw.bottom - bounds.bottom;
	auto flags = UINT(SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_NOSENDCHANGING);
	if (!wait || IsHungAppWindow(hwnd)) flags |= SWP_ASYNCWINDOWPOS;
	SetWindowPos(
	    hwnd,
	    nullptr,
	    frame.left() - left,
	    frame.top() - top,
	    frame.width() + left + right,
	    frame.height() + top + bottom,
	    flags
	);
}

namespace {

QSize coveringPart(const QSize& source, const QSize& frame) {
	if (source.isEmpty() || frame.isEmpty()) return source;
	auto scale = std::max(
	    static_cast<double>(frame.width()) / source.width(),
	    static_cast<double>(frame.height()) / source.height()
	);
	return {
	    std::min(source.width(), static_cast<int>(std::lround(frame.width() / scale))),
	    std::min(source.height(), static_cast<int>(std::lround(frame.height() / scale)))
	};
}

} // namespace

void WindowMotion::layout(Entry& entry, double progress) {
	entry.progress = progress;
	auto eased = ease(progress);
	entry.current = lerp(entry.from, entry.to, eased);
	auto opacity = 255.0;
	auto shown = entry.current;
	if (entry.pop) {
		auto scale = 0.8 + 0.2 * eased;
		auto size = QSizeF(entry.to.size()) * scale;
		auto center = QRectF(entry.to).center();
		shown = QRectF(
		            center.x() - size.width() / 2,
		            center.y() - size.height() / 2,
		            size.width(),
		            size.height()
		)
		            .toRect();
		entry.current = entry.to;
		opacity = 255.0 * eased;
	}
	auto crop = entry.callerPlaces && !entry.pop;
	auto dest = shown.translated(-this->coverRect.topLeft());
	if (entry.snapshot != nullptr) {
		auto part = entry.snapshotSize;
		DWM_THUMBNAIL_PROPERTIES props {};
		props.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
		props.rcSource = {0, 0, part.width(), part.height()};
		props.rcDestination =
		    {dest.left(), dest.top(), dest.left() + dest.width(), dest.top() + dest.height()};
		props.opacity = static_cast<BYTE>(std::clamp(std::lround(opacity), 0L, 255L));
		props.fVisible = TRUE;
		this->updateThumbnail(entry.thumbnail, entry.snapshot, props, crop);
		return;
	}
	RECT raw {};
	RECT bounds {};
	if (!GetWindowRect(entry.hwnd, &raw)
	    || FAILED(
	        DwmGetWindowAttribute(entry.hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))
	    ))
	{
		return;
	}
	DWM_THUMBNAIL_PROPERTIES props {};
	props.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY
	              | DWM_TNP_SOURCECLIENTAREAONLY;
	props.rcSource = {
	    bounds.left - raw.left,
	    bounds.top - raw.top,
	    bounds.right - raw.left,
	    bounds.bottom - raw.top
	};
	props.rcDestination =
	    {dest.left(), dest.top(), dest.left() + dest.width(), dest.top() + dest.height()};
	props.opacity = static_cast<BYTE>(std::clamp(std::lround(opacity), 0L, 255L));
	props.fVisible = TRUE;
	props.fSourceClientAreaOnly = FALSE;
	this->updateThumbnail(entry.thumbnail, entry.hwnd, props, crop);

	if (entry.holdThumbnail != nullptr) {
		auto since = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - entry.holdStart).count();
		DWM_THUMBNAIL_PROPERTIES hold {};
		hold.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
		auto off = entry.holdOffset;
		hold.rcSource = {off.x(), off.y(), off.x() + entry.snapshotSize.width(), off.y() + entry.snapshotSize.height()};
		hold.rcDestination =
		    {dest.left(), dest.top(), dest.left() + dest.width(), dest.top() + dest.height()};
		hold.opacity = 255;
		hold.fVisible = since < HOLD_MS ? TRUE : FALSE;
		this->updateThumbnail(entry.holdThumbnail, entry.hold, hold, crop);
	}
}

namespace {
int depthOf(HWND hwnd) {
	auto depth = 0;
	for (auto* above = GetWindow(hwnd, GW_HWNDPREV); above != nullptr; above = GetWindow(above, GW_HWNDPREV))
		depth++;
	return depth;
}
} // namespace

void WindowMotion::updateHoles() {
	if (this->cover == nullptr) return;
	auto* region = CreateRectRgn(0, 0, this->coverRect.width(), this->coverRect.height());
	auto hole = [this, region](const QRect& frame) {
		if (frame.width() < 24 || frame.height() < 8) return;
		auto x = frame.left() + 12 - this->coverRect.left();
		auto y = frame.bottom() - 1 - this->coverRect.top();
		auto* dot = CreateRectRgn(x, y, x + 1, y + 1);
		CombineRgn(region, region, dot, RGN_DIFF);
		DeleteObject(dot);
	};
	for (const auto& entry: this->entries) hole(entry.to);
	for (auto it = this->scene.constBegin(); it != this->scene.constEnd(); ++it) {
		RECT bounds {};
		if (SUCCEEDED(DwmGetWindowAttribute(it.key(), DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds)))) {
			hole(QRect(QPoint(bounds.left, bounds.top), QPoint(bounds.right - 1, bounds.bottom - 1)));
		}
	}
	SetWindowRgn(this->cover, region, FALSE); // the window owns the region now
}

bool WindowMotion::placeSceneThumbnail(HWND hwnd, HTHUMBNAIL thumbnail, const QRect& tile) {
	RECT raw {};
	if (!GetWindowRect(hwnd, &raw)) return false;
	RECT bounds {};
	if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds)))) bounds = raw;
	auto frame = QRect(QPoint(bounds.left, bounds.top), QPoint(bounds.right - 1, bounds.bottom - 1));
	const auto& rect = tile.isValid() ? tile : frame;
	if (frame.isEmpty() || !rect.intersects(this->coverRect.adjusted(0, -1, 0, 0))) return false;
	auto dest = rect.translated(-this->coverRect.topLeft());
	DWM_THUMBNAIL_PROPERTIES props {};
	props.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY
	              | DWM_TNP_SOURCECLIENTAREAONLY;
	props.rcSource = {
	    bounds.left - raw.left,
	    bounds.top - raw.top,
	    bounds.right - raw.left,
	    bounds.bottom - raw.top
	};
	props.rcDestination = {dest.left(), dest.top(), dest.left() + dest.width(), dest.top() + dest.height()};
	BYTE alpha = 255;
	DWORD layered = 0;
	if ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0
	    && GetLayeredWindowAttributes(hwnd, nullptr, &alpha, &layered) && (layered & LWA_ALPHA) == 0)
	{
		alpha = 255;
	}
	props.opacity = alpha;
	props.fVisible = TRUE;
	props.fSourceClientAreaOnly = FALSE;
	if (FAILED(this->updateThumbnail(thumbnail, hwnd, props, tile.isValid()))) return false;
	if (tile == frame) this->sceneTiles.remove(hwnd);
	return true;
}

void WindowMotion::placeCoverUnderPanels() {
	HWND lowest = nullptr;
	for (auto* hwnd = GetTopWindow(nullptr); hwnd != nullptr; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
		if (hwnd == this->cover || !IsWindowVisible(hwnd)) continue;
		if ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0) break;
		if (isOwnProcessWindow(hwnd)) lowest = hwnd;
	}
	constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
	SetWindowPos(this->cover, lowest != nullptr ? lowest : HWND_TOPMOST, 0, 0, 0, 0, flags);
}

void WindowMotion::restack() {
	QList<HWND> order;
	for (auto* hwnd = GetTopWindow(nullptr); hwnd != nullptr; hwnd = GetWindow(hwnd, GW_HWNDNEXT))
		order.prepend(hwnd);
	auto screen = this->coverRect.adjusted(0, -1, 0, 0);
	QHash<HWND, HTHUMBNAIL> scene;
	QList<HTHUMBNAIL> old;
	for (auto& entry: this->entries) old.append(entry.thumbnail);
	for (auto* thumbnail: std::as_const(this->scene)) old.append(thumbnail);

	for (auto* hwnd: order) {
		auto entry = std::ranges::find_if(this->entries, [hwnd](const Entry& e) { return e.hwnd == hwnd; });
		if (entry != this->entries.end()) {
			HTHUMBNAIL thumbnail = nullptr;
			auto* source = entry->snapshot != nullptr ? entry->snapshot : entry->hwnd;
			if (FAILED(DwmRegisterThumbnail(this->cover, source, &thumbnail))) continue;
			entry->thumbnail = thumbnail;
			this->layout(*entry, entry->progress);
			continue;
		}
		if (hwnd == this->cover || !IsWindowVisible(hwnd) || IsIconic(hwnd)) continue;
		if ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0 && isOwnProcessWindow(hwnd)) continue;
		DWORD cloaked = 0;
		if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
			continue;
		wchar_t cls[64] {};
		GetClassNameW(hwnd, cls, 64);
		if (wcsncmp(cls, L"QuickshellMotion", 16) == 0 || wcscmp(cls, L"QuickshellWindowPop") == 0) continue;
		HTHUMBNAIL thumbnail = nullptr;
		if (FAILED(DwmRegisterThumbnail(this->cover, hwnd, &thumbnail))) continue;
		if (!this->placeSceneThumbnail(hwnd, thumbnail)) {
			this->unregisterThumbnail(thumbnail);
			continue;
		}
		scene.insert(hwnd, thumbnail);
	}
	for (auto* thumbnail: old) this->unregisterThumbnail(thumbnail);
	this->scene = scene;
}

HWND WindowMotion::sharedShot() {
	auto now = std::chrono::steady_clock::now();
	if (this->shot != nullptr && std::chrono::duration<double, std::milli>(now - this->shotAt).count() < SHOT_REUSE_MS) {
		this->shotRefs[this->shot]++;
		return this->shot;
	}
	this->shotRect = QRect(
	    GetSystemMetrics(SM_XVIRTUALSCREEN),
	    GetSystemMetrics(SM_YVIRTUALSCREEN),
	    std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN)),
	    std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN))
	);
	auto* shot = snapshotOf(this->shotRect);
	if (shot == nullptr) return nullptr;
	if (this->shot != nullptr && this->shotRefs.value(this->shot) == 0) DestroyWindow(this->shot);
	this->shot = shot;
	this->shotAt = now;
	this->shotRefs[shot] = 1;
	return shot;
}

void WindowMotion::dropShot(HWND shot) {
	auto refs = --this->shotRefs[shot];
	if (refs > 0) return;
	this->shotRefs.remove(shot);
	if (shot == this->shot) this->shot = nullptr;
	DestroyWindow(shot);
}

bool WindowMotion::begin(
    HWND hwnd,
    const QRect& from,
    const QRect& to,
    const QRect& parked,
    bool pop,
    bool still,
    bool callerPlaces
) {
	qCWarning(logMotion).noquote() << "[motion] begin" << hwnd << "from" << from << "to" << to << "pop" << pop << "still" << still << "moving" << this->moving(hwnd) << "cover" << (this->cover != nullptr && IsWindowVisible(this->cover));
	if (this->moving(hwnd)) {
		this->retarget(hwnd, to, parked);
		return true;
	}
	if (!this->ensureCover()) return false;

	HWND snapshot = !pop && still ? snapshotOf(from) : nullptr;
	auto snapshotSize = from.size();
	auto onScreen = IsWindowVisible(this->cover) != FALSE;
	HWND hold = nullptr;
	QPoint holdOffset;
	if (!pop && snapshot == nullptr && from.size() != to.size()) {
		hold = this->sharedShot();
		holdOffset = from.topLeft() - this->shotRect.topLeft();
	}
	HTHUMBNAIL thumbnail = nullptr;
	if (onScreen && snapshot == nullptr) {
		auto lock = std::lock_guard(this->mutex);
		thumbnail = this->scene.take(hwnd);
		if (thumbnail == nullptr) {
			auto pending = std::ranges::find_if(this->handoff, [hwnd](const Entry& e) { return e.hwnd == hwnd; });
			if (pending != this->handoff.end()) {
				thumbnail = pending->thumbnail;
				releaseHold(*pending);
				this->handoff.erase(pending);
			}
		}
	}
	if (thumbnail == nullptr
	    && FAILED(DwmRegisterThumbnail(this->cover, snapshot != nullptr ? snapshot : hwnd, &thumbnail)))
	{
		if (snapshot != nullptr) DestroyWindow(snapshot);
		if (this->entries.isEmpty()) this->closeCover();
		return false;
	}

	{
		auto lock = std::lock_guard(this->mutex);
		this->sceneTiles.remove(hwnd);
		this->entries.append(Entry {
		    .hwnd = hwnd,
		    .thumbnail = thumbnail,
		    .snapshot = snapshot,
		    .snapshotSize = snapshotSize,
		    .from = from,
		    .to = to,
		    .current = from,
		    .parked = parked,
		    .pop = pop,
		    .callerPlaces = callerPlaces,
		    .start = std::chrono::steady_clock::now(),
		    .waiting = snapshot == nullptr,
		    .depth = depthOf(hwnd),
		    .hold = hold,
		    .holdOffset = holdOffset,
		    .holdStart = std::chrono::steady_clock::now(),
		});
		this->layout(this->entries.last(), 0);
		if (!onScreen) this->restack();
		auto& added = this->entries.last();
		if (added.hold != nullptr && FAILED(DwmRegisterThumbnail(this->cover, added.hold, &added.holdThumbnail))) {
			added.holdThumbnail = nullptr;
		}
		this->layout(added, 0);
	}

	if (!IsWindowVisible(this->cover)) {
		this->placeCoverUnderPanels();
		ShowWindow(this->cover, SW_SHOWNOACTIVATE);
	}
	if (!onScreen || !callerPlaces) DwmFlush();
	if (!callerPlaces) moveTo(hwnd, parked, false);

	if (!this->worker.joinable()) {
		this->stop.store(false);
		this->worker = std::thread(&WindowMotion::run, this);
	}
	return true;
}

void WindowMotion::retarget(HWND hwnd, const QRect& to, const QRect& parked) {
	auto callerPlaces = false;
	{
		auto lock = std::lock_guard(this->mutex);
		auto entry =
		    std::ranges::find_if(this->entries, [hwnd](const Entry& e) { return e.hwnd == hwnd; });
		if (entry == this->entries.end()) return;
		if (entry->to == to && !entry->done) return;
		this->sceneTiles.remove(hwnd);
		entry->parked = parked;
		entry->retargeted = true;
		if (entry->pop && !entry->done) {
			entry->from = to;
			entry->to = to;
		} else {
			entry->pop = false;
			entry->from = entry->current;
			entry->to = to;
			entry->start = std::chrono::steady_clock::now();
		}
		entry->done = false;
		callerPlaces = entry->callerPlaces;
	}
	if (!callerPlaces) moveTo(hwnd, parked, false);
}

void WindowMotion::cancel(HWND hwnd) {
	auto empty = false;
	{
		auto lock = std::lock_guard(this->mutex);
		for (auto i = this->entries.size() - 1; i >= 0; i--) {
			if (this->entries[i].hwnd != hwnd) continue;
			release(this->entries[i]);
			this->entries.removeAt(i);
		}
		this->sceneTiles.remove(hwnd);
		empty = this->entries.isEmpty();
	}
	if (empty) this->closeCover();
}

void WindowMotion::alignLayout(const QHash<HWND, QRect>& tiles) {
	if (this->cover == nullptr) return;

	QList<HWND> settled;
	{
		auto lock = std::lock_guard(this->mutex);
		for (auto it = tiles.cbegin(); it != tiles.cend(); ++it) {
			auto hwnd = it.key();
			const auto& tile = it.value();
			this->sceneTiles.insert(hwnd, tile);
			auto entry = std::ranges::find_if(this->entries, [hwnd](const Entry& e) { return e.hwnd == hwnd; });
			if (entry != this->entries.end() && entry->pop) {
				entry->from = tile;
				entry->to = tile;
				entry->parked = tile;
				this->layout(*entry, entry->progress);
				continue;
			}

			if (entry != this->entries.end()) {
				if (entry->snapshot == nullptr) {
					this->scene.insert(hwnd, entry->thumbnail);
					releaseHold(*entry);
				} else {
					release(*entry);
				}
				this->entries.erase(entry);
				settled.append(hwnd);
			}

			auto pending = std::ranges::find_if(this->handoff, [hwnd](const Entry& e) { return e.hwnd == hwnd; });
			if (pending != this->handoff.end()) {
				this->placeSceneThumbnail(hwnd, pending->thumbnail, tile);
				continue;
			}

			auto thumbnail = this->scene.value(hwnd);
			if (thumbnail == nullptr) {
				if (FAILED(DwmRegisterThumbnail(this->cover, hwnd, &thumbnail))) continue;
				this->scene.insert(hwnd, thumbnail);
			}
			this->placeSceneThumbnail(hwnd, thumbnail, tile);
		}
	}
	for (auto hwnd: settled) emit this->landed(hwnd, tiles.value(hwnd));
}

void WindowMotion::run() {
	auto last = std::chrono::steady_clock::now();
	auto period = compositorRefreshMs();
	while (!this->stop.load()) {
		do {
			waitForCompositorFrame();
		} while (!this->stop.load()
		         && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - last)
		                    .count()
		                < period * 0.75);
		last = std::chrono::steady_clock::now();

		auto finished = false;
		{
			auto lock = std::lock_guard(this->mutex);
			auto holding = false;
			for (auto& entry: this->entries) {
				if (entry.done || !entry.waiting) continue;
				RECT raw {};
				RECT bounds {};
				auto left = GetWindowRect(entry.hwnd, &raw) && raw.left >= entry.parked.left() - 64;
				if (left && !entry.pop
				    && SUCCEEDED(DwmGetWindowAttribute(entry.hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
				{
					left = bounds.right - bounds.left >= entry.parked.width() - 2
					    && bounds.bottom - bounds.top >= entry.parked.height() - 2;
				}
				auto waited = std::chrono::duration<double, std::milli>(last - entry.start).count();
				if (!left && waited < TAKEOFF_TIMEOUT_MS) holding = true;
			}
			for (auto& entry: this->entries) {
				if (entry.done) continue;
				if (entry.waiting) {
					if (holding) continue;
					entry.waiting = false;
					qCWarning(logMotion).noquote() << "[motion] set off" << entry.hwnd;
					entry.start = last + std::chrono::milliseconds(REPAINT_SETTLE_MS);
				}
				auto elapsed = std::chrono::duration<double, std::milli>(last - entry.start).count();
				auto progress = std::clamp(elapsed / MOVE_MS, 0.0, 1.0);
				this->layout(entry, progress);
				if (progress >= 1.0) {
					entry.done = true;
					finished = true;
				}
			}
		}
		{
			auto lock = std::lock_guard(this->mutex);
			for (auto it = this->scene.constBegin(); it != this->scene.constEnd(); ++it) {
				auto tile = this->sceneTiles.value(it.key());
				if (tile.isValid() || isOwnProcessWindow(it.key())) {
					this->placeSceneThumbnail(it.key(), it.value(), tile);
				}
			}
			for (const auto& entry: this->handoff) {
				auto tile = this->sceneTiles.value(entry.hwnd);
				if (tile.isValid()) this->placeSceneThumbnail(entry.hwnd, entry.thumbnail, tile);
			}
		}
		if (finished && !this->donePending.exchange(true)) {
			QMetaObject::invokeMethod(this, &WindowMotion::onFrameDone, Qt::QueuedConnection);
		}
	}
}

void WindowMotion::onFrameDone() {
	this->donePending.store(false);
	qCWarning(logMotion).noquote() << "[motion] frame done";
	QList<Entry> landing;
	auto empty = false;
	{
		auto lock = std::lock_guard(this->mutex);
		for (auto i = this->entries.size() - 1; i >= 0; i--) {
			if (!this->entries[i].done) continue;
			landing.append(this->entries.takeAt(i));
		}
		empty = this->entries.isEmpty();
	}
	for (const auto& entry: landing) {
		if (!entry.callerPlaces && IsWindow(entry.hwnd)) moveTo(entry.hwnd, entry.to, true);
	}
	QList<Entry> live;
	for (const auto& entry: landing) {
		if (entry.snapshot != nullptr) this->lingering.append(entry);
		else live.append(entry);
		qCWarning(logMotion).noquote() << "[motion] landed" << entry.hwnd << entry.to << "still" << (entry.snapshot != nullptr);
		emit this->landed(entry.hwnd, entry.to);
	}
	if (!live.isEmpty()) {
		this->landingLive += static_cast<int>(live.size());
		{
			auto lock = std::lock_guard(this->mutex);
			this->handoff.append(live);
		}
		QTimer::singleShot(LAND_HANDOFF_MS, this, [this, live]() {
			QList<Entry> done;
			{
				auto lock = std::lock_guard(this->mutex);
				for (const auto& entry: live) {
					auto pending = std::ranges::find_if(this->handoff, [&entry](const Entry& e) {
						return e.hwnd == entry.hwnd && e.thumbnail == entry.thumbnail;
					});
					if (pending == this->handoff.end()) continue;
					this->handoff.erase(pending);
					if (entry.snapshot == nullptr && !this->scene.contains(entry.hwnd)) {
						this->scene.insert(entry.hwnd, entry.thumbnail);
						releaseHold(entry);
					} else {
						done.append(entry);
					}
				}
			}
			this->landingLive -= static_cast<int>(live.size());
			auto lock = std::unique_lock(this->mutex);
			auto none = this->entries.isEmpty();
			lock.unlock();
			if (none && this->lingering.isEmpty() && this->landingLive == 0) {
				QTimer::singleShot(COVER_LINGER_MS, this, [this, done]() {
					auto lock = std::unique_lock(this->mutex);
					auto still = this->entries.isEmpty();
					lock.unlock();
					if (still && this->lingering.isEmpty() && this->landingLive == 0) this->closeCover();
					for (const auto& entry: done) release(entry);
				});
				return;
			}
			for (const auto& entry: done) release(entry);
		});
	}
	if (!this->lingering.isEmpty()) {
		QTimer::singleShot(LINGER_MS, this, [this]() {
			for (const auto& entry: this->lingering) release(entry);
			this->lingering.clear();
			auto lock = std::unique_lock(this->mutex);
			auto none = this->entries.isEmpty();
			lock.unlock();
			if (none && this->landingLive == 0) this->closeCover();
		});
	}
	if (empty && this->lingering.isEmpty() && this->landingLive == 0) this->closeCover();
}

HRESULT WindowMotion::updateThumbnail(
    HTHUMBNAIL thumbnail, HWND source, DWM_THUMBNAIL_PROPERTIES props, bool preserveEdges
) {
	auto lock = std::lock_guard(this->thumbnailMutex);
	ThumbnailSlices slices;
	if (preserveEdges) {
		auto edge = std::max(16L, static_cast<LONG>(MulDiv(12, GetDpiForWindow(source), 96)));
		slices = splitThumbnail(props, edge);
	} else {
		slices.parts[slices.count++] = props;
	}

	if (slices.count > 1) {
		auto& edges = this->thumbnailEdges[thumbnail];
		for (size_t i = 0; i + 1 < slices.count; ++i) {
			if (edges[i] == nullptr && FAILED(DwmRegisterThumbnail(this->cover, source, &edges[i]))) {
				cropThumbnail(props);
				slices.parts[0] = props;
				slices.count = 1;
				break;
			}
		}
	}

	const auto edges = this->thumbnailEdges.value(thumbnail);
	for (size_t i = 0; i < edges.size(); ++i) {
		if (edges[i] == nullptr) continue;
		DWM_THUMBNAIL_PROPERTIES hidden {};
		hidden.dwFlags = DWM_TNP_VISIBLE;
		auto active = i + 1 < slices.count;
		DwmUpdateThumbnailProperties(edges[i], active ? &slices.parts[i + 1] : &hidden);
	}
	return DwmUpdateThumbnailProperties(thumbnail, &slices.parts[0]);
}

void WindowMotion::unregisterThumbnail(HTHUMBNAIL thumbnail) {
	if (thumbnail == nullptr) return;
	auto lock = std::lock_guard(this->thumbnailMutex);
	for (auto* edge: this->thumbnailEdges.take(thumbnail)) {
		if (edge != nullptr) DwmUnregisterThumbnail(edge);
	}
	DwmUnregisterThumbnail(thumbnail);
}

void WindowMotion::release(const Entry& entry) {
	this->unregisterThumbnail(entry.thumbnail);
	if (entry.snapshot != nullptr) DestroyWindow(entry.snapshot);
	this->releaseHold(entry);
}

void WindowMotion::releaseHold(const Entry& entry) {
	this->unregisterThumbnail(entry.holdThumbnail);
	if (entry.hold != nullptr) this->dropShot(entry.hold);
}

void WindowMotion::closeCover() {
	this->stop.store(true);
	if (this->worker.joinable()) this->worker.join();
	qCWarning(logMotion).noquote() << "[motion] close cover, entries" << this->entries.size() << "scene" << this->scene.size() << "lingering" << this->lingering.size() << "handoff" << this->handoff.size();
	if (this->cover != nullptr) ShowWindow(this->cover, SW_HIDE);
	{
		auto lock = std::lock_guard(this->mutex);
		for (const auto& entry: this->entries) release(entry);
		this->entries.clear();
		for (const auto& entry: this->lingering) release(entry);
		this->lingering.clear();
		for (const auto& entry: this->handoff) release(entry);
		this->handoff.clear();
		this->sceneTiles.clear();
	}
	for (auto* thumbnail: std::as_const(this->scene)) this->unregisterThumbnail(thumbnail);
	this->scene.clear();
	if (this->cover != nullptr) {
		DestroyWindow(this->cover);
		this->cover = nullptr;
	}
}


namespace {

constexpr double POP_IN_MS = 300;
constexpr double POP_OUT_MS = 200;
constexpr double POP_IN_SCALE = 0.8;
constexpr double POP_OUT_SCALE = 0.9;
constexpr auto* POP_CLASS = L"QuickshellWindowPop";

void setCloaked(HWND hwnd, bool cloaked) {
	BOOL value = cloaked ? TRUE : FALSE;
	DwmSetWindowAttribute(hwnd, DWMWA_CLOAK, &value, sizeof(value));
}

} // namespace

void WindowPop::popIn(HWND hwnd) {
	if (hwnd == nullptr) return;
	setCloaked(hwnd, true);
}

int WindowPop::popOut(HWND hwnd) {
	if (hwnd == nullptr) return 0;
	WindowPop::start(hwnd, false);
	return static_cast<int>(POP_OUT_MS);
}

struct AccentPolicy {
	DWORD accentState;
	DWORD accentFlags;
	DWORD gradientColor;
	DWORD animationId;
};
struct CompositionData {
	DWORD attribute;
	PVOID data;
	SIZE_T size;
};
using SetCompositionFn = BOOL(WINAPI*)(HWND, CompositionData*);

bool hasWindowBackdrop(HWND hwnd) {
	wchar_t cls[64] {};
	GetClassNameW(hwnd, cls, 64);
	if (wcscmp(cls, L"CASCADIA_HOSTING_WINDOW_CLASS") == 0) return true;
	DWORD backdrop = 0;
	constexpr DWORD SYSTEMBACKDROP_TYPE = 38;
	return SUCCEEDED(DwmGetWindowAttribute(hwnd, SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop)))
	    && backdrop > 1;
}

namespace {

HWND createWindowGlass(const QRect& rect) {
	static const auto setComposition = []() -> SetCompositionFn {
		auto* user32 = GetModuleHandleW(L"user32.dll");
		return user32 == nullptr ? nullptr
		                         : reinterpret_cast<SetCompositionFn>( // NOLINT
		                               GetProcAddress(user32, "SetWindowCompositionAttribute")
		                           );
	}();
	if (setComposition == nullptr) return nullptr;
	static const auto* className = []() {
		WNDCLASSW wc {};
		wc.lpfnWndProc = [](HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) -> LRESULT {
			if (msg == WM_NCHITTEST) return HTTRANSPARENT;
			return DefWindowProcW(hwnd, msg, wparam, lparam);
		};
		wc.hInstance = GetModuleHandleW(nullptr);
		wc.lpszClassName = L"QuickshellPopGlass";
		RegisterClassW(&wc);
		return L"QuickshellPopGlass";
	}();
	auto* glass = CreateWindowExW(
	    WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
	    className,
	    L"",
	    WS_POPUP,
	    rect.x(),
	    rect.y(),
	    rect.width(),
	    rect.height(),
	    nullptr,
	    nullptr,
	    GetModuleHandleW(nullptr),
	    nullptr
	);
	if (glass == nullptr) return nullptr;
	constexpr DWORD ACCENT_ACRYLIC = 4;
	constexpr DWORD ACCENT_GRADIENT = 2;
	constexpr DWORD WCA_ACCENT = 19;
	AccentPolicy policy {ACCENT_ACRYLIC, ACCENT_GRADIENT, 0x01000000, 0};
	CompositionData data {WCA_ACCENT, &policy, sizeof(policy)};
	if (!setComposition(glass, &data)) {
		DestroyWindow(glass);
		return nullptr;
	}
	auto corners = DWMWCP_ROUND;
	DwmSetWindowAttribute(glass, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
	COLORREF border = DWMWA_COLOR_NONE;
	DwmSetWindowAttribute(glass, DWMWA_BORDER_COLOR, &border, sizeof(border));
	BOOL noTransitions = TRUE;
	DwmSetWindowAttribute(
	    glass,
	    DWMWA_TRANSITIONS_FORCEDISABLED,
	    &noTransitions,
	    sizeof(noTransitions)
	);
	return glass;
}

HWND createMotionCover(const QRect& frame) {
	static auto registered = false; // NOLINT
	auto* instance = GetModuleHandleW(nullptr);
	if (!registered) {
		WNDCLASSEXW cls {};
		cls.cbSize = sizeof(cls);
		cls.lpfnWndProc = &DefWindowProcW;
		cls.hInstance = instance;
		cls.hbrBackground = CreateSolidBrush(COVER_KEY);
		cls.lpszClassName = POP_CLASS;
		registered = RegisterClassExW(&cls) != 0;
	}
	auto* cover = CreateWindowExW(
	    WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
	    POP_CLASS,
	    L"",
	    WS_POPUP,
	    frame.x(),
	    frame.y(),
	    frame.width(),
	    frame.height(),
	    nullptr,
	    nullptr,
	    instance,
	    nullptr
	);
	if (cover == nullptr) return nullptr;
	if (!SetLayeredWindowAttributes(cover, COVER_KEY, 255, LWA_COLORKEY)) {
		DestroyWindow(cover);
		return nullptr;
	}
	BOOL noTransitions = TRUE;
	DwmSetWindowAttribute(
	    cover,
	    DWMWA_TRANSITIONS_FORCEDISABLED,
	    &noTransitions,
	    sizeof(noTransitions)
	);
	return cover;
}

bool popCover(
    HWND source,
    const QRect& frame,
    RECT sourceRect,
    HWND below,
    bool in,
    std::function<void()> shown,
    std::function<void()> done,
    int lingerMs = 0,
    HWND glass = nullptr
) {
	auto* cover = createMotionCover(frame);
	HTHUMBNAIL thumbnail = nullptr;
	if (cover == nullptr || FAILED(DwmRegisterThumbnail(cover, source, &thumbnail))) {
		if (cover != nullptr) DestroyWindow(cover);
		return false;
	}

	auto apply = [thumbnail, sourceRect, frame, glass](double progress, bool in) {
		auto eased = ease(progress);
		auto scale =
		    in ? POP_IN_SCALE + (1.0 - POP_IN_SCALE) * eased : 1.0 - (1.0 - POP_OUT_SCALE) * eased;
		auto alpha = in ? eased : 1.0 - eased;
		auto width = frame.width() * scale;
		auto height = frame.height() * scale;
		auto left = (frame.width() - width) / 2;
		auto top = (frame.height() - height) / 2;
		DWM_THUMBNAIL_PROPERTIES props {};
		props.dwFlags = DWM_TNP_RECTSOURCE | DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY
		              | DWM_TNP_SOURCECLIENTAREAONLY;
		props.rcSource = sourceRect;
		props.rcDestination = {
		    static_cast<LONG>(std::lround(left)),
		    static_cast<LONG>(std::lround(top)),
		    static_cast<LONG>(std::lround(left + width)),
		    static_cast<LONG>(std::lround(top + height))
		};
		props.opacity = static_cast<BYTE>(std::clamp(std::lround(alpha * 255), 0L, 255L));
		props.fVisible = TRUE;
		props.fSourceClientAreaOnly = FALSE;
		DwmUpdateThumbnailProperties(thumbnail, &props);
		if (glass != nullptr) {
			SetWindowPos(
			    glass,
			    nullptr,
			    frame.x() + props.rcDestination.left,
			    frame.y() + props.rcDestination.top,
			    props.rcDestination.right - props.rcDestination.left,
			    props.rcDestination.bottom - props.rcDestination.top,
			    SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS
			);
		}
	};

	apply(0, in);
	auto* above = GetWindow(below, GW_HWNDPREV);
	SetWindowPos(
	    cover,
	    above != nullptr ? above : HWND_TOP,
	    0,
	    0,
	    0,
	    0,
	    SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
	);
	ShowWindow(cover, SW_SHOWNOACTIVATE);
	if (glass != nullptr) {
		SetWindowPos(glass, cover, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
	}
	if (shown) shown();
	DwmFlush();

	std::thread([cover, thumbnail, apply, in, lingerMs, glass, done = std::move(done)]() {
		auto duration = in ? POP_IN_MS : POP_OUT_MS;
		auto start = std::chrono::steady_clock::now();
		auto period = compositorRefreshMs();
		auto last = start;
		while (true) {
			do {
				waitForCompositorFrame();
			} while (
			    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - last).count()
			    < period * 0.75
			);
			last = std::chrono::steady_clock::now();
			auto progress = std::clamp(
			    std::chrono::duration<double, std::milli>(last - start).count() / duration,
			    0.0,
			    1.0
			);
			apply(progress, in);
			if (progress >= 1.0) break;
		}
		QMetaObject::invokeMethod(
		    QCoreApplication::instance(),
		    [cover, thumbnail, done, lingerMs, glass]() {
			    if (done) done();
			    QTimer::singleShot(lingerMs, QCoreApplication::instance(), [cover, thumbnail, glass]() {
				    DwmUnregisterThumbnail(thumbnail);
				    DestroyWindow(cover);
				    if (glass != nullptr) DestroyWindow(glass);
			    });
		    },
		    Qt::QueuedConnection
		);
	}).detach();
	return true;
}

} // namespace

void WindowPop::start(HWND hwnd, bool in) {
	RECT raw {};
	RECT bounds {};
	if (!IsWindow(hwnd) || !GetWindowRect(hwnd, &raw)
	    || FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
	{
		setCloaked(hwnd, false);
		return;
	}
	auto frame =
	    QRect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
	RECT source {
	    bounds.left - raw.left,
	    bounds.top - raw.top,
	    bounds.right - raw.left,
	    bounds.bottom - raw.top
	};
	auto popped = popCover(
	    hwnd,
	    frame,
	    source,
	    hwnd,
	    in,
	    [hwnd]() { setCloaked(hwnd, true); },
	    [hwnd, in]() {
		    if (in && IsWindow(hwnd)) setCloaked(hwnd, false);
	    }
	);
	if (!popped) setCloaked(hwnd, !in);
}

bool WindowPop::closeOut(HWND hwnd, const std::function<void()>& close) {
	RECT bounds {};
	if (!IsWindow(hwnd) || IsIconic(hwnd)
	    || FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
	{
		return false;
	}
	auto frame =
	    QRect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top);
	auto* still = snapshotOf(frame);
	if (still == nullptr) return false;
	RECT raw {};
	GetWindowRect(hwnd, &raw);
	auto away = [hwnd, raw, close]() {
		auto right = GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN);
		SetWindowPos(hwnd, nullptr, right + 100, raw.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
		close();
		QTimer::singleShot(CLOSE_GIVE_BACK_MS, QCoreApplication::instance(), [hwnd, raw]() {
			if (!IsWindow(hwnd) || !IsWindowVisible(hwnd)) return;
			SetWindowPos(hwnd, nullptr, raw.left, raw.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS);
		});
	};
	auto popped = popCover(
	    still,
	    frame,
	    RECT {0, 0, frame.width(), frame.height()},
	    hwnd,
	    false,
	    away,
	    [still]() { DestroyWindow(still); }
	);
	if (!popped) DestroyWindow(still);
	return popped;
}

namespace {
constexpr int SIZE_WAIT_MS = 300;
constexpr int SIZE_POLL_MS = 16;
constexpr int LAND_LINGER_MS = 60;

QRect frameOf(HWND hwnd, RECT* raw = nullptr) {
	RECT bounds {};
	RECT rect {};
	if (!GetWindowRect(hwnd, &rect)
	    || FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof(bounds))))
	{
		return {};
	}
	if (raw != nullptr) *raw = rect;
	return {bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top};
}

void popInNow(HWND hwnd, const QRect& frame, const std::function<void()>& land) {
	RECT raw {};
	auto current = frameOf(hwnd, &raw);
	if (current.isEmpty()) {
		land();
		return;
	}
	auto left = current.left() - raw.left;
	auto top = current.top() - raw.top;
	RECT source {left, top, left + current.width(), top + current.height()};
	auto* glass = hasWindowBackdrop(hwnd) ? createWindowGlass(frame) : nullptr;
	auto popped = popCover(hwnd, frame, source, nullptr, true, nullptr, land, LAND_LINGER_MS, glass);
	if (!popped) {
		if (glass != nullptr) DestroyWindow(glass);
		land();
	}
}
} // namespace

void WindowPop::popInAt(HWND hwnd, const QRect& frame, const std::function<void()>& land) {
	auto* timer = new QTimer(QCoreApplication::instance());
	auto started = std::chrono::steady_clock::now();
	timer->setInterval(SIZE_POLL_MS);
	QObject::connect(timer, &QTimer::timeout, [timer, hwnd, frame, land, started]() {
		auto waited = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
		auto current = frameOf(hwnd);
		if (IsWindow(hwnd) && current.size() != frame.size() && waited < SIZE_WAIT_MS) return;
		timer->stop();
		timer->deleteLater();
		if (!IsWindow(hwnd)) return;
		popInNow(hwnd, frame, land);
	});
	timer->start();
}

} // namespace qs::windows
