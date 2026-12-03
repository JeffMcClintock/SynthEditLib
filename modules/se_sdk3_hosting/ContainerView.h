#pragma once
#include <vector>
#include <memory>
#include <functional>
#include "ViewBase.h"
#include "../se_sdk3_hosting/GraphicsRedrawClient.h"

namespace SE2
{
	class IPresenter;
}

namespace SE2
{
	// The one top-level view.
	class ContainerViewPanel : public TopView
	{
	public:
		ContainerViewPanel(gmpi::drawing::Size size) : TopView(size)
		{
		}

		// Drawing tools floating over the bottom centre, as in Figma: Move and Hand pick what a left-drag does, the
		// others add a module in the middle of the view and start editing it. The host opts in (the editor's window);
		// screenshots leave them out.
		bool drawingToolsEnabled = false;
		bool drawingToolsShown() const { return drawingToolsEnabled && presenterShowsDrawingTools; }
		std::vector<gmpi::drawing::Rect> drawingToolRects() const; // each tool's button in window coords, left to right
		std::function<void(bool)> onHandCursor; // the host shows a hand cursor while the last call said true

		int getViewType() override
		{
			return CF_PANEL_VIEW;
		}

		void Refresh(Json::Value* context, std::map<int, SE2::ModuleView*>& guiObjectMap_) override;
		void BuildModules(Json::Value* context, std::map<int, class ModuleView*>& guiObjectMap) override;
		ConnectorViewBase* createCable(CableType type, int32_t handleFrom, int32_t fromPin) override;
		gmpi::ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override;

		gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode setHover(bool isMouseOverMe) override;
		gmpi::ReturnCode getToolTip(gmpi::drawing::Point point, gmpi::api::IString* returnString) override;

	private:
		bool presenterShowsDrawingTools = false; // as of the last Refresh
		int hoveredTool = -1;
		int pressedTool = -1;
		bool handCursor = false; // as last sent to onHandCursor

		gmpi::drawing::Rect drawingToolsRect() const; // the bar
		int drawingToolAt(gmpi::drawing::Point point) const;
		bool overDrawingTools(gmpi::drawing::Point point) const;
		void invalidateDrawingTools();
		void setHoveredTool(int tool);
		void renderDrawingTools(gmpi::drawing::Graphics& g);
		void useDrawingTool(int tool);
		void showHandCursor(bool show);
	};
}
