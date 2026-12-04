
#include <random>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <iostream>
#include "ContainerView.h"
#include "UgDatabase.h"
#include "modules/shared/unicode_conversion.h"
#include "RawConversions.h"
#include "ModuleView.h"
#include "ConnectorView.h"
#include "SubViewPanel.h"
#include "tinyxml/tinyxml.h"
#include "BundleInfo.h"
#include "gmpi_drawing_conversions.h"

using namespace std;
using namespace gmpi;
using namespace gmpi::drawing;
using namespace legacy_converters;

namespace
{
	// Figma's toolbar: a white bar 48 DIPs high, 13 DIP corners, 8 DIP padding, 32 DIP buttons holding 24 DIP icons, 12 DIPs off the bottom.
	constexpr float kToolsPadding = 8.0f;
	constexpr float kToolSize = 32.0f;
	constexpr float kToolGap = 8.0f;
	constexpr float kToolsRadius = 13.0f;
	constexpr float kToolRadius = 5.0f;
	constexpr float kToolsMargin = 12.0f;
	constexpr float kIconSize = 24.0f;

	// a fountain pen's nib, pointing down and left.
	void drawPenIcon(Graphics& g, const SolidColorBrush& brush)
	{
		const auto transform = g.getTransform();
		g.setTransform(makeRotation(3.14159265f * 0.25f, { kIconSize * 0.5f, kIconSize * 0.5f }) * transform);

		auto nib = g.getFactory().createPathGeometry();
		{
			auto sink = nib.open();
			sink.beginFigure({ 12.0f, 21.0f });
			sink.addLine({ 6.5f, 12.5f });
			sink.addQuadraticBezier({ { 6.0f, 11.5f }, { 6.8f, 10.5f } });
			sink.addLine({ 9.0f, 7.0f });
			sink.addLine({ 15.0f, 7.0f });
			sink.addLine({ 17.2f, 10.5f });
			sink.addQuadraticBezier({ { 18.0f, 11.5f }, { 17.5f, 12.5f } });
			sink.endFigure(FigureEnd::Closed);
			sink.close();
		}
		g.drawGeometry(nib, brush, 1.0f);
		g.drawLine({ 12.0f, 21.0f }, { 12.0f, 14.6f }, brush, 1.0f); // the slit
		g.drawCircle({ 12.0f, 13.0f }, 1.6f, brush, 1.0f);
		g.fillRectangle({ 9.0f, 4.0f, 15.0f, 5.5f }, brush);

		g.setTransform(transform);
	}

	// a capital T with serifs.
	void drawTextIcon(Graphics& g, const SolidColorBrush& brush)
	{
		const gmpi::drawing::Point outline[] =
		{
			{ 5.0f, 4.5f }, { 19.0f, 4.5f }, { 19.0f, 8.0f }, { 17.5f, 8.0f }, { 17.5f, 6.0f }, { 12.75f, 6.0f }, { 12.75f, 18.0f }, { 15.0f, 18.0f },
			{ 15.0f, 19.5f }, { 9.0f, 19.5f }, { 9.0f, 18.0f }, { 11.25f, 18.0f }, { 11.25f, 6.0f }, { 6.5f, 6.0f }, { 6.5f, 8.0f }, { 5.0f, 8.0f },
		};

		auto glyph = g.getFactory().createPathGeometry();
		{
			auto sink = glyph.open();
			sink.beginFigure(outline[0], FigureBegin::Filled);
			sink.addLines({ outline + 1, std::size(outline) - 1 });
			sink.endFigure(FigureEnd::Closed);
			sink.close();
		}
		g.fillGeometry(glyph, brush);
	}

	// a pointer arrow.
	void drawMoveIcon(Graphics& g, const SolidColorBrush& brush)
	{
		const gmpi::drawing::Point outline[] =
		{
			{ 8.0f, 4.0f }, { 8.0f, 18.6f }, { 11.3f, 15.5f }, { 13.5f, 20.3f }, { 15.6f, 19.4f }, { 13.4f, 14.6f }, { 18.0f, 14.6f },
		};

		auto arrow = g.getFactory().createPathGeometry();
		{
			auto sink = arrow.open();
			sink.beginFigure(outline[0]);
			sink.addLines({ outline + 1, std::size(outline) - 1 });
			sink.endFigure(FigureEnd::Closed);
			sink.close();
		}
		g.drawGeometry(arrow, brush, 1.0f);
	}

	// an open hand, fingers up, thumb out to the left.
	void drawHandIcon(Graphics& g, const SolidColorBrush& brush)
	{
		constexpr float knuckles = 12.0f;
		const gmpi::drawing::Size tip{ 1.25f, 1.25f };
		const auto over = [&](GeometrySink& sink, gmpi::drawing::Point to) { sink.addArc({ to, tip, 0.0f, SweepDirection::Clockwise, ArcSize::Small }); };

		auto hand = g.getFactory().createPathGeometry();
		{
			auto sink = hand.open();
			sink.beginFigure({ 7.5f, 13.5f });
			sink.addLine({ 7.5f, 7.25f });
			over(sink, { 10.0f, 7.25f });
			sink.addLine({ 10.0f, knuckles }); // each finger's edge runs down to the knuckles and back
			sink.addLine({ 10.0f, 5.75f });
			over(sink, { 12.5f, 5.75f });
			sink.addLine({ 12.5f, knuckles });
			sink.addLine({ 12.5f, 6.75f });
			over(sink, { 15.0f, 6.75f });
			sink.addLine({ 15.0f, knuckles });
			sink.addLine({ 15.0f, 8.75f });
			over(sink, { 17.5f, 8.75f });
			sink.addLine({ 17.5f, 15.0f });
			sink.addQuadraticBezier({ { 17.5f, 20.5f }, { 12.5f, 20.5f } });
			sink.addLine({ 11.0f, 20.5f });
			sink.addQuadraticBezier({ { 9.0f, 20.5f }, { 7.6f, 18.6f } });
			sink.addLine({ 4.6f, 14.6f });
			sink.addArc({ { 6.4f, 13.2f }, { 1.2f, 1.2f }, 0.0f, SweepDirection::Clockwise, ArcSize::Small });
			sink.addLine({ 7.5f, 14.3f });
			sink.endFigure(FigureEnd::Closed);
			sink.close();
		}
		g.drawGeometry(hand, brush, 1.0f);
	}

	struct DrawingTool
	{
		const wchar_t* moduleId; // none: a mode, what a left-drag does
		const char* toolTip;
		void (*drawIcon)(Graphics&, const SolidColorBrush&); // in a kIconSize square
	};

	const DrawingTool drawingTools[] =
	{
		{ nullptr, "Move: select and drag modules", drawMoveIcon },
		{ nullptr, "Hand: drag to pan the view", drawHandIcon },
		{ L"SE: PathEditor", "Pen: draw a new Vector Path", drawPenIcon },
		{ L"SE: VectorText", "Text: type new Text", drawTextIcon },
	};
	constexpr int drawingToolCount = static_cast<int>(std::size(drawingTools));
	constexpr int kMoveTool = 0;
	constexpr int kHandTool = 1;
}

namespace SE2
{
	gmpi::drawing::Rect ContainerViewPanel::drawingToolsRect() const
	{
		const float width = 2.0f * kToolsPadding + drawingToolCount * kToolSize + (drawingToolCount - 1) * kToolGap;
		const float height = 2.0f * kToolsPadding + kToolSize;
		const float left = roundf((drawingBounds.left + drawingBounds.right - width) * 0.5f);
		const float bottom = roundf(drawingBounds.bottom - kToolsMargin);
		return { left, bottom - height, left + width, bottom };
	}

	std::vector<gmpi::drawing::Rect> ContainerViewPanel::drawingToolRects() const
	{
		std::vector<gmpi::drawing::Rect> tools;
		const auto bar = drawingToolsRect();
		for (int i = 0; i < drawingToolCount; ++i)
		{
			const float left = bar.left + kToolsPadding + i * (kToolSize + kToolGap);
			tools.push_back({ left, bar.top + kToolsPadding, left + kToolSize, bar.top + kToolsPadding + kToolSize });
		}
		return tools;
	}

	int ContainerViewPanel::drawingToolAt(gmpi::drawing::Point point) const
	{
		const auto tools = drawingToolRects();
		for (int i = 0; i < static_cast<int>(tools.size()); ++i)
		{
			if (pointInRect(point, tools[i]))
				return i;
		}
		return -1;
	}

	// The bar takes the pointer, except from a gesture begun elsewhere passing over it.
	bool ContainerViewPanel::overDrawingTools(gmpi::drawing::Point point) const
	{
		const bool gesture = mouseCaptureObject || isDraggingModules || isPanning || !draggingNewModuleId.empty();
		return drawingToolsShown() && !gesture && pointInRect(point, drawingToolsRect());
	}

	void ContainerViewPanel::invalidateDrawingTools()
	{
		const auto r = inflateRect(drawingToolsRect(), 12.0f); // and its shadow
		invalidateRect(&r);
	}

	void ContainerViewPanel::setHoveredTool(int tool)
	{
		if (tool != hoveredTool)
		{
			hoveredTool = tool;
			invalidateDrawingTools();
		}
	}

	void ContainerViewPanel::renderDrawingTools(Graphics& g)
	{
		const auto bar = drawingToolsRect();

		// Figma's three CSS box-shadows. A blur is drawn as rings fading out across twice its width.
		constexpr struct { float offsetY, blur, opacity; } shadows[] = { { 0.0f, 1.0f, 0.18f }, { 3.0f, 8.0f, 0.1f }, { 1.0f, 3.0f, 0.1f } };
		for (const auto& shadow : shadows)
		{
			const int rings = static_cast<int>(ceilf(2.0f * shadow.blur));
			auto brush = g.createSolidColorBrush(Color{ 0.0f, 0.0f, 0.0f, shadow.opacity / rings });
			for (int i = 0; i < rings; ++i)
			{
				const float spread = shadow.blur * (2.0f * (i + 0.5f) / rings - 1.0f);
				const float radius = (std::max)(0.0f, kToolsRadius + spread);
				g.fillRoundedRectangle({ inflateRect(offsetRect(bar, { 0.0f, shadow.offsetY }), spread), radius, radius }, brush);
			}
		}

		auto brush = g.createSolidColorBrush(Colors::White);
		g.fillRoundedRectangle({ bar, kToolsRadius, kToolsRadius }, brush);

		const auto transform = g.getTransform();
		const auto tools = drawingToolRects();
		const int mode = handTool ? kHandTool : kMoveTool;
		for (int i = 0; i < drawingToolCount; ++i)
		{
			const auto& r = tools[i];
			if (i == mode) // Figma's blue
			{
				brush.setColor(colorFromHex(0x0D99FFu));
				g.fillRoundedRectangle({ r, kToolRadius, kToolRadius }, brush);
			}
			else if (i == hoveredTool) // Figma's 5% black over white, opaque: this view blends in linear light
			{
				brush.setColor(colorFromHex(i == pressedTool ? 0xE6E6E6u : 0xF2F2F2u));
				g.fillRoundedRectangle({ r, kToolRadius, kToolRadius }, brush);
			}

			const float inset = (kToolSize - kIconSize) * 0.5f;
			brush.setColor(i == mode ? Colors::White : Colors::Black);
			g.setTransform(makeTranslation(r.left + inset, r.top + inset) * transform);
			drawingTools[i].drawIcon(g, brush);
			g.setTransform(transform);
		}
	}

	// Move or Hand: what a left-drag does from now on. Otherwise adds the tool's module in the middle of the view, then
	// has it start editing, as if dropped there and double-clicked.
	void ContainerViewPanel::useDrawingTool(int tool)
	{
		handTool = tool == kHandTool; // a new module is edited with the Move tool
		invalidateDrawingTools();
		if (!drawingTools[tool].moduleId)
			return;

		const auto centre = getCenter();
		const float half = newModuleSize * 0.5f;
		const auto handle = Presenter()->AddModule(drawingTools[tool].moduleId, { centre.x - half, centre.y - half });
		if (handle < 0)
			return;

		Presenter()->RefreshView(); // now, not on the next tick: the module has to be built to start editing
		if (auto* module = Presenter()->HandleToObject(handle))
			module->beginEditing();
	}

	gmpi::ReturnCode ContainerViewPanel::onPointerDown(gmpi::drawing::Point point, int32_t flags)
	{
		if (!overDrawingTools(point))
			return TopView::onPointerDown(point, flags);

		ViewBase::setHover(false);
		if (flags & static_cast<int32_t>(gmpi::api::PointerFlags::FirstButton))
		{
			pressedTool = drawingToolAt(point);
			if (pressedTool >= 0 && inputHost)
				inputHost->setCapture();

			hoveredTool = pressedTool;
			invalidateDrawingTools();
		}
		return gmpi::ReturnCode::Handled; // nothing under the bar is clicked, and it has no menu
	}

	gmpi::ReturnCode ContainerViewPanel::onPointerMove(gmpi::drawing::Point point, int32_t flags)
	{
		if (pressedTool >= 0) // a pressed button follows the pointer
		{
			setHoveredTool(drawingToolAt(point) == pressedTool ? pressedTool : -1);
			return gmpi::ReturnCode::Ok;
		}

		const bool overBar = overDrawingTools(point);
		showHandCursor(handTool && !overBar); // over the bar, the arrow picks a tool
		if (!overBar)
		{
			setHoveredTool(-1);
			if (handTool && !isPanning)
			{
				ViewBase::setHover(false); // the Hand tool only pans: nothing under it reacts
				return gmpi::ReturnCode::Ok;
			}
			return TopView::onPointerMove(point, flags);
		}

		ViewBase::setHover(false); // nothing beneath the bar is under the pointer
		setHoveredTool(drawingToolAt(point));
		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ContainerViewPanel::onPointerUp(gmpi::drawing::Point point, int32_t flags)
	{
		if (pressedTool >= 0)
		{
			const int tool = pressedTool;
			pressedTool = -1;
			if (inputHost)
				inputHost->releaseCapture();

			const int released = drawingToolsShown() ? drawingToolAt(point) : -1;
			hoveredTool = released;
			invalidateDrawingTools();

			if (released == tool) // a click
				useDrawingTool(tool);

			return gmpi::ReturnCode::Ok;
		}

		if (overDrawingTools(point))
			return gmpi::ReturnCode::Ok;

		return TopView::onPointerUp(point, flags);
	}

	gmpi::ReturnCode ContainerViewPanel::setHover(bool isMouseOverMe)
	{
		if (!isMouseOverMe)
		{
			setHoveredTool(-1);
			showHandCursor(false);
		}

		return TopView::setHover(isMouseOverMe);
	}

	void ContainerViewPanel::showHandCursor(bool show)
	{
		if (show == handCursor)
			return;

		handCursor = show;
		if (onHandCursor)
			onHandCursor(show);
	}

	gmpi::ReturnCode ContainerViewPanel::getToolTip(gmpi::drawing::Point point, gmpi::api::IString* returnString)
	{
		if (!overDrawingTools(point))
			return TopView::getToolTip(point, returnString);

		const int tool = drawingToolAt(point);
		if (tool < 0 || !returnString)
			return gmpi::ReturnCode::Unhandled;

		const std::string text = drawingTools[tool].toolTip;
		returnString->setData(text.data(), static_cast<int32_t>(text.size()));
		return gmpi::ReturnCode::Ok;
	}

	void ContainerViewPanel::Refresh(Json::Value* context, std::map<int, SE2::ModuleView*>& guiObjectMap)
	{
		skinName_ = (*context)["skin"].asString();
		presenterShowsDrawingTools = Presenter()->showsDrawingTools();
		if (!drawingToolsShown())
		{
			hoveredTool = -1;
			handTool = false; // no bar to turn it off with
			showHandCursor(false);
		}

		ViewBase::Refresh(context, guiObjectMap);
	}

	gmpi::ReturnCode ContainerViewPanel::render(gmpi::drawing::api::IDeviceContext* drawingContext)
	{
		Graphics g(drawingContext);

		const Matrix3x2 originalTransform = g.getTransform();

		// pan and zoom. Row-vector composition: viewTransform (doc→drawing)
		// must run before originalTransform (drawing→pixel). See sibling
		// ContainerViewStruct::render for the same fix.
		const auto viewTransformL = viewTransform * originalTransform;
		g.setTransform(viewTransformL);

		// Background
		if(BundleInfo::instance()->isEditor)
		{
			// fill in the area arround the drawing area. avoiding overdraw.
			gmpi::drawing::Rect editingBounds{ 0.0f, 0.0f, (float)viewDimensions, (float)viewDimensions };
			gmpi::drawing::Rect huge{ -100000.0f, -100000.0f, 100000.0f, 100000.0f };

			auto backgroundBrush = g.createSolidColorBrush(gmpi::drawing::colorFromHex(0x555555u));
			auto temp = huge;
			temp.bottom = editingBounds.top;
			g.fillRectangle(temp, backgroundBrush);

			temp = huge;
			temp.top = editingBounds.bottom;
			g.fillRectangle(temp, backgroundBrush);

			temp = huge;
			temp.top = editingBounds.top - 1.0f;
			temp.bottom = editingBounds.bottom + 1.0f;
			temp.right = editingBounds.left;
			g.fillRectangle(temp, backgroundBrush);

			temp.left = editingBounds.right;
			temp.right = huge.right;
			g.fillRectangle(temp, backgroundBrush);

			// fill the drawing area
			if (const auto rack = Presenter()->getRackLayout(); rack.enabled)
			{
				renderRack(g, rack);
			}
			else
			{
				backgroundBrush.setColor(Colors::LightGray);
				g.fillRectangle(editingBounds, backgroundBrush);

				renderGrid(g, colorFromHex(0xDDDDDDu)); // slightly lighter than LightGray background
			}
		}
		else
		{
			g.clear(gmpi::drawing::Colors::Black);
		}

		const auto r = ViewBase::render(drawingContext);

#if 0 //def _DEBUG
		{
			// draw cross at center of view, to help with alignment and debugging pan/zoom.
			constexpr float cx = viewDimensions * 0.5f;
			constexpr float arm = 60.0f;
			auto crossBrush = g.createSolidColorBrush(Colors::Orange);
			g.drawLine({ cx - arm, cx }, { cx + arm, cx }, crossBrush, 5.0f);
			g.drawLine({ cx, cx - arm }, { cx, cx + arm }, crossBrush, 5.0f);
		}
#endif

		g.setTransform(originalTransform);

		if (drawingToolsShown() && !renderingThumbnail)
			renderDrawingTools(g);

		return r;
	}

	void ContainerViewPanel::BuildModules(Json::Value* context, std::map<int, class ModuleView*>& guiObjectMap)
	{
		mouseOverObject = {};

#if _DEBUG
		{
			Json::StyledWriter writer;
			auto factoryXml = writer.write(*context);
			auto s = factoryXml;
		}
#endif

		// Modules.
		Json::Value& modules_json = (*context)["modules"];

		for (auto& module_json : modules_json)
		{
			const auto typeName = module_json["type"].asString();

			assert(typeName != "Line");  // no lines on GUI.
			assert(typeName != "SE Structure Group2");
#ifdef _DEBUG
			// avoid trying to create unavailable modules
			const auto typeId = JmUnicodeConversions::Utf8ToWstring(typeName);
			auto moduleInfo = CModuleFactory::Instance()->GetById(typeId);
//			if (moduleInfo)
#endif
			auto module = std::make_unique<ModuleViewPanel>(&module_json, this, guiObjectMap);

			if (module)
			{
				const auto isBackground = !module_json["ignoremouse"].empty();

				if ((module->getSelected() || isBackground) && Presenter()->editEnabled())
				{
					assert(!isIteratingChildren);
					children.push_back(module->createAdorner(this));
				}

				guiObjectMap.insert({ module->getModuleHandle(), module.get() });
				assert(!isIteratingChildren);
				children.push_back(std::move(module));
			}
		}

		// get Z-Order same as SE.
		std::reverse(std::begin(children), std::end(children));
	}

	ConnectorViewBase* ContainerViewPanel::createCable(CableType type, int32_t handleFrom, int32_t fromPin)
	{
		return new SE2::PatchCableView(this, handleFrom, fromPin, -1, -1);
	}

} // namespace

 
