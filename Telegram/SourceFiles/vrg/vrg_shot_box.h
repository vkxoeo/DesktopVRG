/*
This file is part of VRG, a fork of Telegram Desktop.
Licensed under GPLv3 with the same exceptions as the upstream project.
*/
#pragma once

#include "vrg/vrg_shot.h"

#include "base/weak_ptr.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "ui/abstract_button.h"
#include "ui/chat/chat_theme.h"
#include "ui/effects/path_shift_gradient.h"
#include "ui/layers/generic_box.h"
#include "ui/layers/show.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "styles/style_chat.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtCore/QSaveFile>
#include <QtGui/QPainterPath>

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace Vrg::ShotBox {
namespace details {

template <typename T>
inline void AddSegmentRow(
		not_null<Ui::VerticalLayout*> container,
		const QString &title,
		std::vector<std::pair<T, QString>> items,
		T initial,
		Fn<void(T)> onChanged) {
	const auto label = container->add(
		object_ptr<Ui::FlatLabel>(
			container,
			title,
			st::defaultFlatLabel),
		QMargins(22, 10, 22, 6));
	label->setTextColorOverride(QColor(0x8c, 0x8c, 0x8c));

	const auto row = container->add(
		object_ptr<Ui::RpWidget>(container),
		QMargins(22, 0, 22, 6));
	row->resize(row->width(), 34);
	row->setMinimumHeight(34);

	auto initialIndex = 0;
	for (auto i = 0; i < int(items.size()); ++i) {
		if (items[i].first == initial) {
			initialIndex = i;
			break;
		}
	}
	const auto selected = std::make_shared<int>(initialIndex);
	const auto buttons = std::make_shared<std::vector<Ui::AbstractButton*>>();
	buttons->reserve(items.size());

	for (auto i = 0; i < int(items.size()); ++i) {
		const auto value = items[i].first;
		const auto text = items[i].second;
		const auto btn = Ui::CreateChild<Ui::AbstractButton>(row);
		btn->setCursor(style::cur_pointer);
		btn->paintRequest() | rpl::on_next([=] {
			QPainter p(btn);
			p.setRenderHint(QPainter::Antialiasing, true);
			const auto isActive = (*selected == i);
			const auto isOver = btn->isOver();
			auto bg = isActive
				? st::activeButtonBg->c
				: st::windowBgOver->c;
			if (!isActive && isOver) {
				bg = bg.lighter(115);
			}
			const auto fg = isActive
				? st::activeButtonFg->c
				: st::windowFg->c;
			const auto r = QRectF(btn->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
			p.setPen(Qt::NoPen);
			p.setBrush(bg);
			p.drawRoundedRect(r, 8.0, 8.0);

			p.setPen(fg);
			p.setFont(isActive ? st::semiboldFont : st::normalFont);
			p.drawText(btn->rect(), Qt::AlignCenter, text);
		}, btn->lifetime());
		btn->setClickedCallback([=] {
			if (*selected == i) {
				return;
			}
			*selected = i;
			for (const auto b : *buttons) {
				b->update();
			}
			onChanged(value);
		});
		btn->show();
		buttons->push_back(btn);
	}

	row->sizeValue() | rpl::on_next([=](QSize size) {
		const auto count = int(buttons->size());
		if (!count || size.width() <= 0) {
			return;
		}
		constexpr auto kGap = 6;
		const auto totalGap = kGap * (count - 1);
		const auto btnW = std::max(1, (size.width() - totalGap) / count);
		auto x = 0;
		for (auto i = 0; i < count; ++i) {
			const auto w = (i + 1 == count)
				? (size.width() - x)
				: btnW;
			(*buttons)[i]->setGeometry(x, 0, w, size.height());
			x += w + kGap;
		}
	}, row->lifetime());
}

inline void PaintCheckerboard(QPainter &p, const QRect &rect) {
	constexpr auto kCell = 8;
	const auto c1 = QColor(0x1c, 0x1c, 0x1c);
	const auto c2 = QColor(0x28, 0x28, 0x28);
	p.fillRect(rect, c1);
	for (auto y = rect.top(); y < rect.bottom() + 1; y += kCell) {
		const auto row = (y - rect.top()) / kCell;
		for (auto x = rect.left(); x < rect.right() + 1; x += kCell) {
			const auto col = (x - rect.left()) / kCell;
			if ((row + col) & 1) {
				p.fillRect(
					QRect(x, y, kCell, kCell).intersected(rect),
					c2);
			}
		}
	}
}

} // namespace details

[[nodiscard]] inline QImage RenderElements(
		const std::vector<not_null<HistoryView::Element*>> &selectedElements,
		int widgetWidth,
		not_null<Ui::ChatTheme*> theme,
		not_null<Ui::PathShiftGradient*> pathGradient,
		const Fn<HistoryView::PaintContext(QRect)> &prepareContext,
		const Fn<void()> &onFinishResize,
		const Shot::Options &options) {
	if (selectedElements.empty() || widgetWidth <= 0) {
		return {};
	}

	Shot::RenderGuard renderGuard(options);
	for (const auto &view : selectedElements) {
		view->resizeGetHeight(view->width());
	}
	const auto restoreGuard = gsl::finally([&] {
		renderGuard.finish();
		for (const auto &view : selectedElements) {
			view->resizeGetHeight(view->width());
		}
		if (onFinishResize) {
			onFinishResize();
		}
	});

	const auto padding = 16;
	const auto photoSize = st::msgPhotoSize;
	auto contentHeight = 0;
	auto minX = widgetWidth;
	auto maxX = 0;
	for (const auto &view : selectedElements) {
		contentHeight += view->height();
		const auto inner = view->innerGeometry();
		if (inner.isValid() && inner.width() > 0) {
			const auto avatarSpace = view->hasFromPhoto()
				? (photoSize + 14)
				: 12;
			const auto left = inner.x() - avatarSpace;
			const auto right = inner.x() + inner.width() + 12;
			minX = std::min(minX, left);
			maxX = std::max(maxX, right);
		}
	}
	if (contentHeight <= 0) {
		return {};
	}

	const auto fullHeight = contentHeight + 2 * padding;
	const auto fullWidth = widgetWidth;

	auto cropX = std::clamp(minX - 12, 0, fullWidth);
	auto cropRight = std::clamp(maxX + 12, 0, fullWidth);
	if (cropRight <= cropX || (cropRight - cropX) >= fullWidth - 30) {
		cropX = 0;
		cropRight = fullWidth;
	}
	const auto cropWidth = cropRight - cropX;
	if (cropWidth <= 0) {
		return {};
	}

	const auto ratio = style::DevicePixelRatio();
	auto image = QImage(
		cropWidth * ratio,
		fullHeight * ratio,
		QImage::Format_ARGB32_Premultiplied);
	image.setDevicePixelRatio(ratio);
	if (options.background == Shot::BackgroundMode::Transparent) {
		image.fill(Qt::transparent);
	} else {
		image.fill(QColor(0, 0, 0));
	}

	{
		Painter p(&image);
		p.translate(-cropX, 0);
		p.setRenderHint(QPainter::Antialiasing);
		p.setRenderHint(QPainter::SmoothPixmapTransform);
		p.setRenderHint(QPainter::TextAntialiasing);

		if (options.background == Shot::BackgroundMode::Theme) {
			const auto bgRect = QRect(cropX, 0, cropWidth, fullHeight);
			const auto &bg = theme->background();
			if (bg.colorForFill) {
				p.fillRect(bgRect, *bg.colorForFill);
			} else if (const auto req = theme->cacheBackgroundRequest(
					QSize(cropWidth, fullHeight))) {
				const auto res = Ui::CacheBackground(req);
				if (!res.image.isNull() && !res.waitingForNegativePattern) {
					p.drawImage(QPoint(cropX + res.x, res.y), res.image);
				} else {
					p.fillRect(bgRect, st::windowBg->c);
				}
			} else {
				p.fillRect(bgRect, st::windowBg->c);
			}
		}

		pathGradient->startFrame(
			0,
			fullWidth,
			std::min(st::msgMaxWidth / 2, fullWidth / 2));

		auto clip = QRect(0, 0, fullWidth, fullHeight);
		auto context = prepareContext(clip);
		context.selection = {};
		context.fullMessageSelected = false;
		context.messageSelection = nullptr;
		context.skipSelectionCheck = true;

		auto currentY = padding;
		for (size_t i = 0; i < selectedElements.size(); ++i) {
			const auto &view = selectedElements[i];
			const auto item = view->data();

			auto itemContext = context.translated(0, -currentY);
			itemContext.outbg = view->hasOutLayout();
			itemContext.selection = {};
			itemContext.fullMessageSelected = false;
			itemContext.messageSelection = nullptr;
			itemContext.skipSelectionCheck = true;

			p.save();
			p.translate(0, currentY);
			view->draw(p, itemContext);
			p.restore();

			if (options.showSender() && view->hasFromPhoto()) {
				const auto from = item->displayFrom();
				const auto nextView = (i + 1 < selectedElements.size())
					? selectedElements[i + 1].get()
					: nullptr;
				const auto nextItem = nextView ? nextView->data().get() : nullptr;
				const auto isLastFromUser = !nextItem
					|| (nextItem->displayFrom() != from)
					|| !view->isAttachedToNext();

				if (isLastFromUser && (from || options.anonymize())) {
					const auto inner = view->innerGeometry();
					const auto photoX = inner.isValid()
						? (inner.x() - photoSize - 8)
						: st::historyPhotoLeft;
					const auto photoY = currentY
						+ view->height()
						- view->marginBottom()
						- photoSize;
					if (options.anonymize()) {
						Shot::PaintAnonymousAvatar(
							p,
							photoX,
							photoY,
							photoSize,
							from ? from->id.value : 0);
					} else if (from) {
						Ui::PeerUserpicView userpicView;
						from->paintUserpic(
							p,
							userpicView,
							photoX,
							photoY,
							photoSize,
							true);
					}
				}
			}

			currentY += view->height();
		}
	}

	return image;
}

inline void ShowBox(
		std::shared_ptr<Ui::Show> show,
		Fn<QImage(const Shot::Options&)> renderShot,
		Fn<void()> onDone) {
	if (!show || !renderShot) {
		return;
	}
	show->showBox(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(QString::fromUtf8("Снимок сообщений")));
		box->setWidth(st::boxWideWidth);
		box->addTopButton(st::boxTitleClose, [=] {
			box->closeBox();
		});

		const auto state = std::make_shared<Shot::Options>(
			Shot::LoadOptions());
		const auto previewImage = std::make_shared<QImage>(
			renderShot(*state));

		const auto preview = box->verticalLayout()->add(
			object_ptr<Ui::RpWidget>(box),
			QMargins(22, 4, 22, 8));
		constexpr auto kPreviewHeight = 196;
		preview->resize(preview->width(), kPreviewHeight);
		preview->setMinimumHeight(kPreviewHeight);
		preview->paintRequest() | rpl::on_next([=] {
			QPainter p(preview);
			p.setRenderHint(QPainter::Antialiasing, true);
			p.setRenderHint(QPainter::SmoothPixmapTransform, true);

			const auto rect = preview->rect();
			QPainterPath clipPath;
			clipPath.addRoundedRect(QRectF(rect), 10.0, 10.0);
			p.save();
			p.setClipPath(clipPath);
			if (state->background == Shot::BackgroundMode::Transparent) {
				details::PaintCheckerboard(p, rect);
			} else {
				p.fillRect(rect, QColor(0x0c, 0x0c, 0x0c));
			}

			if (!previewImage->isNull()) {
				const auto inner = rect.adjusted(10, 10, -10, -10);
				const auto logicalSize = previewImage->size()
					/ previewImage->devicePixelRatio();
				auto targetSize = logicalSize;
				if (targetSize.width() > inner.width()
					|| targetSize.height() > inner.height()) {
					targetSize.scale(inner.size(), Qt::KeepAspectRatio);
				}
				const auto targetRect = QRect(
					inner.x() + (inner.width() - targetSize.width()) / 2,
					inner.y() + (inner.height() - targetSize.height()) / 2,
					targetSize.width(),
					targetSize.height());
				p.drawImage(targetRect, *previewImage);
			}
			p.restore();

			p.setPen(QPen(QColor(255, 255, 255, 28), 1.0));
			p.setBrush(Qt::NoBrush);
			p.drawRoundedRect(
				QRectF(rect).adjusted(0.5, 0.5, -0.5, -0.5),
				10.0,
				10.0);
		}, preview->lifetime());

		const auto refresh = [=] {
			Shot::SaveOptions(*state);
			*previewImage = renderShot(*state);
			preview->update();
		};

		const auto addSwitch = [&](
				const QString &label,
				bool initial,
				Fn<void(bool)> changed) {
			const auto row = box->verticalLayout()->add(
				object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(label),
					st::settingsButtonNoIcon));
			row->toggleOn(
				rpl::single(initial)
			)->toggledChanges(
			) | rpl::on_next([=](bool value) {
				changed(value);
				refresh();
			}, row->lifetime());
		};

		addSwitch(
			QString::fromUtf8("Показывать время и галочки"),
			state->showTime,
			[=](bool value) { state->showTime = value; });

		addSwitch(
			QString::fromUtf8("Все сообщения слева"),
			state->forceIncoming,
			[=](bool value) { state->forceIncoming = value; });

		details::AddSegmentRow<Shot::SenderMode>(
			box->verticalLayout(),
			QString::fromUtf8("Отправители (аватарки и имена)"),
			{
				{ Shot::SenderMode::Show, QString::fromUtf8("Показывать") },
				{ Shot::SenderMode::Hide, QString::fromUtf8("Скрыть") },
				{ Shot::SenderMode::Anonymize, QString::fromUtf8("Анонимно") },
			},
			state->senderMode,
			[=](Shot::SenderMode mode) {
				state->senderMode = mode;
				refresh();
			});

		details::AddSegmentRow<Shot::BackgroundMode>(
			box->verticalLayout(),
			QString::fromUtf8("Фон снимка"),
			{
				{ Shot::BackgroundMode::Black, QString::fromUtf8("Чёрный") },
				{ Shot::BackgroundMode::Transparent, QString::fromUtf8("Прозрачный") },
				{ Shot::BackgroundMode::Theme, QString::fromUtf8("Тема чата") },
			},
			state->background,
			[=](Shot::BackgroundMode bg) {
				state->background = bg;
				refresh();
			});

		const auto weakBox = base::make_weak(box.get());
		box->addLeftButton(rpl::single(QString::fromUtf8("Сохранить")), [=] {
			auto image = previewImage->isNull()
				? renderShot(*state)
				: *previewImage;
			if (image.isNull()) {
				return;
			}
			const auto defaultName = u"vrg_shot_%1.png"_q.arg(
				QDateTime::currentDateTime().toString(u"yyyyMMdd_HHmmss"_q));
			FileDialog::GetWritePath(
				Core::App().getFileDialogParent(),
				QString::fromUtf8("Сохранить снимок"),
				u"PNG Image (*.png)"_q,
				defaultName,
				[=, image = std::move(image)](const QString &path) {
					if (path.isEmpty()) {
						return;
					}
					QSaveFile file(path);
					if (file.open(QIODevice::WriteOnly)
						&& image.save(&file, "PNG", 90)
						&& file.commit()) {
						show->showToast(QString::fromUtf8("Снимок сохранён"));
						if (onDone) {
							onDone();
						}
						if (weakBox) {
							weakBox->closeBox();
						}
					} else {
						show->showToast(
							QString::fromUtf8("Не удалось сохранить файл"));
					}
				});
		});

		box->addButton(rpl::single(QString::fromUtf8("Копировать")), [=] {
			auto image = previewImage->isNull()
				? renderShot(*state)
				: *previewImage;
			if (!image.isNull()) {
				Shot::CopyToClipboard(std::move(image));
				show->showToast(
					QString::fromUtf8("Снимок скопирован в буфер"));
			}
			if (onDone) {
				onDone();
			}
			box->closeBox();
		});
	}));
}

} // namespace Vrg::ShotBox
