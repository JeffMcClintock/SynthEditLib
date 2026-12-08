// SPDX-License-Identifier: ISC
// Copyright 2007-2026 Jeff McClintock.

#include "helpers/GmpiPluginEditor.h"
#include <algorithm>
#include <cmath>

using namespace gmpi;
using namespace gmpi::drawing;
using namespace gmpi::editor;

class StructureGroupGui final : public PluginEditor, public gmpi::api::IDrawingLayer
{
	Pin<std::string> pinText;
	Pin<std::string> pinColor;

	TextFormat textFormat;
	float headerHeight = minHeaderHeight;
	bool headerDirty = true;

	static constexpr float minHeaderHeight = 34.0f; // one line of title
	static constexpr int32_t backgroundLayer = -2; // under every cable and module, whatever the Z-order

	void redraw()
	{
		if (drawingHost)
			drawingHost->invalidateRect(&bounds);
	}

	TextFormat& getTextFormat()
	{
		if (!textFormat && drawingHost)
		{
			Factory factory;
			gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
			drawingHost->getDrawingFactory(unknown.put());
			if (unknown)
				unknown->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory));

			if (AccessPtr::get(factory))
			{
				const std::string_view families[] = { "Arial" };
				textFormat = factory.createTextFormat(18.0f, families, FontWeight::DemiBold, FontStyle::Normal, FontStretch::Normal, FontFlags::SystemHeight);
			}
		}
		return textFormat;
	}

	// the header grows to fit the title, word-wrapped to the group's width.
	float getHeaderHeight()
	{
		if (headerDirty && getWidth(bounds) > 0.0f)
		{
			if (auto& format = getTextFormat())
			{
				const auto lineHeight = format.getTextExtentU("A").height;
				const auto textHeight = format.getTextExtentU(pinText.value, getWidth(bounds)).height;
				headerHeight = minHeaderHeight + (std::max)(0.0f, std::ceil(textHeight - lineHeight));
				headerDirty = false;
			}
		}
		return headerHeight;
	}

	Color getColor() const
	{
		std::string_view s = pinColor.value;
		if (!s.empty() && s[0] == '#') // legacy leading hash
			s.remove_prefix(1);

		return colorFromHexString(s);
	}

public:
	StructureGroupGui()
	{
		pinText.onUpdate  = [this](PinBase*) { headerDirty = true; redraw(); };
		pinColor.onUpdate = [this](PinBase*) { redraw(); };
	}

	ReturnCode arrange(const Rect* finalRect) override
	{
		headerDirty = true;
		return PluginEditor::arrange(finalRect);
	}

	// only the header is clickable. NoSupport is a hard miss, so drags in the body lasso the modules inside.
	ReturnCode hitTest(Point point, int32_t flags) override
	{
		return point.y < getHeaderHeight() ? ReturnCode::Ok : ReturnCode::NoSupport;
	}

	ReturnCode renderLayer(drawing::api::IDeviceContext* drawingContext, int32_t layer) override
	{
		if (layer != backgroundLayer)
			return ReturnCode::NoSupport;

		Graphics g(drawingContext);
		ClipDrawingToBounds clip(g, bounds);

		auto headerRect = bounds;
		headerRect.bottom = (std::min)(bounds.bottom, bounds.top + getHeaderHeight());

		auto brush = g.createSolidColorBrush(getColor());
		g.fillRectangle(bounds, brush);

		brush.setColor(colorFromHex(0x767373u, 0x88 / 255.0f));
		g.fillRectangle(headerRect, brush);

		if (auto& format = getTextFormat())
		{
			brush.setColor(Colors::White);
			g.drawTextU(pinText.value, format, headerRect, brush, DrawTextOptions::Clip);
		}

		return ReturnCode::Ok;
	}

	int32_t addRef() override { return PluginEditor::addRef(); }
	int32_t release() override { return PluginEditor::release(); }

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
auto r = gmpi::Register<StructureGroupGui>::withXml(R"XML(
<?xml version="1.0" encoding="UTF-8"?>
<Plugin id="SE Structure Group2" name="Structure Group" category="Controls">
    <GUI graphicsApi="GmpiGui" DisplayOnPanel="false">
        <Pin name="Text" datatype="string" default="Structure Group" isMinimised="true"/>
        <Pin name="Color" datatype="string" default="40575CDB" isMinimised="true"/>
    </GUI>
</Plugin>
)XML");
}
