// Port of hyprpicker (https://github.com/hyprwm/hyprpicker) to Windows.
// The options, output formats, colour conversions, standard colour names and
// the lens drawing follow hyprpicker; Wayland is replaced by Qt windows and
// the Riceport screen capture.
//
// Copyright (c) 2022, Hypr Development
// All rights reserved.
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are met:
//
// 1. Redistributions of source code must retain the above copyright notice, this
//    list of conditions and the following disclaimer.
//
// 2. Redistributions in binary form must reproduce the above copyright notice,
//    this list of conditions and the following disclaimer in the documentation
//    and/or other materials provided with the distribution.
//
// 3. Neither the name of the copyright holder nor the names of its
//    contributors may be used to endorse or promote products derived from
//    this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
// AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
// IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
// DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
// FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
// DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
// SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
// CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
// OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <format>
#include <io.h>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <string_view>
#include <vector>

#include <qapplication.h>
#include <qcommandlineparser.h>
#include <qcursor.h>
#include <qdir.h>
#include <qevent.h>
#include <qfileinfo.h>
#include <qfontmetrics.h>
#include <qpainter.h>
#include <qpainterpath.h>
#include <qprocess.h>
#include <qscreen.h>
#include <qwidget.h>
#include <qwindow.h>

#include "../capture.hpp"
#include "util.hpp"

using namespace Qt::StringLiterals;

namespace {

enum eOutputMode : uint8_t {
	OUTPUT_CMYK = 0,
	OUTPUT_HEX,
	OUTPUT_RGB,
	OUTPUT_HSL,
	OUTPUT_HSV,
};

struct CColor {
	uint8_t r = 0, g = 0, b = 0, a = 0;

	static float fmax3(float a, float b, float c) { return (a > b && a > c) ? a : (b > c) ? b : c; }
	static float fmin3(float a, float b, float c) { return (a < b && a < c) ? a : (b < c) ? b : c; }
	static bool floatEq(float a, float b) {
		return std::nextafter(a, std::numeric_limits<double>::lowest()) <= b
		    && std::nextafter(a, std::numeric_limits<double>::max()) >= b;
	}

	void getCMYK(float& c, float& m, float& y, float& k) const {
		float rf = 1 - (r / 255.0f), gf = 1 - (g / 255.0f), bf = 1 - (b / 255.0f);
		k = fmin3(rf, gf, bf);
		float K = (k == 1) ? 1 : 1 - k;
		c = (rf - k) / K;
		m = (gf - k) / K;
		y = (bf - k) / K;
		c = std::round(c * 100);
		m = std::round(m * 100);
		y = std::round(y * 100);
		k = std::round(k * 100);
	}

	void getHSV(float& h, float& s, float& v) const {
		float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f;
		float max = fmax3(rf, gf, bf), min = fmin3(rf, gf, bf);
		float c = max - min;
		v = max;
		if (c == 0) h = 0;
		else if (v == rf) h = 60 * (0 + (gf - bf) / c);
		else if (v == gf) h = 60 * (2 + (bf - rf) / c);
		else h = 60 * (4 + (rf - gf) / c);
		v = max;
		s = floatEq(v, 0.0f) ? 0 : c / v;
		h = std::round(h < 0 ? h + 360 : h);
		v = std::round(v * 100);
		s = std::round(s * 100);
	}

	void getHSL(float& h, float& s, float& l) const {
		float rf = r / 255.0f, gf = g / 255.0f, bf = b / 255.0f, v;
		float max = fmax3(rf, gf, bf), min = fmin3(rf, gf, bf);
		float c = max - min;
		v = max;
		if (c == 0) h = 0;
		else if (v == rf) h = 60 * (0 + (gf - bf) / c);
		else if (v == gf) h = 60 * (2 + (bf - rf) / c);
		else h = 60 * (4 + (rf - gf) / c);
		v = max;
		s = floatEq(v, 0.0f) ? 0 : c / v;
		l = (max + min) / 2;
		s = (floatEq(l, 0.0f) || floatEq(l, 1.0f)) ? 0 : (v - l) / std::min(l, 1 - l);
		h = std::round(h < 0 ? h + 360 : h);
		s = std::round(s * 100);
		l = std::round(l * 100);
	}

	std::string_view getStandardColorName() const {
		struct SStandardColor {
			uint8_t red, green, blue;
			std::string_view colorName;
		};
		static constexpr std::array<SStandardColor, 141> standardColors = {{
		    {0xF0, 0xF8, 0xFF, "Alice Blue"},        {0xFA, 0xEB, 0xD7, "Antique White"},
		    {0x00, 0xFF, 0xFF, "Aqua"},              {0x7F, 0xFF, 0xD4, "Aquamarine"},
		    {0xF0, 0xFF, 0xFF, "Azure"},             {0xF5, 0xF5, 0xDC, "Beige"},
		    {0xFF, 0xE4, 0xC4, "Bisque"},            {0x00, 0x00, 0x00, "Black"},
		    {0xFF, 0xEB, 0xCD, "Blanched Almond"},   {0x00, 0x00, 0xFF, "Blue"},
		    {0x8A, 0x2B, 0xE2, "Blue Violet"},       {0xA5, 0x2A, 0x2A, "Brown"},
		    {0xDE, 0xB8, 0x87, "Burlywood"},         {0x5F, 0x9E, 0xA0, "Cadet Blue"},
		    {0x7F, 0xFF, 0x00, "Chartreuse"},        {0xD2, 0x69, 0x1E, "Chocolate"},
		    {0xFF, 0x7F, 0x50, "Coral"},             {0x64, 0x95, 0xED, "Cornflower Blue"},
		    {0xFF, 0xF8, 0xDC, "Cornsilk"},          {0xDC, 0x14, 0x3C, "Crimson"},
		    {0x00, 0xFF, 0xFF, "Cyan"},              {0x00, 0x00, 0x8B, "Dark Blue"},
		    {0x00, 0x8B, 0x8B, "Dark Cyan"},         {0xB8, 0x86, 0x0B, "Dark Goldenrod"},
		    {0xA9, 0xA9, 0xA9, "Dark Gray"},         {0x00, 0x64, 0x00, "Dark Green"},
		    {0xBD, 0xB7, 0x6B, "Dark Khaki"},        {0x8B, 0x00, 0x8B, "Dark Magenta"},
		    {0x55, 0x6B, 0x2F, "Dark Olivegreen"},   {0xFF, 0x8C, 0x00, "Dark Orange"},
		    {0x99, 0x32, 0xCC, "Dark Orchid"},       {0x8B, 0x00, 0x00, "Dark Red"},
		    {0xE9, 0x96, 0x7A, "Dark Salmon"},       {0x8F, 0xBC, 0x8F, "Dark Seagreen"},
		    {0x48, 0x3D, 0x8B, "Dark Slateblue"},    {0x2F, 0x4F, 0x4F, "Dark Slategray"},
		    {0x00, 0xCE, 0xD1, "Dark Turquoise"},    {0x94, 0x00, 0xD3, "Dark Violet"},
		    {0xFF, 0x14, 0x93, "Deep Pink"},         {0x00, 0xBF, 0xFF, "Deep Sky Blue"},
		    {0x69, 0x69, 0x69, "Dim Gray"},          {0x1E, 0x90, 0xFF, "Dodger Blue"},
		    {0xB2, 0x22, 0x22, "Firebrick"},         {0xFF, 0xFA, 0xF0, "Floral White"},
		    {0x22, 0x8B, 0x22, "Forest Green"},      {0xFF, 0x00, 0xFF, "Fuchsia"},
		    {0xDC, 0xDC, 0xDC, "Gainsboro"},         {0xF8, 0xF8, 0xFF, "Ghost White"},
		    {0xFF, 0xD7, 0x00, "Gold"},              {0xDA, 0xA5, 0x20, "Goldenrod"},
		    {0x80, 0x80, 0x80, "Gray"},              {0x00, 0x80, 0x00, "Green"},
		    {0xAD, 0xFF, 0x2F, "Green Yellow"},      {0xF0, 0xFF, 0xF0, "Honeydew"},
		    {0xFF, 0x69, 0xB4, "Hot Pink"},          {0xCD, 0x5C, 0x5C, "Indian Red"},
		    {0x4B, 0x00, 0x82, "Indigo"},            {0xFF, 0xFF, 0xF0, "Ivory"},
		    {0xF0, 0xE6, 0x8C, "Khaki"},             {0xE6, 0xE6, 0xFA, "Lavender"},
		    {0xFF, 0xF0, 0xF5, "Lavender Blush"},    {0x7C, 0xFC, 0x00, "Lawn Green"},
		    {0xFF, 0xFA, 0xCD, "Lemonchiffon"},      {0xAD, 0xD8, 0xE6, "Light Blue"},
		    {0xF0, 0x80, 0x80, "Light Coral"},       {0xE0, 0xFF, 0xFF, "Light Cyan"},
		    {0xFA, 0xFA, 0xD2, "Light Goldenrod Yellow"}, {0xD3, 0xD3, 0xD3, "Light Gray"},
		    {0x90, 0xEE, 0x90, "Light Green"},       {0xFF, 0xB6, 0xC1, "Light Pink"},
		    {0xFF, 0xA0, 0x7A, "Light Salmon"},      {0x20, 0xB2, 0xAA, "Light Sea Green"},
		    {0x87, 0xCE, 0xFA, "Light Sky Blue"},    {0x77, 0x88, 0x99, "Light Slate Gray"},
		    {0xB0, 0xC4, 0xDE, "Light Steel Blue"},  {0xFF, 0xFF, 0xE0, "Light Yellow"},
		    {0x00, 0xFF, 0x00, "Lime"},              {0x32, 0xCD, 0x32, "Lime Green"},
		    {0xFA, 0xF0, 0xE6, "Linen"},             {0xFF, 0x00, 0xFF, "Magenta"},
		    {0x80, 0x00, 0x00, "Maroon"},            {0x66, 0xCD, 0xAA, "Medium Aquamarine"},
		    {0x00, 0x00, 0xCD, "Medium Blue"},       {0xBA, 0x55, 0xD3, "Medium Orchid"},
		    {0x93, 0x70, 0xDB, "Medium Purple"},     {0x3C, 0xB3, 0x71, "Medium Sea Green"},
		    {0x7B, 0x68, 0xEE, "Medium Slate Blue"}, {0x00, 0xFA, 0x9A, "Medium Spring Green"},
		    {0x48, 0xD1, 0xCC, "Medium Turquoise"},  {0xC7, 0x15, 0x85, "Medium Violet Red"},
		    {0x19, 0x19, 0x70, "Midnight Blue"},     {0xF5, 0xFF, 0xFA, "Mintcream"},
		    {0xFF, 0xE4, 0xE1, "Mistyrose"},         {0xFF, 0xE4, 0xB5, "Moccasin"},
		    {0xFF, 0xDE, 0xAD, "Navajo White"},      {0x00, 0x00, 0x80, "Navy"},
		    {0xFD, 0xF5, 0xE6, "Oldlace"},           {0x80, 0x80, 0x00, "Olive"},
		    {0x6B, 0x8E, 0x23, "Olive Drab"},        {0xFF, 0xA5, 0x00, "Orange"},
		    {0xFF, 0x45, 0x00, "Orange Red"},        {0xDA, 0x70, 0xD6, "Orchid"},
		    {0xEE, 0xE8, 0xAA, "Pale Goldenrod"},    {0x98, 0xFB, 0x98, "Pale green"},
		    {0xAF, 0xEE, 0xEE, "Pale Turquoise"},    {0xDB, 0x70, 0x93, "Pale Violet Red"},
		    {0xFF, 0xEF, 0xD5, "Papayawhip"},        {0xFF, 0xDA, 0xB9, "Peachpuff"},
		    {0xCD, 0x85, 0x3F, "Peru"},              {0xFF, 0xC0, 0xCB, "Pink"},
		    {0xDD, 0xA0, 0xDD, "Plum"},              {0xB0, 0xE0, 0xE6, "Powder Blue"},
		    {0x80, 0x00, 0x80, "Purple"},            {0x66, 0x33, 0x99, "Rebecca Purple"},
		    {0xFF, 0x00, 0x00, "Red"},               {0xBC, 0x8F, 0x8F, "Rosy Brown"},
		    {0x41, 0x69, 0xE1, "Royal Blue"},        {0x8B, 0x45, 0x13, "Saddle Brown"},
		    {0xFA, 0x80, 0x72, "Salmon"},            {0xF4, 0xA4, 0x60, "Sandy Brown"},
		    {0x2E, 0x8B, 0x57, "Sea Green"},         {0xFF, 0xF5, 0xEE, "Seashell"},
		    {0xA0, 0x52, 0x2D, "Sienna"},            {0xC0, 0xC0, 0xC0, "Silver"},
		    {0x87, 0xCE, 0xEB, "Sky Blue"},          {0x6A, 0x5A, 0xCD, "Slate Blue"},
		    {0x70, 0x80, 0x90, "Slate Gray"},        {0xFF, 0xFA, 0xFA, "Snow"},
		    {0x00, 0xFF, 0x7F, "Spring Green"},      {0x46, 0x82, 0xB4, "Steel Blue"},
		    {0xD2, 0xB4, 0x8C, "Tan"},               {0x00, 0x80, 0x80, "Teal"},
		    {0xD8, 0xBF, 0xD8, "Thistle"},           {0xFF, 0x63, 0x47, "Tomato"},
		    {0x40, 0xE0, 0xD0, "Turquoise"},         {0xEE, 0x82, 0xEE, "Violet"},
		    {0xF5, 0xDE, 0xB3, "Wheat"},             {0xFF, 0xFF, 0xFF, "White"},
		    {0xF5, 0xF5, 0xF5, "White Smoke"},       {0xFF, 0xFF, 0x00, "Yellow"},
		    {0x9A, 0xCD, 0x32, "Yellow Green"},
		}};
		const auto iterator = std::ranges::find_if(standardColors, [this](const SStandardColor& reference) {
			return reference.red == r && reference.green == g && reference.blue == b;
		});
		return iterator != standardColors.end() ? iterator->colorName : std::string_view();
	}
};

struct Picker {
	eOutputMode m_bSelectedOutputMode = OUTPUT_HEX;
	std::string m_sOutputFormat;
	bool m_bFancyOutput = true;
	bool m_bAutoCopy = false;
	bool m_bNotify = false;
	bool m_bRenderInactive = false;
	bool m_bNoZoom = false;
	bool m_bDisablePreview = false;
	bool m_bUseLowerCase = false;
	bool m_bCopyStandardColorName = false;
	float m_fZoomScale = 10.0;
	int m_iCircleRadius = 100;
	QList<QWidget*> surfaces;
};

Picker g_picker;

std::string formatColor(const CColor& color) {
	const auto& format = g_picker.m_sOutputFormat;
	switch (g_picker.m_bSelectedOutputMode) {
	case OUTPUT_CMYK: {
		float c, m, y, k;
		color.getCMYK(c, m, y, k);
		return std::vformat(format, std::make_format_args(c, m, y, k));
	}
	case OUTPUT_HEX: {
		auto rHex = g_picker.m_bUseLowerCase ? std::format("{:02x}", color.r) : std::format("{:02X}", color.r);
		auto gHex = g_picker.m_bUseLowerCase ? std::format("{:02x}", color.g) : std::format("{:02X}", color.g);
		auto bHex = g_picker.m_bUseLowerCase ? std::format("{:02x}", color.b) : std::format("{:02X}", color.b);
		return std::vformat(format, std::make_format_args(rHex, gHex, bHex));
	}
	case OUTPUT_RGB: return std::vformat(format, std::make_format_args(color.r, color.g, color.b));
	case OUTPUT_HSL:
	case OUTPUT_HSV: {
		float h, s, lv;
		if (g_picker.m_bSelectedOutputMode == OUTPUT_HSV) color.getHSV(h, s, lv);
		else color.getHSL(h, s, lv);
		return std::vformat(format, std::make_format_args(h, s, lv));
	}
	}
	return {};
}

QString ownTool(const QString& name) {
	const auto local = QDir(QCoreApplication::applicationDirPath()).filePath(name + u".exe"_s);
	return QFileInfo::exists(local) ? local : name;
}

class Surface final: public QWidget {
public:
	Surface(QScreen* screen, QImage frozen): QWidget(nullptr, Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::Tool)
	                                       , frozen(std::move(frozen)) {
		this->setAttribute(Qt::WA_TranslucentBackground);
		this->setCursor(Qt::CrossCursor);
		this->setFocusPolicy(Qt::StrongFocus);
		this->setMouseTracking(true);
		this->winId();
		this->windowHandle()->setScreen(screen);
		this->setGeometry(screen->geometry());
		this->frozen.setDevicePixelRatio(1);
	}

	CColor colorAt(QPointF logical) const {
		const auto scale = this->scale();
		const auto x = std::clamp(int(std::floor(logical.x() * scale.x())), 0, this->frozen.width() - 1);
		const auto y = std::clamp(int(std::floor(logical.y() * scale.y())), 0, this->frozen.height() - 1);
		const auto pixel = this->frozen.pixel(x, y);
		return {uint8_t(qRed(pixel)), uint8_t(qGreen(pixel)), uint8_t(qBlue(pixel)), uint8_t(qAlpha(pixel))};
	}

	void outputColor() {
		const auto FLUMI = [](const float& c) -> float { return c <= 0.03928 ? c / 12.92 : powf((c + 0.055) / 1.055, 2.4); };
		const auto COL = this->colorAt(this->coords());
		const uint8_t FG =
		    0.2126 * FLUMI(COL.r / 255.0f) + 0.7152 * FLUMI(COL.g / 255.0f) + 0.0722 * FLUMI(COL.b / 255.0f) > 0.17913 ? 0
		                                                                                                            : 255;
		const auto hexColor = std::format("#{0:02x}{1:02x}{2:02x}", COL.r, COL.g, COL.b);
		const auto formattedColor = formatColor(COL);
		const auto matchedStandardName = COL.getStandardColorName();
		const auto shouldCopyName = g_picker.m_bCopyStandardColorName && !matchedStandardName.empty();

		if (g_picker.m_bFancyOutput)
			std::printf("\033[38;2;%i;%i;%i;48;2;%i;%i;%im%s\033[0m\n", FG, FG, FG, COL.r, COL.g, COL.b,
			            formattedColor.c_str());
		else std::printf("%s\n", formattedColor.c_str());
		std::fflush(stdout);

		if (g_picker.m_bAutoCopy) {
			const auto copied = shouldCopyName ? std::string(matchedStandardName) : formattedColor;
			QProcess::startDetached(ownTool(u"wl-copy"_s), {QString::fromStdString(copied)});
		}
		if (g_picker.m_bNotify) {
			const auto body = std::format("<span>Selected color: <span color='{}'><b>{}</b></span></span>", hexColor,
			                              formattedColor);
			QProcess::startDetached(u"notify-send"_s, {u"-a"_s, u"hyprpicker"_s, u"-t"_s, u"5000"_s, u"-i"_s,
			                                           u"color-select-symbolic"_s, u"Color Picker"_s,
			                                           QString::fromStdString(body)});
		}
		QCoreApplication::exit(0);
	}

protected:
	void paintEvent(QPaintEvent*) override {
		QPainter painter(this);
		painter.setCompositionMode(QPainter::CompositionMode_Source);
		const auto active = this->rect().contains(this->mapFromGlobal(QCursor::pos()));
		if (!active && !g_picker.m_bRenderInactive) {
			painter.fillRect(this->rect(), QColor(0, 0, 0, 1));
			return;
		}
		painter.setRenderHint(QPainter::SmoothPixmapTransform);
		painter.drawImage(QRectF(this->rect()), this->frozen);
		if (!active) return;
		painter.setCompositionMode(QPainter::CompositionMode_SourceOver);

		const auto CLICKPOS = this->coords();
		if (g_picker.m_bNoZoom) return;
		const auto scale = this->scale();
		const auto PIXCOLOR = this->colorAt(CLICKPOS);
		const auto radius = g_picker.m_iCircleRadius / this->devicePixelRatioF();

		painter.setRenderHint(QPainter::Antialiasing);
		painter.setPen(Qt::NoPen);
		painter.setBrush(QColor(PIXCOLOR.r, PIXCOLOR.g, PIXCOLOR.b));
		painter.drawEllipse(CLICKPOS, radius + 5 / this->devicePixelRatioF(), radius + 5 / this->devicePixelRatioF());

		painter.save();
		QPainterPath lens;
		lens.addEllipse(CLICKPOS, radius, radius);
		painter.setClipPath(lens);
		painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
		const QPointF source(std::floor(CLICKPOS.x() * scale.x()) + 0.5, std::floor(CLICKPOS.y() * scale.y()) + 0.5);
		painter.translate(CLICKPOS);
		painter.scale(g_picker.m_fZoomScale / scale.x(), g_picker.m_fZoomScale / scale.y());
		painter.translate(-source);
		painter.drawImage(QPointF(0, 0), this->frozen);
		painter.restore();

		if (g_picker.m_bDisablePreview) return;
		const auto currentColor = PIXCOLOR;
		const auto previewBuffer = QString::fromStdString(formatColor(currentColor));
		const auto standardColorName = QString::fromLatin1(currentColor.getStandardColorName());
		const auto hasStandardName = !standardColorName.isEmpty();

		QFont font(u"Consolas"_s);
		font.setStyleHint(QFont::Monospace);
		font.setPixelSize(18);
		painter.setFont(font);
		const QFontMetricsF metrics(font);
		const double horizontalTextPadding = 5.0;
		const double characterWidth = metrics.horizontalAdvance(u'X');
		const double previewBufferWidth = (2 * horizontalTextPadding) + (characterWidth * previewBuffer.length());
		const double standardNameWidth =
		    hasStandardName ? (2 * horizontalTextPadding) + (characterWidth * standardColorName.length()) : 0.0;
		const double boxWidth = std::max(previewBufferWidth, standardNameWidth);
		const double boxHeight = hasStandardName ? 50.0 : 28.0;
		const double cornerRadius = 6.0;
		const double upwardShift = hasStandardName ? 62.0 : 40.0;
		const auto size = QSizeF(this->size());
		double boxPositionX = CLICKPOS.x();
		double boxPositionY = CLICKPOS.y() + 20;
		if (CLICKPOS.y() > size.height() - 50) boxPositionY = CLICKPOS.y() - upwardShift;
		if (CLICKPOS.x() > size.width() - 100) boxPositionX = CLICKPOS.x() - 80;
		const auto longestTextLength =
		    hasStandardName ? std::max(previewBuffer.length(), standardColorName.length()) : previewBuffer.length();
		boxPositionX -= 0.5 * characterWidth * longestTextLength;

		painter.setBrush(QColor::fromRgbF(0, 0, 0, 0.75));
		painter.drawRoundedRect(QRectF(boxPositionX, boxPositionY, boxWidth, boxHeight), cornerRadius, cornerRadius);
		painter.setPen(Qt::white);
		const auto textDrawPositionX = boxPositionX + horizontalTextPadding;
		painter.drawText(QPointF(textDrawPositionX, boxPositionY + 20), previewBuffer);
		if (hasStandardName) painter.drawText(QPointF(textDrawPositionX, boxPositionY + 42), standardColorName);
	}

	void mouseMoveEvent(QMouseEvent*) override { this->redrawAll(); }
	void enterEvent(QEnterEvent*) override {
		this->activateWindow();
		this->setFocus();
		this->redrawAll();
	}
	void mousePressEvent(QMouseEvent*) override { this->outputColor(); }

	void wheelEvent(QWheelEvent* event) override {
		double delta = -event->angleDelta().y() / 12.0;
		const double velocity = std::pow(std::numbers::e, g_picker.m_fZoomScale * 0.01) - 1.;
		delta *= velocity;
		delta = delta > 0 ? std::min(delta, 1.) : std::max(delta, -1.);
		if (delta > 0) g_picker.m_fZoomScale = std::max(g_picker.m_fZoomScale - delta, 1.);
		else g_picker.m_fZoomScale = std::min(g_picker.m_fZoomScale - delta, 100.);
		this->update();
	}

	void keyPressEvent(QKeyEvent* event) override {
		auto position = QCursor::pos();
		switch (event->key()) {
		case Qt::Key_Right: position.rx() += 1; break;
		case Qt::Key_Left: position.rx() -= 1; break;
		case Qt::Key_Up: position.ry() -= 1; break;
		case Qt::Key_Down: position.ry() += 1; break;
		case Qt::Key_Return:
		case Qt::Key_Enter: this->outputColor(); return;
		case Qt::Key_Escape: QCoreApplication::exit(2); return;
		default: QWidget::keyPressEvent(event); return;
		}
		QCursor::setPos(position);
		this->redrawAll();
	}

private:
	QPointF coords() const { return QPointF(this->mapFromGlobal(QCursor::pos())); }

	QPointF scale() const {
		return {double(this->frozen.width()) / std::max(1, this->width()),
		        double(this->frozen.height()) / std::max(1, this->height())};
	}

	void redrawAll() {
		for (auto* surface: g_picker.surfaces) surface->update();
	}

	QImage frozen;
};

int fail(const char* message) {
	std::fprintf(stderr, "hyprpicker: %s\n", message);
	return 1;
}

}

int main(int argc, char** argv) {
	qunsetenv("QT_QPA_PLATFORMTHEME");
	QApplication app(argc, argv);
	QCommandLineParser parser;
	parser.setApplicationDescription(u"A wlroots-compatible Wayland color picker, ported to Windows."_s);
	const QCommandLineOption autocopy({u"a"_s, u"autocopy"_s}, u"Automatically copies the output to the clipboard"_s);
	const QCommandLineOption format({u"f"_s, u"format"_s}, u"Output format (cmyk, hex, rgb, hsl, hsv)"_s, u"fmt"_s);
	const QCommandLineOption outputFormat({u"o"_s, u"output-format"_s}, u"How the output color is formatted"_s, u"fmt"_s);
	const QCommandLineOption notify({u"n"_s, u"notify"_s}, u"Sends a desktop notification when a color is picked"_s);
	const QCommandLineOption noFancy({u"b"_s, u"no-fancy"_s}, u"Disables the colored output"_s);
	const QCommandLineOption help({u"h"_s, u"help"_s}, u"Show this help message"_s);
	const QCommandLineOption renderInactive({u"r"_s, u"render-inactive"_s}, u"Render (freeze) inactive displays"_s);
	const QCommandLineOption noZoom({u"z"_s, u"no-zoom"_s}, u"Disable the zoom lens"_s);
	const QCommandLineOption quiet({u"q"_s, u"quiet"_s}, u"Disable most logs"_s);
	const QCommandLineOption verbose({u"v"_s, u"verbose"_s}, u"Enable more logs"_s);
	const QCommandLineOption noFractional({u"t"_s, u"no-fractional"_s}, u"Disable fractional scaling support"_s);
	const QCommandLineOption disablePreview({u"d"_s, u"disable-preview"_s}, u"Disable live preview of color"_s);
	const QCommandLineOption cursor({u"c"_s, u"cursor"_s}, u"Include cursor in the frozen preview"_s);
	const QCommandLineOption lowercase({u"l"_s, u"lowercase-hex"_s}, u"Outputs the hexcode in lowercase"_s);
	const QCommandLineOption version({u"V"_s, u"version"_s}, u"Print version info"_s);
	const QCommandLineOption zoomScale({u"s"_s, u"scale"_s}, u"Set the zoom scale (between 1 and 10)"_s, u"scale"_s);
	const QCommandLineOption radius({u"u"_s, u"radius"_s}, u"Set the circle radius (between 1 and 1000)"_s, u"radius"_s);
	const QCommandLineOption name({u"N"_s, u"name"_s}, u"Copies the standard color name if matched (requires -a)"_s);
	parser.addOptions({autocopy, format, outputFormat, notify, noFancy, help, renderInactive, noZoom, quiet, verbose,
	                   noFractional, disablePreview, cursor, lowercase, version, zoomScale, radius, name});
	if (!parser.parse(app.arguments())) {
		std::fprintf(stderr, "%s\n%s", qPrintable(parser.errorText()), qPrintable(parser.helpText()));
		return 1;
	}
	if (parser.isSet(help)) {
		std::printf("%s", qPrintable(parser.helpText()));
		return 0;
	}
	if (parser.isSet(version)) {
		std::printf("hyprpicker v0.4.5 (Riceport port)\n");
		return 0;
	}
	if (parser.isSet(format)) {
		const auto value = parser.value(format).toLower();
		if (value == u"cmyk") g_picker.m_bSelectedOutputMode = OUTPUT_CMYK;
		else if (value == u"hex") g_picker.m_bSelectedOutputMode = OUTPUT_HEX;
		else if (value == u"rgb") g_picker.m_bSelectedOutputMode = OUTPUT_RGB;
		else if (value == u"hsl") g_picker.m_bSelectedOutputMode = OUTPUT_HSL;
		else if (value == u"hsv") g_picker.m_bSelectedOutputMode = OUTPUT_HSV;
		else {
			std::printf("Unrecognized format %s\n", qPrintable(value));
			return 1;
		}
	}
	g_picker.m_sOutputFormat = parser.value(outputFormat).toStdString();
	g_picker.m_bCopyStandardColorName = parser.isSet(name);
	g_picker.m_bFancyOutput = !parser.isSet(noFancy);
	g_picker.m_bNotify = parser.isSet(notify);
	g_picker.m_bAutoCopy = parser.isSet(autocopy);
	g_picker.m_bRenderInactive = parser.isSet(renderInactive);
	g_picker.m_bNoZoom = parser.isSet(noZoom);
	g_picker.m_bDisablePreview = parser.isSet(disablePreview);
	g_picker.m_bUseLowerCase = parser.isSet(lowercase);
	if (parser.isSet(zoomScale)) {
		bool ok = false;
		const auto value = parser.value(zoomScale).toFloat(&ok);
		if (!ok) return fail("Invalid scale value");
		if (value < 1.0f || value > 10.0f) return fail("Scale must be between 1 and 10!");
		g_picker.m_fZoomScale = value;
	}
	if (parser.isSet(radius)) {
		bool ok = false;
		const auto value = parser.value(radius).toInt(&ok);
		if (!ok) return fail("Invalid radius value");
		if (value < 1 || value > 1000) return fail("Radius must be between 1 and 1000!");
		g_picker.m_iCircleRadius = value;
	}

	if (!_isatty(_fileno(stdout)) || qEnvironmentVariableIsSet("NO_COLOR")) g_picker.m_bFancyOutput = false;

	if (g_picker.m_sOutputFormat.empty()) {
		switch (g_picker.m_bSelectedOutputMode) {
		case OUTPUT_CMYK: g_picker.m_sOutputFormat = "{}% {}% {}% {}%"; break;
		case OUTPUT_HEX: g_picker.m_sOutputFormat = "#{}{}{}"; break;
		case OUTPUT_RGB: g_picker.m_sOutputFormat = "{} {} {}"; break;
		case OUTPUT_HSL: g_picker.m_sOutputFormat = "{} {}% {}%"; break;
		case OUTPUT_HSV: g_picker.m_sOutputFormat = "{} {}% {}%"; break;
		}
	}
	try {
		std::array<uint8_t, 4> dummy = {0, 0, 0, 0};
		(void) std::vformat(g_picker.m_sOutputFormat, std::make_format_args(dummy[0], dummy[1], dummy[2], dummy[3]));
	} catch (const std::format_error& e) {
		std::printf("Invalid --output-format: %s\n", e.what());
		return 1;
	}

	std::vector<std::unique_ptr<Surface>> surfaces;
	for (auto* screen: QGuiApplication::screens()) {
		const auto monitor = qs::windows::monitorForScreen(screen);
		if (!monitor) return fail("could not resolve a monitor");
		auto image = qs::windows::capture::CaptureThread::instance()->grabMonitor(monitor);
		if (image.isNull()) return fail("could not capture the screen");
		surfaces.push_back(std::make_unique<Surface>(screen, image.convertToFormat(QImage::Format_RGB32)));
		g_picker.surfaces.append(surfaces.back().get());
	}
	if (surfaces.empty()) return fail("no screens");
	for (const auto& surface: surfaces) surface->show();
	auto* active = QGuiApplication::screenAt(QCursor::pos());
	for (const auto& surface: surfaces) {
		if (surface->windowHandle()->screen() != active) continue;
		surface->activateWindow();
		surface->setFocus();
	}
	return app.exec();
}
