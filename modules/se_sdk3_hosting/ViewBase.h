#pragma once
#include <cmath>
#include <vector>
#include <memory>
#include "IViewChild.h"
#include "GmpiUiDrawing.h"
#include "helpers/GmpiPluginEditor.h"
#include "Presenter.h"

#include "helpers/Timer.h"
#include "helpers/NativeUi.h"
#include "../se_sdk3/Drawing_API.h"
#include "Extensions/ParentSize.h"
#include "Extensions/TraceSpec.h"

// Pointer-path trace, on when SE_TRACE_INPUT names a file.
void seInputTrace(const char* fmt, ...);
bool seInputTraceEnabled();
double seInputTraceNowMs();

namespace GmpiGuiHosting
{
	class ConnectorViewBase;
}

class IGuiHost2;

namespace SE2
{
	class ConnectorViewBase;

	constexpr int viewDimensions = 7968; // DIPs (divisible by grids 60x60 + 2 24 pixel borders)

	struct scrollBarSpec
	{
		double Value;
		double Minimum;
		double Maximum;
		double LargeChange;
		double SmallChange;
		double ViewportSize;
	};

	// Base of any view that displays modules. Itself behaving as a standard-ish graphics module.
	class ViewBase :
		  public gmpi::editor::PluginEditor
		, public gmpi::TimerClient
		, public gmpi::api::IGraphicsRedrawClient
	{
		friend class ResizeAdorner;
		friend class ViewChild;

	protected:
		gmpi::drawing::Point pointPrev;
		gmpi::drawing::Point lastMovePoint = { -1, -1 };
		gmpi::drawing::Point currentPointerPosAbsolute = { -1, -1 };

bool isIteratingChildren = false;
		std::string draggingNewModuleId;
		bool isArranged = false;
		bool childrenDirty = false;
		std::vector< std::unique_ptr<IViewChild> > children;

	public:
		// A child SubView is handed a COPY of this view's dialogHost so popups and
		// text-edits inside a nested container land next to the control that asked
		// for them (ModuleView::BuildContainer). That copy is NON-OWNING in
		// practice -- the hosts implementing it are GMPI_REFCOUNT_NO_DELETE -- so it
		// must be dropped before the host dies, and the only signal for that is
		// setHost(nullptr). Without this override the copies outlived the host and
		// releasing them at teardown was a virtual call through a dangling pointer:
		// SIGSEGV in ~PluginEditor <- ~SubView <- ~ModuleView, faulting on a null
		// vtable read (TideSynth E12). Only the SEVERING direction is propagated;
		// children get their live host from ModuleView's own adaptors, not from here.
		gmpi::ReturnCode setHost(gmpi::api::IUnknown* phost) override;
		std::vector<ModuleView*> children_monodirectional;
		std::unique_ptr<IPresenter> presenter;

		gmpi::drawing::Rect drawingBounds;

		// Modules registered via GmpiHelper::relayParentSize(), wanting to know this view's size.
		// Not called back immediately on registration (the size may not be final yet) - notified
		// once the containing ModuleViewPanel::arrange() has actually set it.
		std::vector<synthedit::IParentSizeClient*> parentSizeClients;

		void registerParentSizeClient(synthedit::IParentSizeClient* client);

		// Hardware painted on a faceplate (ITraceSink) has to sit exactly under the widget
		// drawn over it (ITraceSource), and only the view knows where both are. Anything
		// that moves a child sets this; the next render pushes the sources over each sink
		// to it, once. Starts dirty so the first render after a rebuild does the push.
		// The pairing is done by the TOP view over the whole tree, because a knob inside
		// a container ("Controls on Parent") sits over a panel in the enclosing view; a
		// sub-view therefore forwards the flag up rather than pairing its own children.
		bool traceSpecsDirty = true;
		virtual void invalidateTraceSpecs() { traceSpecsDirty = true; }
		void updateTraceSpecs();

		// size reported to parentSizeClients. Only a panel sub-view's size means anything to a control; other views give a nominal one.
		virtual gmpi::drawing::Size sizeForParentSizeClients(const gmpi::drawing::Rect& finalRect) const { return { 100.0f, 100.0f }; }

		IViewChild* mouseCaptureObject = {};
		IViewChild* mouseOverObject = {};
		IViewChild* modulePicker = {};

		// The child a STRICT front-to-back hit test picks - i.e. mouseOverObject before
		// calcMouseOverObject's selected-module tie-break promotes anything past it.
		// The two differ exactly when the selection is being reached through something
		// stacked in front of it. See clickThroughHandle.
		IViewChild* frontMostHitObject = {};

		// Module the press would have landed on under strict Z-order - what the user
		// was actually pointing AT - latched for the duration of a press that reached
		// past it to the selection underneath. -1 when the two agree, and cleared as
		// soon as the pointer moves, because a press that moves is a drag of the
		// selection, not a click on what covers it. onPointerUp selects whatever is
		// still latched.
		int32_t clickThroughHandle = -1;
		gmpi::drawing::Point pointerDownPoint = {};

		bool isDraggingModules = false;
		IViewChild* DraggingObject = {};
		gmpi::drawing::Size DraggingModulesOffset = {};
		gmpi::drawing::Point DraggingModulesInitialTopLeft = {};

		// Transform from this view's child-local coords to its parent's coords.
		// TopView derives it from pan/zoom (via calcViewTransform). SubView sets it
		// to a plain translation (its pan). Ordinary views leave it at identity.
		gmpi::drawing::Matrix3x2 viewTransform;          // quantized (pixel-snapped) — for rendering
		gmpi::drawing::Matrix3x2 viewTransformPrecise;    // unquantized — for coordinate mapping
		gmpi::drawing::Matrix3x2 inv_viewTransform;       // inverse of precise transform

		bool onTimer() override;

		class ModuleViewPanel* patchAutomatorWrapper_ = {};

		void initializeGmpiModulePins(const Json::Value& element);
		void ConnectModules(const Json::Value& element, std::map<int, class ModuleView*>& guiObjectMap);// , ModuleView* patchAutomatorWrapper);
		std::vector<std::map<std::string, class ModuleView*>> publishedStyles_; // Publish Style modules by name, one map per container being connected.
		class ModuleViewPanel* getPatchAutomator(std::map<int, class ModuleView*>& guiObjectMap);
		void preGraphicsRedraw() override;
		void processUnidirectionalModules();

	public:
		ViewBase(gmpi::drawing::Size size);
		virtual ~ViewBase()
		{
			mouseOverObject = {};
			frontMostHitObject = {};
		}

		void setDocument(SE2::IPresenter* presenter);

		void Init(class IPresenter* ppresentor);
		void BuildPatchCableNotifier(std::map<int, class ModuleView*>& guiObjectMap);
		virtual void BuildModules(Json::Value* context, std::map<int, class ModuleView*>& guiObjectMap) = 0;
		void initMonoDirectionalModules(std::map<int, SE2::ModuleView*>& guiObjectMap);

		virtual int getViewType() = 0;

		void OnChildResize(IViewChild* child);
		void RemoveChild(IViewChild* child);
		virtual void markDirtyChild(IViewChild* child);

		gmpi::ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override;

		// Render a single compositing layer across this view's children:
		//   -2 background, -1 shadow, 0 normal, 1 glow.
		// Layer 0 draws each child's full body (the legacy single-pass path); other
		// layers draw only layer-capable children. A layer-capable child that is itself
		// a sub-view recurses here, so an enclosing view can pull e.g. every shadow ahead
		// of every normal body across nested sub-views (global layer ordering).
		void renderChildrenLayer(gmpi::drawing::Graphics& g, int32_t layer);

		// Children overlapping the clip rect, in Z-order. Valid only during a render.
		std::vector<IViewChild*> visibleChildren;
		void findVisibleChildren(gmpi::drawing::Graphics& g);
		void renderVisibleChildrenLayer(gmpi::drawing::Graphics& g, int32_t layer);
		gmpi::ReturnCode measure(const gmpi::drawing::Size* availableSize, gmpi::drawing::Size* returnDesiredSize) override;
		gmpi::ReturnCode arrange(const gmpi::drawing::Rect* finalRect) override;

		// gmpi::api::IInputClient
		gmpi::ReturnCode setHover(bool isMouseOverMe) override;
		gmpi::ReturnCode hitTest(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta) override;
		gmpi::ReturnCode populateContextMenu(gmpi::drawing::Point point, gmpi::api::IUnknown* contextMenuItemsSink) override;
		gmpi::ReturnCode onKeyPress(wchar_t c) override;

		// called when a drag-to-create operation from the module browser ends (drop or cancel)
		std::function<void()> onDragNewModuleEnded;

		// Auto-scroll (during module drag / selection rect / cable drag) is a TopView
		// concern — it adjusts the TopView's centerPos on a timer. Keep these virtual
		// no-ops on ViewBase so in-repo callers that hold a ViewBase* (adorners, cables,
		// selection boxes etc.) can call parent->autoScrollStart/Stop() uniformly.
		virtual void autoScrollStart() {}
		virtual void autoScrollStop() {}

		// DIPs each way a new module is offered to measure itself in.
		static constexpr float newModuleSize = 100.0f;

		// Document-coords center of what the user is currently looking at. TopView
		// overrides to return its pan center (centerPos); plain ViewBase has no
		// pan/zoom so falls back to the absolute canvas midpoint. Used by arrange()
		// to place new modules whose persisted rect is null at the visible center
		// rather than always at the canvas midpoint.
		virtual gmpi::drawing::Point getCenter() const
		{
			constexpr float canvasMidpoint = viewDimensions / 2.0f;
			return { canvasMidpoint, canvasMidpoint };
		}

		// Snap a document-coords point to the grid that drags and resizes follow.
		// Normally the user's square snap setting; in rack mode the axes differ -
		// one HP across, one whole rack row down - so modules land in real slots.
		gmpi::drawing::Point snapToGrid(gmpi::drawing::Point p);

		void calcMouseOverObject(int32_t flags);
		void OnChildDeleted(IViewChild* childObject);
		void onSubPanelMadeVisible();

		GmpiDrawing_API::IMpFactory* GetDrawingFactory()
		{
			GmpiDrawing_API::IMpFactory* temp = nullptr;
			if (drawingHost)
				drawingHost->getDrawingFactory(reinterpret_cast<gmpi::api::IUnknown**>(&temp));
			return temp;
		}
		gmpi::ReturnCode getDrawingFactory(gmpi::api::IUnknown** returnFactory);

		gmpi::ReturnCode getToolTip(gmpi::drawing::Point point, gmpi::api::IString* returnString) override;

		virtual std::string getSkinName() = 0;

		virtual int32_t setCapture(IViewChild* module);
		bool isCaptured(IViewChild* module)
		{
			return mouseCaptureObject == module;
		}
		int32_t releaseCapture();

		virtual int32_t StartCableDrag(CableType type, IViewChild* fromModule, int fromPin, gmpi::drawing::Point dragStartPoint, gmpi::drawing::Point mousePoint);
		bool OnCableMove(ConnectorViewBase * dragline);
		bool EndCableDrag(gmpi::drawing::Point point, ConnectorViewBase* dragline, int32_t keyFlags);
		void OnPatchCablesUpdate(RawView patchCablesRaw);
		void UpdateCablesBounds();
		void RemoveCables(ConnectorViewBase* cable);
		void RemoveModule(int32_t handle);
		std::pair<ConnectorViewBase*, int> getTopCable(int32_t handle, int32_t pinIdx);

		void OnChangedChildHighlight(int phandle, int flags);

		void OnChildDspMessage(void * msg);

		void MoveToFront(IViewChild* child);
		void MoveToBack(IViewChild* child);

		SE2::IPresenter* Presenter()
		{
			return presenter.get();
		}

		void OnChangedChildSelected(int handle, bool selected);
		void OnChangedChildPosition(int phandle, gmpi::drawing::Rect& newRect);
		void OnChangedChildNodes(int phandle, std::vector<gmpi::drawing::Point>& nodes);

		void OnDragSelectionBox(int32_t flags, gmpi::drawing::Rect selectionRect);

		// not to be confused with MpGuiGfxBase::invalidateRect
		virtual void ChildInvalidateRect(const gmpi::drawing::Rect& invalidRect)
		{
			const auto scrolledRect = transformRect(viewTransform, invalidRect);
			invalidateRect(&scrolledRect);
		}
		void invalidateRect(const gmpi::drawing::Rect* invalidRect = {});
		virtual void OnChildMoved() {}
		virtual void OnChildClipAreaChanged() {} // a child now paints somewhere new, without having moved.

		// Native handle (HWND) of the window hosting this view. Null when not attached.
		void* getNativeWindowHandle();

		IViewChild* Find(gmpi::drawing::Point& p);
		void Unload();
		virtual void Refresh(Json::Value* context, std::map<int, SE2::ModuleView*>& guiObjectMap_);

		virtual gmpi::drawing::Point MapPointToView(ViewBase* parentView, gmpi::drawing::Point p)
		{
			return p;
		}

		// Get the compound transform matrix from this view to the topmost view (including zoom and pan)
		virtual gmpi::drawing::Matrix3x2 GetTransformToTopView()
		{
			// Top-level view returns its zoom/pan transform
			return viewTransform;
		}

		virtual bool isShown()
		{
			return true;
		}

		virtual void OnPatchCablesVisibilityUpdate();

		// gmpi_gui_api::IMpKeyClient
		int32_t OnKeyPress(wchar_t c);

		gmpi::ReturnCode onKey(int32_t key, gmpi::drawing::Point* pointerPosOrNull);

		bool DoModulePicker(gmpi::drawing::Point currentPointerPos);
		void DismissModulePicker();
		void DragNewModule(const char* id);
		virtual ConnectorViewBase* createCable(CableType type, int32_t handleFrom, int32_t fromPin) = 0;

		gmpi::ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
		{
			GMPI_QUERYINTERFACE(gmpi::api::IGraphicsRedrawClient);
			return gmpi::editor::PluginEditor::queryInterface(iid, returnInterface);
		}
		GMPI_REFCOUNT
	};

	class TopView : public ViewBase
	{
	protected:
		std::string skinName_;

		// pan and zoom - ground truth is centerPos (document coords) + zoomFactor.
		// scrollPos is derived on demand in calcViewTransform() and must not be stored as state.
		gmpi::drawing::Point centerPos = {};
		float zoomFactor = 1.0f;
		bool avoidRecusion{}; // from scroll bars
		bool isAutoScrolling = false;
		bool renderingThumbnail = false; // the breadcrumb's tile: the view's own tools stay out

		// Middle-button grab-pan. isPanning gates onPointerMove (move events carry no
		// button bits, same pattern as isDraggingModules). panRef* snapshot the state at
		// button-down so each move pans by the total drag delta — drift-free even though
		// centerPos (and thus the view transform) updates live during the drag.
		bool isPanning = false;
		int32_t panButton = 0;                // the button holding the pan
		bool handTool = false;                // the panel's Hand tool: the left button pans too
		gmpi::drawing::Point panRefMouse{};   // absolute (panel) coords at pan start
		gmpi::drawing::Point panRefCenter{};  // centerPos (document coords) at pan start

		void calcViewTransform();

		gmpi::drawing::Size sizeForParentSizeClients(const gmpi::drawing::Rect& finalRect) const override;

		// The pane's MIDPOINT in window space -- deliberately NOT half its
		// size. The transform is consumed in WINDOW space, where this pane
		// starts at drawingBounds.left/top (TIDE's browser strips), so
		// half-size is short by exactly (left, top). The two agree only for
		// an origin-rooted pane, which is what let the same defect ship
		// twice: E42 measured it in calcViewTransform (+240 DIP, three runs,
		// two zooms, one constant), fixed it there, and the identical
		// half-size expression sat thirty lines away in onMouseWheel's zoom
		// anchor until E67. One owner now; do not open-code this quantity.
		gmpi::drawing::Point canvasCenter() const
		{
			return { (drawingBounds.left + drawingBounds.right) * 0.5f, (drawingBounds.top + drawingBounds.bottom) * 0.5f };
		}

	public:
		TopView(gmpi::drawing::Size size) : ViewBase(size)
		{
		}

		// The view transform is QUANTISED AGAINST THE DISPLAY DPI, and the DPI
		// comes from the host -- so a transform computed while drawingHost is
		// still null silently used the 1.0 fallback in calcViewTransform().
		//
		// That is not hypothetical in the editor: DxDrawingFrameBase::attachClient
		// calls sizeClientDips() (-> arrange -> calcViewTransform) BEFORE
		// drawingClient->setHost(), and the Pile does not expose IEditor so the
		// earlier "bind the host before the first paint" branch is skipped. At
		// 150% DPI that fallback yields zoom 1.0 instead of 19.2/19.2's 1.05556,
		// i.e. a whole-view scale error that persists until the next arrange.
		// Recompute the moment a real host turns up.
		gmpi::ReturnCode setHost(gmpi::api::IUnknown* phost) override;

		std::string getSkinName() override
		{
			return skinName_;
		}

		// ViewBase::arrange does the layout; TopView recomputes pan/zoom after because
		// calcViewTransform depends on drawingBounds (set by ViewBase::arrange).
		gmpi::ReturnCode arrange(const gmpi::drawing::Rect* finalRect) override;

		// Wheel = zoom (with Ctrl) or pan (plain/Shift); other cases delegate to base.
		gmpi::ReturnCode onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta) override;

		// Middle-button drag = grab-pan the canvas (companion to wheel scroll/zoom).
		// Intercept the ThirdButton here, otherwise delegate to ViewBase.
		gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override;

		// Auto-scroll during drag: adjusts centerPos on a timer tick.
		bool onTimer() override;
		void autoScrollStart() override;
		void autoScrollStop() override;

		// Scroll-bar hooks. External UI wires these up; internal code invokes them via
		// updateScrollBars() whenever pan/zoom changes.
		std::function<void(const scrollBarSpec&)> hscrollBar;
		std::function<void(const scrollBarSpec&)> vscrollBar;

		// Pan or zoom changed (e.g. so a thumbnail of the visible area can follow).
		std::function<void()> onViewTransformChanged;

		// The zoom a view draws at: the one asked for, moved to where every 12 DIPs covers a whole number of pixels.
		// rasterizationScale is pixels per DIP (IDrawingHost::getRasterizationScale).
		static float snapZoom(float zoom, float rasterizationScale)
		{
			constexpr float gridDips = 12.0f;
			return std::round(zoom * gridDips * rasterizationScale) / (gridDips * rasterizationScale);
		}

		// The pixels a document of sizeDips covers when drawn at that zoom: the size of a window it fills exactly.
		static gmpi::drawing::SizeL snappedPixelSize(gmpi::drawing::Size sizeDips, float zoom, float rasterizationScale)
		{
			const float pixelsPerDip = snapZoom(zoom, rasterizationScale) * rasterizationScale;
			return {
				static_cast<int32_t>(std::lround(sizeDips.width * pixelsPerDip)),
				static_cast<int32_t>(std::lround(sizeDips.height * pixelsPerDip))
			};
		}

		// Pan/zoom API. All four funnel through calcViewTransform() + updateScrollBars().
		void setZoomFactor(float newZoomFactor)
		{
			zoomFactor = newZoomFactor;
			calcViewTransform();
		}
		gmpi::drawing::Point getCenter() const override
		{
			return centerPos;
		}
		void setCenter(gmpi::drawing::Point newCenter)
		{
			if (avoidRecusion)
				return;

			centerPos = newCenter;
			calcViewTransform();
			updateScrollBars();
		}
		void setPanZoom(gmpi::drawing::Point newCenter, float newZoomFactor)
		{
			if (avoidRecusion)
				return;

			centerPos = newCenter;
			zoomFactor = newZoomFactor;
			calcViewTransform();
			updateScrollBars();
		}
		// visibleLeft/visibleTop are in document coordinates (same as scrollbar Value)
		void onHScroll(double visibleLeft);
		void onVScroll(double visibleTop);
		void updateScrollBars();

		void renderGrid(gmpi::drawing::Graphics& g, gmpi::drawing::Color gridColor);

		// Draw the empty case that rack-mode modules bolt into: dark interior with a
		// drilled mounting rail along the top and bottom edge of every row. Modules
		// render afterwards, so a filled slot hides its own stretch of rail.
		void renderRack(gmpi::drawing::Graphics& g, const RackLayout& rack);

		// Draw what this view currently shows, scaled into tileRect of g. False until the view is built.
		bool renderThumbnail(gmpi::drawing::Graphics& g, gmpi::drawing::Rect tileRect);
	};

	class SelectionDragBox : public ViewChild
	{
		gmpi::drawing::Point startPoint;

	public:
		SelectionDragBox(ViewBase* pParent, gmpi::drawing::Point point) :
			ViewChild(pParent, -1)
		{
			startPoint = point;
			arrange({ point.x, point.y, point.x, point.y });
			parent->setCapture(this);
			parent->ChildInvalidateRect(bounds_);
		}

		static const int lineWidth_ = 3;

		// IViewChild
		gmpi::ReturnCode setHover(bool isMouseOverMe) override
		{
			return gmpi::ReturnCode::Unhandled;
		}

		gmpi::ReturnCode hitTest(gmpi::drawing::Point point, int32_t flags) override
		{
			return gmpi::ReturnCode::Unhandled;
		}

		gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override
		{
			return gmpi::ReturnCode::Unhandled;
		}
		gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override
		{
			gmpi::drawing::Rect invalidRect(bounds_);

			bounds_.right = (std::max)(startPoint.x, point.x);
			bounds_.left = (std::min)(startPoint.x, point.x);
			bounds_.bottom = (std::max)(startPoint.y, point.y);
			bounds_.top = (std::min)(startPoint.y, point.y);

			invalidRect = unionRect(invalidRect, bounds_);
			invalidRect = inflateRect(invalidRect, 2);

			parent->ChildInvalidateRect(invalidRect);
			return gmpi::ReturnCode::Unhandled;
		}

		gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override
		{
			parent->releaseCapture();
			parent->autoScrollStop();

			const auto invalidRect = inflateRect(bounds_, 2);
			parent->ChildInvalidateRect(invalidRect);

			// creat local copy of these to use after 'this' is deleted.
			auto localParent = parent;
			auto localBounds = bounds_;

			localParent->RemoveChild(this);
			// 'this' now deleted!!!

			// carefull not to access 'this'
			const float smallDragSuppression = 2.f;
			if (getWidth(localBounds) > smallDragSuppression && getHeight(localBounds) > smallDragSuppression)
				localParent->OnDragSelectionBox(flags, localBounds);

			return gmpi::ReturnCode::Unhandled;
		}

		gmpi::ReturnCode onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta) override
		{
			return gmpi::ReturnCode::Unhandled;
		}

		void render(gmpi::drawing::Graphics& g) override
		{
			gmpi::drawing::Color col{ gmpi::drawing::Colors::SkyBlue };
			col.a = 0.3f;
			auto brush = g.createSolidColorBrush(col);
			gmpi::drawing::Rect r{ 0.f, 0.f, getWidth(bounds_), getHeight(bounds_) };
			g.fillRectangle(r, brush);
			brush.setColor(gmpi::drawing::Colors::White);
			g.drawRectangle(r, brush);
		}

		gmpi::ReturnCode populateContextMenu(gmpi::drawing::Point point, gmpi::api::IUnknown* contextMenuItemsSink) override
		{
			return gmpi::ReturnCode::Unhandled;
		}
		gmpi::ReturnCode onContextMenu(int32_t idx) override
		{
			return gmpi::ReturnCode::Unhandled;
		}
		gmpi::ReturnCode onKeyPress(wchar_t c) override
		{
			return gmpi::ReturnCode::Unhandled;
		}
		void OnMoved(gmpi::drawing::Rect& newRect) override {}
		void OnNodesMoved(std::vector<gmpi::drawing::Point>& newNodes) override {}
		gmpi::drawing::Point getConnectionPoint(CableType cableType, int pinIndex) override
		{
			return gmpi::drawing::Point();
		}
	};
} //namespace SE2

