#include "ResizeAdorner.h"
#include "ViewBase.h"
#include <cassert>
#include <cmath>

using namespace gmpi::drawing;

namespace SE2
{
	std::vector<ResizeAdorner::node> ResizeAdorner::getNodes() const
	{
		auto r = offsetRect(getNodeRect(), { -topLeft.x, -topLeft.y });

		int startX, endX;
		if (isResizableX)
		{
			startX = 0;
			endX = 2;
		}
		else
		{
			startX = endX = 1;
		}

		int startY, endY;
		if (isResizableY)
		{
			startY = parent->getViewType() == CF_PANEL_VIEW ? 0 : 1;
			endY = 2;
		}
		else
		{
			startY = endY = 1;
		}

		std::vector<node> nodes;
		for (int x = startX; x <= endX; ++x)
		{
			const auto pointx = r.left + getWidth(r) * (float)x * 0.5f;
			for (int y = startY; y <= endY; ++y)
			{
				const auto pointy = r.top + getHeight(r) * (float)y * 0.5f;
				if (x != 1 || y != 1)
					nodes.push_back({ x, y, {pointx, pointy} });
			}
		}

		return nodes;
	}

	ResizeAdorner::ResizeAdorner(ViewBase* pParent, ModuleView* pModule)
		: parent(pParent)
		, module(pModule)
		, moduleHandle(pModule->getModuleHandle())
		, color(gmpi::drawing::Colors::DodgerBlue)
		, hasGripper(true)
	{
		if (pModule->ignoreMouse)
		{
			hasGripper = false;
			color = gmpi::drawing::Colors::Gray;
		}

		arrange(module->getLayoutRect());
	}

	ResizeAdorner::~ResizeAdorner()
	{
		assert(!parent || parent->mouseOverObject != this);
	}

	void ResizeAdorner::measure(gmpi::drawing::Size availableSize, gmpi::drawing::Size* returnDesiredSize)
	{
		gmpi::drawing::Size desiredMin{};
		gmpi::drawing::Size desiredMax{};
		module->measure(gmpi::drawing::Size(0, 0), &desiredMin);
		module->measure(gmpi::drawing::Size(10000, 10000), &desiredMax);

		isResizableX = desiredMin.width != desiredMax.width;
		isResizableY = desiredMin.height != desiredMax.height;

		*returnDesiredSize = availableSize;
	}

	void ResizeAdorner::arrange(gmpi::drawing::Rect finalRect)
	{
		auto r = clientBoundsToAdorner(finalRect);
		topLeft.x = r.left;
		topLeft.y = r.top;

		prevClipArea = getClipArea();
	}

	gmpi::drawing::Rect ResizeAdorner::clientBoundsToAdorner(gmpi::drawing::Rect r)
	{
		const int penThickness = 1;
		auto r2 = inflateRect(r, ResizeHandleRadius + SelectionFrameOffset + penThickness);

		if (hasGripper)
			r2.top -= DragAreaheight;

		return r2;
	}

	gmpi::drawing::Rect ResizeAdorner::getNodeRect() const
	{
		const Size mTopLeft(module->bounds_.left, module->bounds_.top);
		auto r = offsetRect(module->pluginGraphicsPos, mTopLeft); // outline of module graphics insert.
		r = inflateRect(r, (float)SelectionFrameOffset);

		if(hasGripper)
			r.top -= DragAreaheight - 0.5f;

		return r;
	}

	gmpi::drawing::Rect ResizeAdorner::getLayoutRect()
	{
		return {topLeft.x, topLeft.y, topLeft.x + 10, topLeft.y + 10}; // width and height seem irrelevant.
	}

	gmpi::drawing::Rect ResizeAdorner::getClipArea()
	{
		// getNodeRect() is already in parent-view coords; getClipArea must also return parent coords.
		return inflateRect(getNodeRect(), ResizeHandleRadius + 0.5f * nodeStrokeWidth);
	}

	gmpi::drawing::Rect ResizeAdornerStructure::getClipArea()
	{
		const auto outlineRect = inflateRect(module->getClipArea(), strokeWidth * 0.5f);
		const auto nodeRect = inflateRect(getNodeRect(), ResizeHandleRadius + 0.5f * nodeStrokeWidth);

		return unionRect(outlineRect, nodeRect);
	}

	void ResizeAdorner::OnMoved(gmpi::drawing::Rect&)
	{
		// passed in rect is garbage for this module.

		auto invalidRect = prevClipArea;
		prevClipArea = getClipArea();
		invalidRect = unionRect(invalidRect, prevClipArea);

		parent->ChildInvalidateRect(invalidRect);
	}

	void ResizeAdorner::OnNodesMoved(std::vector<gmpi::drawing::Point>&)
	{
	}

	void ResizeAdorner::render(gmpi::drawing::Graphics& g)
	{
		auto r = offsetRect(getNodeRect(), { -topLeft.x, -topLeft.y });
		auto brush = g.createSolidColorBrush(color);
		auto highlightBrush = g.createSolidColorBrush(gmpi::drawing::Colors::DeepSkyBlue);

		// Blue Outline
		{
			auto outlineGeometry = module->getOutline(g.getFactory());
			if(outlineGeometry) // structure view
			{
				auto offsetToModule = Size(module->bounds_.left - topLeft.x, module->bounds_.top - topLeft.y);
				auto before = g.getTransform();

				g.setTransform(makeTranslation(offsetToModule) * before);

				auto moduleOutlineBrush = g.createSolidColorBrush(Colors::DodgerBlue);
				g.drawGeometry(outlineGeometry, moduleOutlineBrush, strokeWidth);

				g.setTransform(before);
			}
			else // panel view. no structure view outline, so draw a simple rect.
			{
				g.drawRectangle(r, brush, strokeWidth);
			}
		}

		if (hasGripper)
		{
			auto dragArea = inflateRect(r, strokeWidth * 0.5f);
			dragArea.bottom = dragArea.top + DragAreaheight;
			g.fillRectangle(dragArea, brush);

			// dash pattern
			auto bg = g.createSolidColorBrush(gmpi::drawing::Color{ 0.0f, 0.0f, 0.0f, 0.125f });
			for (int x = 1; x < getWidth(r) - 1; x += 3)
			{
				for (int y = 1; y < DragAreaheight - 1; y += 2)
				{
					if (((x / 3) ^ (y / 2)) & 0x1)
					{
						gmpi::drawing::Rect rg(r.left + x, r.top + y, r.left + x + 2, r.top + y + 1);
						g.fillRectangle(rg, bg);
					}
				}
			}
		}

		auto fillBrush = g.createSolidColorBrush(gmpi::drawing::Colors::White);

		for (auto& n : getNodes())
		{
			const auto isHighlighted = n.xIndex == currentNodeX && n.yIndex == currentNodeY;

			g.fillCircle(n.location, (float)ResizeHandleRadius, isHighlighted ? highlightBrush : fillBrush);
			g.drawCircle(n.location, (float)ResizeHandleRadius, brush);
		}
#if 0
		brush.setColor(gmpi::drawing::Colors::Orange);
		auto ro = offsetRect(getClipArea(), { -topLeft.x, -topLeft.y });
		g.drawRectangle(ro, brush, 0.1f);

		auto nr = offsetRect(getNodeRect(), { -topLeft.x, -topLeft.y });
		g.drawRectangle(nr, brush, 0.1f);
#endif
	}

	gmpi::ReturnCode ResizeAdorner::hitTest(gmpi::drawing::Point point, int32_t)
	{
		auto [distance, nx, ny] = hitTestWhat(point);
		return distance <= 0.0f ? gmpi::ReturnCode::Ok : gmpi::ReturnCode::Unhandled;
	}

	bool ResizeAdorner::hitTestR(int32_t, gmpi::drawing::Rect selectionRect)
	{
		return overlaps(selectionRect, getNodeRect());
	}

	//     distance nodeX, nodeY
	std::tuple<float, int, int> ResizeAdorner::hitTestWhat(gmpi::drawing::Point point)
	{
		const auto nodeRect = getNodeRect();

		const auto definitelyOutside = !pointInRect(point, inflateRect(nodeRect, fuzzyHitTestLimit + ResizeHandleRadius));

		if(definitelyOutside)
			return { 1000.0f, -1, -1 }; // not-hit.

		const Point pointLocal(point.x - topLeft.x, point.y - topLeft.y);

		// if point is inside module imbedded graphics, then return a miss. except for direct hit on node.
		bool pointInClientArea{};
		{
			const Size offsetToModule(module->bounds_.left - topLeft.x, module->bounds_.top - topLeft.y);
			auto pluginGraphicsPos = offsetRect(module->pluginGraphicsPos, offsetToModule); // outline of module graphics insert.
			pointInClientArea = pointInRect(pointLocal, pluginGraphicsPos);
		}

		// client area trumps anything except a hard hit inside a node.
		float best = pointInClientArea ? 0.1f : fuzzyHitTestLimit;

		// distance to nodes.
		int hitNodeX = -1;
		int hitNodeY = -1;
		{
			float bestSquared = (best + ResizeHandleRadius) * (best + ResizeHandleRadius);
			for(auto& n : getNodes())
			{
				const float dx = n.location.x - pointLocal.x;
				const float dy = n.location.y - pointLocal.y;
				const auto distance2 = dx * dx + dy * dy;

				if(distance2 > bestSquared)
					continue;

				bestSquared = distance2;

				hitNodeX = n.xIndex;
				hitNodeY = n.yIndex;
			}

			if(hitNodeX > -1)
				best = (std::max)(0.0f, sqrtf(bestSquared) - ResizeHandleRadius);
		}

		// client are takes priority, except for direct hit on node.
		if(pointInClientArea && hitNodeX == -1)
			return { 1000.0f, -1, -1 }; // not-hit.

		// direct hit on node?
		if(hitNodeX != -1 && best <= 0.0f)
			return { best, hitNodeX, hitNodeY };

		// hit on outline?
		{
			const auto outlineOuter = inflateRect(nodeRect, strokeWidth * 0.5f);
			if(pointInRect(point, outlineOuter))
			{
				const auto outlineInner = inflateRect(nodeRect, -strokeWidth * 0.5f);
				if(!pointInRect(point, outlineInner))
					return { 0.0f, -1, -1 };
			}
		}
		if(hasGripper) // hit gripper?
		{
			auto dragArea = inflateRect(nodeRect, strokeWidth * 0.5f);
			dragArea.bottom = dragArea.top + DragAreaheight;

			if(pointInRect(point, dragArea) && best > 1.0f) // slightly lower priority than direct hit on node.
				return { 0.0f, -1, -1 };
		}

		// distance outside rect.
		const auto distanceOutside = std::max(std::max(nodeRect.left - point.x, point.x - nodeRect.right), std::max(nodeRect.top - point.y, point.y - nodeRect.bottom));

		// outline more direct than node
		if(distanceOutside > 0.0f && distanceOutside < best)
		{
			best = distanceOutside;
			hitNodeX = hitNodeY = -1;
		}

		// distance inside rect
		const auto distanceInside = std::min(std::min(point.x - nodeRect.left, nodeRect.right - point.x), std::min(point.y - nodeRect.top, nodeRect.bottom - point.y));

		if(distanceInside >= 0.0f && distanceInside < best) // negative distance are not inside. ignore.
		{
			best = distanceInside;
			hitNodeX = hitNodeY = -1;
		}

//		_RPTN(0, "ResizeAdorner::hitTestFuzzy: distanceOutside=%.1f distanceInside=%.1f best=%.1f\n", distanceOutside, distanceInside, best);
		return { best, hitNodeX, hitNodeY };
	}

	float ResizeAdorner::hitTestFuzzy(int32_t flags, gmpi::drawing::Point point)
	{
		auto [distance, nx, ny] = hitTestWhat(point);
		return distance;
	}

	std::string ResizeAdorner::getToolTip(gmpi::drawing::Point)
	{
		return {};
	}

	void ResizeAdorner::receiveMessageFromAudio(void*)
	{
	}

	void ResizeAdorner::hitTestNodes(gmpi::drawing::Point point, int& hitNodeX, int& hitNodeY)
	{
		for (auto& n : getNodes())
		{
			const float dx = n.location.x - point.x;
			const float dy = n.location.y - point.y;

			if ((dx * dx + dy * dy) <= (float)((1 + ResizeHandleRadius) * (1 + ResizeHandleRadius)))
			{
				hitNodeX = n.xIndex;
				hitNodeY = n.yIndex;
				return;
			}
		}

		hitNodeX = hitNodeY = -1;
	}

	gmpi::ReturnCode ResizeAdorner::setHover(bool isMouseOverMe)
	{
		mouseHover = isMouseOverMe;
		const auto r = getNodeRect(); // already in parent-view coords
		parent->invalidateRect(&r);

		if(!isMouseOverMe)
		{
			currentNodeX = currentNodeY = -1;
			OnMoved(module->bounds_); // redraws.
		}

		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ResizeAdorner::onPointerDown(gmpi::drawing::Point point, int32_t flags)
	{
		// Right-click belongs to the module's context menu, not to a resize/move drag.
		// Capturing here is fatal to it: ViewBase::onPointerDown returns Ok as soon as a
		// child has taken capture, and the host only falls through to doContextMenu() when
		// the click came back Unhandled - so right-clicking the selection outline, its resize
		// handles or the gripper bar produced no menu at all (and armed a drag that the next
		// mouse-move then acted on). Same contract ModuleView::onPointerDown already honours
		// for right-clicks landing inside the module.
		if((flags & gmpi_gui_api::GG_POINTER_FLAG_SECONDBUTTON) != 0)
			return gmpi::ReturnCode::Unhandled;

		pointPrev = point;
		parent->setCapture(this);
		parent->autoScrollStart();
		return gmpi::ReturnCode::Unhandled;
	}

	gmpi::ReturnCode ResizeAdorner::onPointerMove(gmpi::drawing::Point point, int32_t)
	{
		if(!parent->isCaptured(this))
		{
			auto [distance, nx, ny] = hitTestWhat(point);

			if(nx != currentNodeX || ny != currentNodeY)
				OnMoved(module->bounds_); // redraws.

			currentNodeX = nx;
			currentNodeY = ny;

			return gmpi::ReturnCode::Unhandled;
		}

		gmpi::drawing::Size delta(point.x - pointPrev.x, point.y - pointPrev.y);

		if (delta.width == 0.0f && delta.height == 0.0f)
			return gmpi::ReturnCode::Unhandled;

		gmpi::drawing::Point snapReference(module->getLayoutRect().left, module->getLayoutRect().top);

		switch (currentNodeX)
		{
		case -1: // dragging entire module
		{
			const auto newPoint = parent->snapToGrid({ snapReference.x + delta.width, snapReference.y + delta.height });
			gmpi::drawing::Size snapDelta{ newPoint.x - snapReference.x, newPoint.y - snapReference.y };

			pointPrev.x += snapDelta.width;
			pointPrev.y += snapDelta.height;

			if (snapDelta.width != 0.0 || snapDelta.height != 0.0)
				parent->Presenter()->DragSelection(snapDelta);

			return gmpi::ReturnCode::Unhandled;
		}
		case 1:
			delta.width = 0;
			break;
		case 2:
			snapReference.x = module->getLayoutRect().right;
			break;
		}

		switch (currentNodeY)
		{
		case 1:
			delta.height = 0;
			break;
		case 2:
			snapReference.y = module->getLayoutRect().bottom;
			break;
		}

		const auto newPoint = parent->snapToGrid({ snapReference.x + delta.width, snapReference.y + delta.height });
		gmpi::drawing::Size snapDelta{ newPoint.x - snapReference.x, newPoint.y - snapReference.y };

		if(snapDelta.width == 0.0 && snapDelta.height == 0.0)
			return gmpi::ReturnCode::Ok;

		// Clamp to the module's size constraints (queried fresh from measure()).
		gmpi::drawing::Size moduleMinSize{};
		gmpi::drawing::Size moduleMaxSize{};
		module->measure(gmpi::drawing::Size(0, 0), &moduleMinSize);
		module->measure(gmpi::drawing::Size(10000, 10000), &moduleMaxSize);

		const auto layoutRect = module->getLayoutRect();
		const float currentWidth = layoutRect.right - layoutRect.left;
		const float currentHeight = layoutRect.bottom - layoutRect.top;

		if (currentNodeX == 0) // left edge: +delta shrinks width
			snapDelta.width = std::clamp(snapDelta.width, currentWidth - moduleMaxSize.width, currentWidth - moduleMinSize.width);
		else if (currentNodeX == 2) // right edge: +delta grows width
			snapDelta.width = std::clamp(snapDelta.width, moduleMinSize.width - currentWidth, moduleMaxSize.width - currentWidth);

		if (currentNodeY == 0) // top edge: +delta shrinks height
			snapDelta.height = std::clamp(snapDelta.height, currentHeight - moduleMaxSize.height, currentHeight - moduleMinSize.height);
		else if (currentNodeY == 2) // bottom edge: +delta grows height
			snapDelta.height = std::clamp(snapDelta.height, moduleMinSize.height - currentHeight, moduleMaxSize.height - currentHeight);

		if(snapDelta.width == 0.0 && snapDelta.height == 0.0)
			return gmpi::ReturnCode::Ok;

		pointPrev.x += snapDelta.width;
		pointPrev.y += snapDelta.height;

		const auto sizeBefore = module->pluginSize();
		parent->Presenter()->ResizeModule(getModuleHandle(), currentNodeX, currentNodeY, snapDelta);
		module->userResized(sizeBefore);

		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ResizeAdorner::onPointerUp(gmpi::drawing::Point, int32_t)
	{
		if (parent->isCaptured(this))
		{
			parent->releaseCapture();
			parent->autoScrollStop();
		}

		return gmpi::ReturnCode::Unhandled;
	}

	gmpi::ReturnCode ResizeAdorner::onMouseWheel(gmpi::drawing::Point, int32_t, int32_t) { return gmpi::ReturnCode::Unhandled; }

	// The adorner is what the mouse is over whenever the pointer is on the selection outline,
	// a resize handle, or the gripper - all of which read as "the module" to the user. Hand the
	// menu to the module we adorn so right-clicking its highlight offers exactly what
	// right-clicking the module itself does. (ViewBase::populateContextMenu already sources the
	// document-level items from getModuleHandle(), which is the adorned module's handle; this
	// adds the module's own items - the plugin's, in panel view - on top.)
	gmpi::ReturnCode ResizeAdorner::populateContextMenu(gmpi::drawing::Point point, gmpi::api::IUnknown* contextMenuItemsSink)
	{
		return module->populateContextMenu(point, contextMenuItemsSink);
	}

	gmpi::ReturnCode ResizeAdorner::onContextMenu(int32_t idx) { return module->onContextMenu(idx); }
	gmpi::ReturnCode ResizeAdorner::onKeyPress(wchar_t) { return gmpi::ReturnCode::Unhandled; }

	int32_t ResizeAdorner::getModuleHandle()
	{
		return moduleHandle;
	}

	bool ResizeAdorner::getSelected()
	{
		return false;
	}

	void ResizeAdorner::setSelected(bool) {}
	void ResizeAdorner::preDelete() {}

	gmpi::drawing::Point ResizeAdorner::getConnectionPoint(CableType, int)
	{
		return {};
	}

	ResizeAdornerStructure::ResizeAdornerStructure(ViewBase* pParent, ModuleView* pModule)
		: ResizeAdorner(pParent, pModule)
	{
		hasGripper = false;
		drawOutline = false;
	}

	gmpi::drawing::Rect ResizeAdornerStructure::getNodeRect() const
	{
		const Size offsetToModule(module->bounds_.left, module->bounds_.top);
		auto r = offsetRect(module->pluginGraphicsPos, offsetToModule); // outline of module graphics insert.
		return inflateRect(r, 2.5f);
	}
}