/*
This file is part of VRG, a fork of Telegram Desktop.
Licensed under GPLv3 with the same exceptions as the upstream project.
*/
#pragma once

#include "crl/crl_async.h"
#include "crl/crl_on_main.h"
#include "vrg/vrg_conf.h"

#include <QtCore/QBuffer>
#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QMimeData>
#include <QtGui/QClipboard>
#include <QtGui/QColor>
#include <QtGui/QFont>
#include <QtGui/QGuiApplication>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPen>

namespace Vrg {

class Shot final {
public:
	enum class SenderMode {
		Show,
		Hide,
		Anonymize,
	};

	enum class BackgroundMode {
		Black,
		Transparent,
		Theme,
	};

	struct Options {
		bool showTime = false;
		bool forceIncoming = true;
		SenderMode senderMode = SenderMode::Show;
		BackgroundMode background = BackgroundMode::Black;

		[[nodiscard]] bool showSender() const {
			return senderMode != SenderMode::Hide;
		}
		[[nodiscard]] bool anonymize() const {
			return senderMode == SenderMode::Anonymize;
		}
	};

	class RenderGuard final {
	public:
		explicit RenderGuard(const Options &options) {
			BeginRender(options);
		}
		RenderGuard(const RenderGuard &) = delete;
		RenderGuard &operator=(const RenderGuard &) = delete;
		~RenderGuard() {
			finish();
		}

		void finish() {
			if (_active) {
				_active = false;
				EndRender();
			}
		}

	private:
		bool _active = true;
	};

	[[nodiscard]] static Options LoadOptions() {
		Options result;
		result.showTime = Conf::Bool(u"shot_show_time"_q, false);
		result.forceIncoming = Conf::Bool(u"shot_force_incoming"_q, true);

		const auto sender = Conf::Str(u"shot_sender_mode"_q);
		if (sender == u"hide"_q) {
			result.senderMode = SenderMode::Hide;
		} else if (sender == u"anon"_q) {
			result.senderMode = SenderMode::Anonymize;
		} else {
			result.senderMode = SenderMode::Show;
		}

		const auto bg = Conf::Str(u"shot_bg"_q);
		if (bg == u"transparent"_q) {
			result.background = BackgroundMode::Transparent;
		} else if (bg == u"theme"_q) {
			result.background = BackgroundMode::Theme;
		} else {
			result.background = BackgroundMode::Black;
		}
		return result;
	}

	static void SaveOptions(const Options &options) {
		Conf::SetBool(u"shot_show_time"_q, options.showTime);
		Conf::SetBool(u"shot_force_incoming"_q, options.forceIncoming);

		const auto senderStr = (options.senderMode == SenderMode::Hide)
			? u"hide"_q
			: (options.senderMode == SenderMode::Anonymize)
			? u"anon"_q
			: u"show"_q;
		Conf::Set(u"shot_sender_mode"_q, senderStr);

		const auto bgStr = (options.background == BackgroundMode::Transparent)
			? u"transparent"_q
			: (options.background == BackgroundMode::Theme)
			? u"theme"_q
			: u"black"_q;
		Conf::Set(u"shot_bg"_q, bgStr);
	}

	static void BeginRender(const Options &options) {
		Rendering() = true;
		ActiveOptions() = options;
		AnonMap().clear();
	}

	static void EndRender() {
		Rendering() = false;
		AnonMap().clear();
	}

	[[nodiscard]] static bool IsRendering() {
		return Rendering();
	}

	[[nodiscard]] static bool HideTime() {
		return Rendering() && !ActiveOptions().showTime;
	}

	[[nodiscard]] static bool ForceIncoming() {
		return Rendering() && ActiveOptions().forceIncoming;
	}

	[[nodiscard]] static bool ShowSender() {
		return Rendering() && ActiveOptions().showSender();
	}

	[[nodiscard]] static bool HideSender() {
		return Rendering() && !ActiveOptions().showSender();
	}

	[[nodiscard]] static bool Anonymize() {
		return Rendering() && ActiveOptions().anonymize();
	}

	[[nodiscard]] static int AnonymizedIndex(uint64 peerId) {
		if (!peerId) {
			return 0;
		}
		auto &map = AnonMap();
		const auto it = map.constFind(peerId);
		if (it != map.constEnd()) {
			return it.value();
		}
		const auto idx = int(map.size()) + 1;
		map.insert(peerId, idx);
		return idx;
	}

	[[nodiscard]] static QString AnonymizedName(uint64 peerId) {
		const auto idx = AnonymizedIndex(peerId);
		return idx > 0
			? (QString::fromUtf8("Участник ") + QString::number(idx))
			: QString::fromUtf8("Участник");
	}

	static void PaintAnonymousAvatar(
			QPainter &p,
			int x,
			int y,
			int size,
			uint64 peerId) {
		static constexpr QRgb kPalette[] = {
			0xff2b2b2b,
			0xff3c3c3c,
			0xff4d4d4d,
			0xff5e5e5e,
		};
		const auto idx = AnonymizedIndex(peerId);
		const auto fill = QColor(
			kPalette[(idx > 0 ? (idx - 1) : 0) % 4]);

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto rect = QRectF(x, y, size, size).adjusted(0.5, 0.5, -0.5, -0.5);
		p.setBrush(fill);
		p.setPen(QPen(QColor(255, 255, 255, 48), 1.0));
		p.drawEllipse(rect);

		auto font = p.font();
		font.setPixelSize(std::max(11, size * 42 / 100));
		font.setBold(true);
		p.setFont(font);
		p.setPen(QColor(0xff, 0xff, 0xff));
		p.drawText(
			QRectF(x, y, size, size),
			Qt::AlignCenter,
			idx > 0 ? QString::number(idx) : u"?"_q);
		p.restore();
	}

	static void CopyToClipboard(QImage image) {
		if (image.isNull()) {
			return;
		}
		crl::async([image = std::move(image)] {
			auto bytes = QByteArray();
			bytes.reserve(image.sizeInBytes() / 8);
			auto buffer = QBuffer(&bytes);
			buffer.open(QIODevice::WriteOnly);
			image.save(&buffer, "PNG", 90);
			crl::on_main([image, bytes = std::move(bytes)]() mutable {
				const auto data = new QMimeData();
				data->setImageData(image);
				data->setData(u"image/png"_q, std::move(bytes));
				QGuiApplication::clipboard()->setMimeData(data);
			});
		});
	}

private:
	static bool &Rendering() {
		static bool rendering = false;
		return rendering;
	}

	static Options &ActiveOptions() {
		static Options options;
		return options;
	}

	static QHash<uint64, int> &AnonMap() {
		static QHash<uint64, int> map;
		return map;
	}
};

}
