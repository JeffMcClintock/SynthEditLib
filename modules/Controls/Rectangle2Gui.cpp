// SPDX-License-Identifier: ISC
// Copyright 2007-2026 Jeff McClintock.

#include <algorithm>
#include "helpers/GmpiPluginEditor.h"

using namespace gmpi;
using namespace gmpi::drawing;
using namespace gmpi::editor;

SE_DECLARE_INIT_STATIC_FILE(Rectangle2Gui);

namespace
{
class Rectangle2Gui final : public PluginEditor, public gmpi::api::IDrawingLayer
{
	Pin<float> pinCornerRadius;
	Pin<bool> pinTopLeft;
	Pin<bool> pinTopRight;
	Pin<bool> pinBottomLeft;
	Pin<bool> pinBottomRight;
	Pin<std::string> pinTopColor;
	Pin<std::string> pinBottomColor;
	Pin<int32_t> pinLayer;

	static constexpr int32_t editorGuideLayer = 4; // drawn only where the panel can be edited
	bool editable{};

	void redraw()
	{
		if (drawingHost)
			drawingHost->invalidateRect(&bounds);
	}

	PathGeometry makeOutline(Graphics& g, float width, float height)
	{
		const float radius = std::clamp(pinCornerRadius.value, 0.0f, (std::min)(width, height) * 0.5f);

		auto geometry = g.getFactory().createPathGeometry();
		auto sink = geometry.open();

		const auto corner = [&](Point end)
		{
			sink.addArc({ end, { radius, radius }, 0.0f, SweepDirection::Clockwise, ArcSize::Small });
		};

		if (pinTopLeft.value)
		{
			sink.beginFigure({ 0.0f, radius }, FigureBegin::Filled);
			corner({ radius, 0.0f });
		}
		else
		{
			sink.beginFigure({ 0.0f, 0.0f }, FigureBegin::Filled);
		}

		if (pinTopRight.value)
		{
			sink.addLine({ width - radius, 0.0f });
			corner({ width, radius });
		}
		else
		{
			sink.addLine({ width, 0.0f });
		}

		if (pinBottomRight.value)
		{
			sink.addLine({ width, height - radius });
			corner({ width - radius, height });
		}
		else
		{
			sink.addLine({ width, height });
		}

		if (pinBottomLeft.value)
		{
			sink.addLine({ radius, height });
			corner({ 0.0f, height - radius });
		}
		else
		{
			sink.addLine({ 0.0f, height });
		}

		sink.endFigure();
		sink.close();

		return geometry;
	}

public:
	Rectangle2Gui()
	{
		const auto onChange = [this](PinBase*) { redraw(); };
		pinCornerRadius.onUpdate = onChange;
		pinTopLeft.onUpdate = onChange;
		pinTopRight.onUpdate = onChange;
		pinBottomLeft.onUpdate = onChange;
		pinBottomRight.onUpdate = onChange;
		pinTopColor.onUpdate = onChange;
		pinBottomColor.onUpdate = onChange;
		pinLayer.onUpdate = onChange;
	}

	// takes the mouse only while editing, so it never blocks a control drawn above it.
	ReturnCode hitTest(Point point, int32_t flags) override
	{
		return editable ? ReturnCode::Ok : ReturnCode::NoSupport;
	}

	ReturnCode renderLayer(drawing::api::IDeviceContext* drawingContext, int32_t layer) override
	{
		if (layer == editorGuideLayer)
		{
			editable = true; // a locked panel rebuilds the view, and us with it
			return ReturnCode::Ok;
		}

		if (layer != pinLayer.value)
			return ReturnCode::NoSupport;

		const float width = getWidth(bounds);
		const float height = getHeight(bounds);

		Graphics g(drawingContext);
		auto outline = makeOutline(g, width, height);

		const auto topColor = colorFromHexString(pinTopColor.value);
		const auto bottomColor = pinBottomColor.value.empty() ? topColor : colorFromHexString(pinBottomColor.value);

		if (pinTopColor.value == pinBottomColor.value || pinBottomColor.value.empty())
		{
			auto brush = g.createSolidColorBrush(topColor);
			g.fillGeometry(outline, brush);
		}
		else
		{
			auto brush = g.createLinearGradientBrush(Point{ 0.0f, 0.0f }, Point{ 0.0f, height }, topColor, bottomColor);
			g.fillGeometry(outline, brush);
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

auto r = gmpi::Register<Rectangle2Gui>::withXml(R"XML(
<?xml version="1.0" encoding="UTF-8"?>
<Plugin id="SE Rectangle2" name="Rectangle" category="Sub-Controls">
    <GUI graphicsApi="GmpiGui">
        <Pin name="Corner Radius" datatype="float" default="10" isMinimised="true"/>
        <Pin name="Top Left" datatype="bool" default="1" isMinimised="true"/>
        <Pin name="Top Right" datatype="bool" default="1" isMinimised="true"/>
        <Pin name="Bottom Left" datatype="bool" default="1" isMinimised="true"/>
        <Pin name="Bottom Right" datatype="bool" default="1" isMinimised="true"/>
        <Pin name="Top Color" datatype="string" default="FF9A9AAA"/>
        <Pin name="Bottom Color" datatype="string" default="FF858595"/>
        <Pin name="Layer" datatype="enum" default="-2" metadata="Background=-2,Shadow=-1,Normal=0,Glow=1" isMinimised="true"/>
    </GUI>
</Plugin>
)XML");
}
