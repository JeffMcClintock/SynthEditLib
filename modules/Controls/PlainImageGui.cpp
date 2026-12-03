// SPDX-License-Identifier: ISC
// Copyright 2007-2026 Jeff McClintock.

#include <algorithm>
#include "se_filesystem.h"
#include "helpers/GmpiPluginEditor.h"
#include "helpers/ImageCache.h"
#include "Extensions/EmbeddedFile.h"

using namespace gmpi;
using namespace gmpi::drawing;
using namespace gmpi::editor;

SE_DECLARE_INIT_STATIC_FILE(PlainImageGui2);

class PlainImageGui final : public PluginEditor, public gmpi::api::IDrawingLayer, gmpi_helper::ImageCacheClient
{
	Pin<std::string> pinFilename;
	Pin<int32_t> pinStretchMode;
	Pin<int32_t> pinLayer;
	Pin<std::string> pinColor; // set: a solid colour in place of the image, as hex (a panel's Brush)

	Bitmap bitmap_;
	gmpi_helper::ImageMetadata* bitmapMetadata_ = nullptr;

	enum class StretchMode { Fixed, Tiled, Stretch };

	void redraw()
	{
		if (drawingHost)
			drawingHost->invalidateRect(&bounds);
	}

	void onSetFilename()
	{
		assert(drawingHost);
		bitmap_ = {};

		if (pinFilename.value.empty()) // a colour instead
		{
			drawingHost->invalidateMeasure();
			redraw();
			return;
		}

		// Example: How to load a skin image.
		ReturnString fullFilename;

		// get the extensions for SynthEdit.
		if(auto synthEdit = drawingHost.as<synthedit::IEmbeddedFileSupport>())
		{
			// SynthEdit needs to know the file type to search for it. If the filename doesn't have an extension, add .png as a default.
			// SynthEdit will still find .bpm and .jpg files if .png is added, but not if no extension is provided.
			se_fs::path filename(pinFilename.value);
			if(!filename.has_extension())
				filename.replace_extension(".png");

			// Locate the full path of the file (typically in the current skin folder)
			if(synthEdit->findResourceUri(filename.string().c_str(), &fullFilename) == ReturnCode::Ok)
			{
				// register the image for export to plugins.
				synthEdit->registerResourceUri(fullFilename.c_str());
			}
		}

		gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
		drawingHost->getDrawingFactory(unknown.put());
		auto factory = unknown.as<gmpi::drawing::api::IFactory>();

		assert(factory);

		bitmap_ = GetImage(factory.get(), fullFilename.c_str(), nullptr, &bitmapMetadata_);

		drawingHost->invalidateMeasure();

		redraw();
	}

	void onSetMode()
	{
		if (drawingHost)
			drawingHost->invalidateMeasure();
	}

public:
	PlainImageGui()
	{
		pinFilename.onUpdate = [this](PinBase*) { onSetFilename(); };
		pinStretchMode.onUpdate = [this](PinBase*) { onSetMode(); };
		pinLayer.onUpdate = [this](PinBase*) { redraw(); };
		pinColor.onUpdate = [this](PinBase*) { redraw(); };
	}

	int32_t addRef() override
	{
		return PluginEditor::addRef();
	}

	int32_t release() override
	{
		return PluginEditor::release();
	}

	ReturnCode measure(const Size* availableSize, Size* returnDesiredSize) override
	{
		switch (pinStretchMode.value)
		{
		case (int)StretchMode::Fixed:
			if (!bitmap_)
			{
				*returnDesiredSize = Size{ 10.0f, 10.0f };
			}
			else
			{
				auto fs = bitmapMetadata_->getPaddedFrameSize();
				returnDesiredSize->width = fs.width;
				returnDesiredSize->height = fs.height;
			}
			break;

		case (int)StretchMode::Tiled:
		case (int)StretchMode::Stretch:
			*returnDesiredSize = *availableSize;
			break;
		}

		return ReturnCode::Ok;
	}

	ReturnCode renderLayer(drawing::api::IDeviceContext* drawingContext, int32_t layer) override
	{
		if (layer != pinLayer.value)
			return ReturnCode::NoSupport;

		Graphics g(drawingContext);

		if (!pinColor.value.empty())
		{
			auto brush = g.createSolidColorBrush(colorFromHexString(pinColor.value));
			g.fillRectangle(Rect{ 0.0f, 0.0f, bounds.right - bounds.left, bounds.bottom - bounds.top }, brush);
			return ReturnCode::Ok;
		}

		if (!bitmap_)
		{
			auto fallbackBrush = g.createSolidColorBrush(Colors::Gray);
			g.fillRectangle(bounds, fallbackBrush);
			return ReturnCode::Ok;
		}

		auto bitmapSize = bitmap_.getSize();
		Rect bitmapRect{ 0.0f, 0.0f, static_cast<float>(bitmapSize.width), static_cast<float>(bitmapSize.height) };

		switch (pinStretchMode.value)
		{
		case (int)StretchMode::Fixed:
		{
			bitmapRect.right = (std::min)(bitmapRect.right, bounds.right - bounds.left);
			bitmapRect.bottom = (std::min)(bitmapRect.bottom, bounds.bottom - bounds.top);
			g.drawBitmap(bitmap_, bitmapRect, bitmapRect);
		}
		break;

		case (int)StretchMode::Tiled:
		{
			auto brush = g.createBitmapBrush(bitmap_);
			Rect localRect{ 0.0f, 0.0f, bounds.right - bounds.left, bounds.bottom - bounds.top };
			g.fillRectangle(localRect, brush);
		}
		break;

		case (int)StretchMode::Stretch:
		{
			Rect localRect{ 0.0f, 0.0f, bounds.right - bounds.left, bounds.bottom - bounds.top };
			g.drawBitmap(bitmap_, localRect, bitmapRect);
		}
		break;
		}

		return ReturnCode::Ok;
	}

	ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
	{
		*returnInterface = {};

		if ((*iid) == gmpi::api::IDrawingLayer::guid)
		{
			*returnInterface = static_cast<gmpi::api::IDrawingLayer*>(this);
			PluginEditor::addRef();
			return ReturnCode::Ok;
		}

		return PluginEditor::queryInterface(iid, returnInterface);
	}
};

namespace
{
auto r = gmpi::Register<PlainImageGui>::withXml(R"XML(
<?xml version="1.0" encoding="UTF-8"?>
<Plugin id="SE Background Image" name="Background Image" category="Debug">
	<GUI>
		<Pin name="Filename" datatype="string" default="background" metadata="bmp"/>
		<Pin name="Stretch Mode" datatype="enum" metadata="Fixed,Tiled,Stretch"/>
		<Pin name="Layer" datatype="enum" default="-2" metadata="Background=-2,Shadow=-1,Normal=0,Glow=1"/>
		<Pin name="Color" datatype="string"/>
	</GUI>
</Plugin>
)XML");
}
