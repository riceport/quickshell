#include <algorithm>
#include <array>
#include <cstring>
#include <utility>

#include <qbytearray.h>
#include <qimage.h>
#include <qimageiohandler.h>
#include <qiodevice.h>
#include <qplugin.h>
#include <qsize.h>
#include <qvariant.h>

#include <rgbcx.h>

namespace {

constexpr std::array<quint8, 12> KTX_IDENTIFIER = {0xAB, 'K', 'T', 'X', ' ', '1', '1', 0xBB, '\r', '\n', 0x1A, '\n'};
constexpr quint32 KTX_ENDIAN = 0x04030201;
constexpr quint32 GL_BC3 = 0x83F3;
constexpr qint64 BLOCK_BYTES = 16;
constexpr int MAX_SIDE = 16384;

struct KtxHeader {
	std::array<quint8, 12> identifier;
	quint32 endianness;
	quint32 glType;
	quint32 glTypeSize;
	quint32 glFormat;
	quint32 glInternalFormat;
	quint32 glBaseInternalFormat;
	quint32 pixelWidth;
	quint32 pixelHeight;
	quint32 pixelDepth;
	quint32 numberOfArrayElements;
	quint32 numberOfFaces;
	quint32 numberOfMipmapLevels;
	quint32 bytesOfKeyValueData;
};

static_assert(sizeof(KtxHeader) == 64);

bool readHeader(const QByteArray& bytes, KtxHeader& header) {
	if (bytes.size() < static_cast<qsizetype>(sizeof(KtxHeader))) return false;
	std::memcpy(&header, bytes.constData(), sizeof(KtxHeader));
	return header.identifier == KTX_IDENTIFIER && header.endianness == KTX_ENDIAN
	    && header.glInternalFormat == GL_BC3 && header.pixelWidth > 0 && header.pixelHeight > 0
	    && header.pixelWidth <= MAX_SIDE && header.pixelHeight <= MAX_SIDE && header.pixelDepth <= 1
	    && header.numberOfFaces == 1;
}

bool looksLikeKtx(QIODevice* device) {
	if (device == nullptr) return false;
	KtxHeader header {};
	return readHeader(device->peek(sizeof(KtxHeader)), header);
}

class KtxImageHandler: public QImageIOHandler {
public:
	bool canRead() const override {
		if (!looksLikeKtx(this->device())) return false;
		this->setFormat("ktx");
		return true;
	}

	bool read(QImage* image) override {
		KtxHeader header {};
		if (!readHeader(this->device()->read(sizeof(KtxHeader)), header)) return false;
		if (this->device()->skip(header.bytesOfKeyValueData) != header.bytesOfKeyValueData) return false;

		quint32 imageSize = 0;
		if (this->device()->read(reinterpret_cast<char*>(&imageSize), sizeof(imageSize)) != sizeof(imageSize))
			return false;

		const int width = static_cast<int>(header.pixelWidth);
		const int height = static_cast<int>(header.pixelHeight);
		const int blocksW = (width + 3) / 4;
		const int blocksH = (height + 3) / 4;
		const auto expected = static_cast<qint64>(blocksW) * blocksH * BLOCK_BYTES;
		if (imageSize < expected) return false;

		const auto blocks = this->device()->read(expected);
		if (blocks.size() != expected) return false;

		QImage out(width, height, QImage::Format_RGBA8888_Premultiplied);
		if (out.isNull()) return false;

		const auto* src = reinterpret_cast<const quint8*>(blocks.constData());
		alignas(16) quint8 pixels[64];
		for (int by = 0; by < blocksH; ++by) {
			for (int bx = 0; bx < blocksW; ++bx, src += BLOCK_BYTES) {
				rgbcx::unpack_bc3(src, pixels);
				const int rows = std::min(4, height - by * 4);
				const int cols = std::min(4, width - bx * 4);
				for (int y = 0; y < rows; ++y) {
					auto* line = out.scanLine(by * 4 + y) + static_cast<qsizetype>(bx) * 16;
					std::memcpy(line, pixels + static_cast<qsizetype>(y) * 16, static_cast<size_t>(cols) * 4);
				}
			}
		}

		*image = std::move(out);
		return true;
	}

	bool supportsOption(ImageOption option) const override { return option == Size; }

	QVariant option(ImageOption option) const override {
		if (option != Size) return {};
		KtxHeader header {};
		if (!readHeader(this->device()->peek(sizeof(KtxHeader)), header)) return {};
		return QSize(static_cast<int>(header.pixelWidth), static_cast<int>(header.pixelHeight));
	}
};

} // namespace

class QsKtxImagePlugin: public QImageIOPlugin {
	Q_OBJECT;
	Q_PLUGIN_METADATA(IID QImageIOHandlerFactoryInterface_iid FILE "ktx_image_plugin.json");

public:
	[[nodiscard]] Capabilities capabilities(QIODevice* device, const QByteArray& format) const override {
		if (format == "ktx") return CanRead;
		if (!format.isEmpty() || device == nullptr || !device->isOpen()) return {};
		return looksLikeKtx(device) ? Capabilities(CanRead) : Capabilities();
	}

	[[nodiscard]] QImageIOHandler* create(QIODevice* device, const QByteArray& format) const override {
		auto* handler = new KtxImageHandler();
		handler->setDevice(device);
		handler->setFormat(format);
		return handler;
	}
};

#include "ktx_image_plugin.moc"
