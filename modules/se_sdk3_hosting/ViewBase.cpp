#include <cmath>
#include <chrono>
#include <random>
#include <sstream>
#include <iostream>
#include <cstdarg>
#include <cstdlib>
#include <fstream>
#include <functional>
#include "ViewBase.h"
#include "ConnectorView.h"
#include "modules/se_sdk3_hosting/Presenter.h"
#include "modules/se_sdk3_hosting/gmpi_drawing_conversions.h"
#include "ResizeAdorner.h"
#include "SubViewPanel.h"
#include "GuiPatchAutomator3.h"
#include "UgDatabase.h"
#include "modules/shared/unicode_conversion.h"
#include "RawConversions.h"
#include "IPluginGui.h"
#include "mfc_emulation.h"
#include "IGuiHost2.h"
#include "BundleInfo.h"
#include "InterfaceObject.h"
#include "modules/se_sdk3_hosting/PresenterCommands.h"
#include "helpers/PixelSnapper.h"

#ifdef _WIN32
#include "Shared/DrawingFrame2_win.h"
#endif

// #define DEBUG_HIT_TEST
#define DEBUG_MOUSEOVER 0

using namespace std;
using namespace gmpi;
using namespace gmpi_gui;
using namespace gmpi::drawing;
using namespace GmpiGuiHosting;

// ---------------------------------------------------------------------------
// Pointer-path tracing.
//
// The existing DEBUG_HIT_TEST / DEBUG_MOUSEOVER traces go to the CRT debug
// channel, which needs a debugger attached and so is no use for a headless or
// script-driven run. This writes the same kind of detail to a file instead, so
// synthetic input (SynthEditCL's pointer verbs, or the live editor's command
// channel) can be diagnosed after the fact.
//
// Off unless SE_TRACE_INPUT names a file. Costs one getenv on first use.
// ---------------------------------------------------------------------------
namespace
{
std::ofstream* inputTraceFile()
{
    static std::ofstream* file = []() -> std::ofstream* {
        const char* path = std::getenv("SE_TRACE_INPUT");
        if (!path || !*path)
            return nullptr;
        auto* f = new std::ofstream(path, std::ios::app);
        return f->is_open() ? f : nullptr;
    }();
    return file;
}
} // namespace

void seInputTrace(const char* fmt, ...)
{
    auto* out = inputTraceFile();
    if (!out)
        return;
    char buf[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    char stamp[24];
    snprintf(stamp, sizeof(stamp), "%10.3f ", seInputTraceNowMs());
    *out << stamp << buf << std::endl;   // flushed: a crash mid-gesture must not lose it
}

bool seInputTraceEnabled()
{
    return inputTraceFile() != nullptr;
}

// ms since the first call.
double seInputTraceNowMs()
{
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

namespace SE2
{
	ViewBase::ViewBase(gmpi::drawing::Size size) :
		drawingBounds{ 0, 0, size.width, size.height }
	{
	}

	void ViewBase::setDocument(SE2::IPresenter* ppresentor)
	{
		Init(ppresentor);
	}
	gmpi::ReturnCode ViewBase::render(gmpi::drawing::api::IDeviceContext* drawingContext)
	{
		Graphics g(drawingContext);

		const bool tracing = seInputTraceEnabled();
		const auto renderStartMs = tracing ? seInputTraceNowMs() : 0.0;

		// Composite one layer at a time so that, e.g., every shadow paints before any
		// normal content. renderChildrenLayer recurses into sub-views, so this ordering
		// holds across nested views, not just among this view's direct children.
		findVisibleChildren(g); // one cull serves all five layers
		renderVisibleChildrenLayer(g, -2); // background
		renderVisibleChildrenLayer(g, -1); // shadows
		renderVisibleChildrenLayer(g,  0); // normal
		renderVisibleChildrenLayer(g,  1); // glow
		renderVisibleChildrenLayer(g,  4); // editor guides (self-gating, see renderVisibleChildrenLayer)

		if (tracing)
		{
			const auto clip = g.getAxisAlignedClip();
			seInputTrace("render: %.3f ms clip=[%.0f,%.0f,%.0f,%.0f] children=%d visible=%d",
				seInputTraceNowMs() - renderStartMs, clip.left, clip.top, clip.right, clip.bottom, (int)children.size(), (int)visibleChildren.size());
		}

		return gmpi::ReturnCode::Ok;
	}

	void ViewBase::renderChildrenLayer(Graphics& g, int32_t layer)
	{
		findVisibleChildren(g);
		renderVisibleChildrenLayer(g, layer);
	}

	void ViewBase::findVisibleChildren(Graphics& g)
	{
		// Here rather than in render() so that sub-views, which are only ever drawn
		// through this recursion, get the push too.
		if (traceSpecsDirty)
			updateTraceSpecs();

		const auto cliprect = g.getAxisAlignedClip();

		visibleChildren.clear();
		for (auto& m : children)
		{
			if (overlaps(m->getClipArea(), cliprect))
				visibleChildren.push_back(m.get());
		}
	}

	void ViewBase::renderVisibleChildrenLayer(Graphics& g, int32_t layer)
	{
		// Editor guide: marks where an otherwise-invisible object sits (a patch point draws
		// an orange outline around itself) so it can be seen and clicked while laying out a
		// panel. Guides draw only when the modules in this view are editable, and that is
		// always this view's OWN presenter's call. editEnabled() is exactly the "we are
		// editing this" test -- in the editor CContainer::EditEnabled() is !getLocked(), the
		// runtime presenter returns false outright, and an embedded sub-view ("Controls on
		// Parent" / "Controls on Module") answers through its sub-presenter
		// (MfcDocSubPresenter / JsonSubPresenter), which returns false unconditionally --
		// the very mechanism that makes an embedded module non-draggable and non-selectable,
		// because onPointerDown consults the same presenter. So a locked panel, a shipped
		// plugin and an embedded sub-view all skip the pass.
		// The gate lives here, not in render(), because layer 4 reaches a view by two
		// routes: its own render() above, and hoisted from the enclosing view's layer-4
		// pass via SubView::renderLayer(). Gating only render() left the hoisted route
		// open -- an editable enclosing view drew guides inside its embedded sub-views,
		// whose modules cannot be edited.
		// The null test is load-bearing, not defensive habit. Every host attaches the view
		// as a drawing client BEFORE handing it a document, so a paint can arrive while
		// presenter is still null: EditorWindowHelper::tabChanged calls attachClient() 17
		// lines before setDocument(), with a breadcrumb update and two view-transform
		// changes in between, and SE2JUCE_Editor / SynthEditCocoaView have the same order.
		// Dereferencing unguarded here crashed SynthEdit2 on startup. Skipping the pass
		// costs nothing in that window -- children are only built by setDocument, so there
		// is nothing to draw yet.
		if(layer == 4 && !(Presenter() && Presenter()->editEnabled()))
			return;

		const Matrix3x2 originalTransform = g.getTransform();

		bool isOriginal = true; // is the context transform currently == originalTransform?
		for (auto m : visibleChildren)
		{
			if (layer == 0)
			{
				// Normal pass: draw every child's whole body (layer-supporting plugins
				// render their layer 0 inside render(); others render normally).
				// Wires use absolute view coords; modules are translated to their layoutRect.
				if (dynamic_cast<ConnectorViewBase*>(m))
				{
					if (!isOriginal) // avoid repeated set of original transform if not needed.
					{
						g.setTransform(originalTransform);
						isOriginal = true;
					}
				}
				else
				{
					const auto layoutRect = m->getLayoutRect();
					g.setTransform(makeTranslation(layoutRect.left, layoutRect.top) * originalTransform);
					isOriginal = false;
				}

				m->render(g);
			}
			else
			{
				// Background / shadow / glow passes: only layer-supporting plugins participate.
				// A sub-view is layer-supporting and recurses here, hoisting the layers of its
				// own descendants into this same pass (so all shadows draw before all bodies).
				if (!m->hasRenderLayers())
					continue;

				const auto layoutRect = m->getLayoutRect();
				g.setTransform(makeTranslation(layoutRect.left, layoutRect.top) * originalTransform);
				isOriginal = false;

				m->renderPluginLayer(g, layer);
			}
		}

		g.setTransform(originalTransform);
	}

	// all clicks are hit on a view.
	// legacy host-facing hit-test entry point.
	gmpi::ReturnCode ViewBase::hitTest(gmpi::drawing::Point point, int32_t flags)
	{
		return gmpi::ReturnCode::Ok;
		/* ?
		(void)flags;
		auto p = point;
		return Find(p) ? gmpi::ReturnCode::Ok : gmpi::ReturnCode::Unhandled;
		*/
	}

	gmpi::ReturnCode ViewBase::onPointerDown(gmpi::drawing::Point point, int32_t flags)
	{
		const auto pointAbsolute = point;
		point = point * inv_viewTransform;

#ifdef DEBUG_HIT_TEST
		_RPT3(0, "ViewBase::onPointerDown(%x, (%f, %f))\n", flags, point.x, point.y);
#endif
		Presenter()->NotDragging();

		// handle edge-case of mouse clicking without any prior 'OnMove' (e.g. after clicking to make a pop-up menu disappear).
		// ensures that 'mouseOverObject' is correct.
		if(lastMovePoint.x != point.x || lastMovePoint.y != point.y)
		{
			// clear out click-related flags.
			const auto simulatedFlags = flags &
				~(
					gmpi_gui_api::GG_POINTER_FLAG_INCONTACT |
					gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON |
					gmpi_gui_api::GG_POINTER_FLAG_SECONDBUTTON |
					gmpi_gui_api::GG_POINTER_FLAG_THIRDBUTTON |
					gmpi_gui_api::GG_POINTER_FLAG_FOURTHBUTTON
					);

			onPointerMove(pointAbsolute, simulatedFlags);
		}
        
		if(mouseCaptureObject)
		{
#ifdef DEBUG_HIT_TEST
			_RPT1(0, "mouseCaptureObject=%x\n", mouseCaptureObject);
#endif

			/*return*/ mouseCaptureObject->onPointerDown(point, flags);
			return gmpi::ReturnCode::Ok;
		}
        
        // if we're dragging a module from the browser, suppress normal stuff, otherwise weird conditions happen.
        if(!draggingNewModuleId.empty())
        {
//            setCapture();
            return gmpi::ReturnCode::Handled;
        }

		// account for objects appearing without mouse moving (e.g. show-on-parent changing on previous click).
		calcMouseOverObject(flags);

		// Did this press reach PAST something to the selection underneath? (Only
		// calcMouseOverObject's selected-module tie-break does that.) If so the user was
		// pointing at what covers it, and a click - a press that never moves - has to
		// select that instead, or the object in front can never be reached by the mouse
		// at all while the one behind stays selected.
		//
		// Latched here rather than in the module-drag block below because the press may
		// never get that far: a panel-view widget captures the mouse from inside
		// ModuleView::onPointerDown and the view hands the whole gesture to it.
		//
		// Left button only, and not while a modifier is held - those are building a
		// multiple selection, which the press itself has already acted on.
		pointerDownPoint = point;
		clickThroughHandle = -1;
		if((flags & gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON) != 0
			&& (flags & (gmpi_gui_api::GG_POINTER_KEY_SHIFT | gmpi_gui_api::GG_POINTER_KEY_CONTROL)) == 0
			&& mouseOverObject && frontMostHitObject && frontMostHitObject != mouseOverObject
			&& frontMostHitObject->getModuleHandle() != mouseOverObject->getModuleHandle()) // e.g. the selection's own adorner
		{
			clickThroughHandle = frontMostHitObject->getModuleHandle();
		}

		IViewChild* hitObject = nullptr;
		if(mouseOverObject)
		{
			auto result = mouseOverObject->onPointerDown(point, flags);
			// Module has captured mouse. Let it take over.
			if(mouseCaptureObject)
			{
#ifdef DEBUG_HIT_TEST
				_RPT0(0, " and captured\n");
#endif
				// Preserve Handled so it propagates past outer wrappers (e.g. ModuleViewStruct's
				// double-click "open container"). Otherwise default to Ok to signal hit.
				return result == gmpi::ReturnCode::Handled ? result : gmpi::ReturnCode::Ok;
			}

			// module didn't capture mouse, drag object around.
			if(result == gmpi::ReturnCode::Ok) // Ok indicates mouse 'hit'
				hitObject = mouseOverObject;

#if 1		// object handles click itself but without capturing mouse. e.g. clicking a line.
			if(result == gmpi::ReturnCode::Handled) // indicates mouse 'hit' AND handled already.
			{
#ifdef DEBUG_HIT_TEST
				_RPT0(0, " and not captured\n");
#endif
				return result; // no further handling needed.
			}
#ifdef DEBUG_HIT_TEST
			_RPT0(0, "\n");
#endif
#endif
		}

		if(modulePicker && hitObject != modulePicker)
			DismissModulePicker();

		// Mouse 'hit' module, but module did not capture it. Drag module if selected.
		if(hitObject)
		{
			// Left-click (drag object)
			seInputTrace("down: flags=0x%x new=%d first=%d selected=%d draggable=%d editEnabled=%d",
				flags,
				(flags & gmpi_gui_api::GG_POINTER_FLAG_NEW) != 0,
				(flags & gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON) != 0,
				hitObject->getSelected() ? 1 : 0,
				hitObject->isDraggable(Presenter()->editEnabled()) ? 1 : 0,
				Presenter()->editEnabled() ? 1 : 0);

			if((flags & gmpi_gui_api::GG_POINTER_FLAG_NEW) != 0 &&
				(flags & gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON) != 0 &&
				hitObject->getSelected() &&
				hitObject->isDraggable(Presenter()->editEnabled())
				)
			{
#ifdef DEBUG_HIT_TEST
				_RPT0(0, "Dragging Object\n");
#endif
				pointPrev = point;

				isDraggingModules = true;
				DraggingModulesOffset = {};
				DraggingModulesInitialTopLeft = { hitObject->getLayoutRect().left, hitObject->getLayoutRect().top };
				DraggingObject = hitObject;

				// Starting a module drag: drop hover state now so hover-scopes and
				// connector highlights don't linger (or pop up on the hover timer)
				// while dragging — they're distracting. onPointerMove takes the drag
				// branch and skips calcMouseOverObject, so nothing re-arms hover until
				// the drag ends; clearing mouseOverObject lets it re-hover normally on
				// the first move after drop.
				if(mouseOverObject)
				{
					mouseOverObject->setHover(false);
					mouseOverObject = {};
				}

				if(inputHost)
					inputHost->setCapture();
				autoScrollStart();
			}
		}
		else
		{
#ifdef DEBUG_HIT_TEST
			_RPT0(0, "Nothing hit \n");
#endif

			// Nothing hit, clear selection (left click only).
			if((flags & gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON) != 0)
			{
				Presenter()->ObjectClicked(-1, flags); //gmpi::modifier_keys::getHeldKeys());

				if(Presenter()->editEnabled())
				{
					assert((flags & gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON) != 0); // Drag selection box.
					assert(!isIteratingChildren);
					children.push_back(std::unique_ptr<IViewChild>(new SelectionDragBox(this, point)));
					autoScrollStart();
					return gmpi::ReturnCode::Ok;
				}
			}
		}

		// indicate successful hit.
		return hitObject ? gmpi::ReturnCode::Ok : gmpi::ReturnCode::Unhandled;
	}

	gmpi::ReturnCode ViewBase::onPointerMove(gmpi::drawing::Point point, int32_t flags)
	{
#if DEBUG_MOUSEOVER
		_RPTN(0, "ViewBase::onPointerMove: [%f,%f]\n", ppoint.x, ppoint.y);
#endif
		currentPointerPosAbsolute = point;
		lastMovePoint = currentPointerPosAbsolute * inv_viewTransform;

		// Pressed on the selection through something in front, and now moving: this is a
		// drag of the selection, not a click on what covers it. Drop the latch. The
		// tolerance keeps a shaky hand from turning a click into a drag.
		if(clickThroughHandle >= 0)
		{
			constexpr float clickMovementTolerance = 3.0f;
			const auto delta = lastMovePoint - pointerDownPoint;
			if(fabsf(delta.width) > clickMovementTolerance || fabsf(delta.height) > clickMovementTolerance)
				clickThroughHandle = -1;
		}

		seInputTrace("move: flags=0x%x captureObj=%d draggingModules=%d pt=[%.1f,%.1f]",
			flags, mouseCaptureObject ? 1 : 0, isDraggingModules ? 1 : 0,
			lastMovePoint.x, lastMovePoint.y);

		if(mouseCaptureObject)
		{
#if DEBUG_MOUSEOVER
			_RPTN(0, "mouseCaptureObject->onPointerMove() : %s\n", typeid(*mouseCaptureObject).name());
#endif
			mouseCaptureObject->onPointerMove(lastMovePoint, flags);
		}
		else
		{
			if(isDraggingModules) // could this be handled with custom mouseCaptureObject? to remove need for check here?
			{
				// Snap-to-grid logic.
				gmpi::drawing::Size delta(lastMovePoint.x - pointPrev.x, lastMovePoint.y - pointPrev.y);
				if(delta.width != 0.0f || delta.height != 0.0f) // avoid false snap on selection
				{
					gmpi::drawing::Point dragModuleTopLeft = DraggingModulesInitialTopLeft + DraggingModulesOffset;
					gmpi::drawing::Point newPoint = snapToGrid(dragModuleTopLeft + delta);

					auto snapDelta = newPoint - dragModuleTopLeft;

					pointPrev += snapDelta;

					seInputTrace("  drag: delta=[%.1f,%.1f] snapDelta=[%.1f,%.1f]",
						delta.width, delta.height, snapDelta.width, snapDelta.height);

					if(snapDelta.width != 0.0 || snapDelta.height != 0.0)
					{
						Presenter()->DragSelection(snapDelta);
						DraggingModulesOffset += snapDelta;
					}
				}
				return gmpi::ReturnCode::Ok;
			}

            calcMouseOverObject(flags);

            if(mouseOverObject)
                mouseOverObject->onPointerMove(lastMovePoint, flags);
        }

		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ViewBase::onPointerUp(gmpi::drawing::Point point, int32_t flags)
	{
		point *= inv_viewTransform;

		Presenter()->NotDragging();
        
        if(mouseCaptureObject)
        {
            mouseCaptureObject->onPointerUp(point, flags);
            
#ifdef _DEBUG
            if(mouseCaptureObject)
            {
                _RPT0(_CRT_WARN, "WARNING: GUI MODULE DID NOT RELEASE MOUSECAPTURE!!!\n");
            }
#endif
        }
		else if(!draggingNewModuleId.empty())
		{
			/* mouse can only be captured by the window that ecieved the mpointer-down, and then only until the next pointer-up.
			int32_t isMouseCaptured{};
			getGuiHost()->getCapture(isMouseCaptured);
			if (isMouseCaptured)
			*/
			{
				if(inputHost)
					inputHost->releaseCapture();
				const auto moduleId = Utf8ToWstring(draggingNewModuleId); // TODO why does this get converted to UTF8 then back again?
				Presenter()->AddModule(moduleId.c_str(), point);
			}
			draggingNewModuleId.clear();
			if (onDragNewModuleEnded)
				onDragNewModuleEnded();
		}
        else if(isDraggingModules)
		{
			isDraggingModules = false;
			releaseCapture();
			autoScrollStop();

			if(DraggingObject && DraggingModulesOffset.width == 0.f && DraggingModulesOffset.height == 0.f)
			{
				// we clicked a module but didn't drag it. Perhaps user indended to auto-trace a pin?
				DraggingObject->OnClickedButDidntDrag();

				DraggingObject = {};
			}
		}

		// Still latched, so the press never moved: it was a click on whatever covers the
		// selection. Select that - see onPointerDown. Left-button release only, matching
		// the latch condition (a stray other-button up mid-gesture must not fire it).
		if(clickThroughHandle >= 0 && (flags & gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON) != 0)
		{
			Presenter()->ObjectClicked(clickThroughHandle, flags);
			clickThroughHandle = -1;
		}

		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ViewBase::onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta)
	{
		if(isDraggingModules)
			return gmpi::ReturnCode::Unhandled;

		currentPointerPosAbsolute = point;
		point *= inv_viewTransform;

		calcMouseOverObject(flags);

		if(!mouseOverObject)
			return gmpi::ReturnCode::Unhandled;

		mouseOverObject->onMouseWheel(point, flags, delta);
		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ViewBase::populateContextMenu(gmpi::drawing::Point point, gmpi::api::IUnknown* contextMenuItemsSink)
	{
		point *= inv_viewTransform;

		Presenter()->NotDragging();

		gmpi::shared_ptr<gmpi::api::IContextItemSink> menu;
		contextMenuItemsSink->queryInterface(&gmpi::api::IContextItemSink::guid, menu.put_void());

		auto moduleHandle = mouseOverObject ? mouseOverObject->getModuleHandle() : -1; // -1 = no module under mouse.
		Presenter()->populateContextMenu(menu, point, moduleHandle);

		if(mouseOverObject)
			mouseOverObject->populateContextMenu(point, menu);

		return gmpi::ReturnCode::Ok;
	}

#if 0
	gmpi::ReturnCode ViewBase::populateContextMenu2(gmpi::api::IContextItemSink* menu, gmpi::drawing::Point point)
	{
		Presenter()->NotDragging();

		auto moduleHandle = mouseOverObject ? mouseOverObject->getModuleHandle() : -1; // -1 = no module under mouse.
		Presenter()->populateContextMenu(menu, point, moduleHandle);

		//gmpi::shared_ptr<gmpi::api::IContextItemSink> menu;
		//contextMenuItemsSink->queryInterface(&gmpi::api::IContextItemSink::guid, menu.put_void());
		//if(!menu)
		//	return gmpi::ReturnCode::NoSupport;



		GmpiSdk::ContextMenuHelper menu(contextMenuCallbacks, contextMenuItemsSink);

		// Add items for Presenter
		// Cut, Copy, Paste etc.
		menu.currentCallback =
			[this](int32_t idx)
			{
				return Presenter()->onContextMenu(idx);
			};

		auto moduleHandle = mouseOverObject ? mouseOverObject->getModuleHandle() : -1; // -1 = no module under mouse.
		Presenter()->populateContextMenu(&menu, { x, y }, moduleHandle);

		if(mouseOverObject)
		{
			//			menu.populateFromObject(x, y, mouseOverObject);

			menu.currentCallback =
				[this](int32_t idx)
				{
					return mouseOverObject->vc_onContextMenu(idx);
				};

			mouseOverObject->populateContextMenu(x, y, &menu);

		}
		return gmpi::ReturnCode::Ok;
	}
#endif

	//gmpi::ReturnCode ViewBase::onContextMenu(int32_t idx)
	//{
	//	return gmpi::ReturnCode::Ok; //static_cast<gmpi::ReturnCode>(GmpiSdk::ContextMenuHelper::onContextMenu(contextMenuCallbacks, idx));
	//}

	gmpi::ReturnCode ViewBase::onKeyPress(wchar_t c)
	{
		return onKey(c, &lastMovePoint);
	}

	void ViewBase::invalidateRect(const gmpi::drawing::Rect* invalidRect)
	{
		if (!drawingHost)
			return;

		const auto rect = invalidRect ? *invalidRect : drawingBounds;
		drawingHost->invalidateRect(&rect);
	}

	void* ViewBase::getNativeWindowHandle()
	{
#if defined (_WIN32)
		// dialogHost (set by the base setHost, cleared by Unload) is the DrawingFrame —
		// the one object that actually knows the HWND.
		if (auto frame = dynamic_cast<gmpi::hosting::DxDrawingFrameBase*>(dialogHost.get()))
			return frame->getWindowHandle();
#endif
		return {};
	}

	void ViewBase::Init(class IPresenter* ppresentor)
	{
		presenter.reset(ppresentor);
		presenter->setView(this);
	}

	void ViewBase::BuildPatchCableNotifier(std::map<int, class ModuleView*>& guiObjectMap)
	{
		// Need notification of HC_PATCH_CABLES updates.
		ModuleViewPanel* patchCableNotifier = nullptr;
		{
			auto ob = std::make_unique<ModuleViewPanel>(L"SE PatchCableChangeNotifier", this, Presenter()->GenerateTemporaryHandle());
			patchCableNotifier = ob.get();
			guiObjectMap.insert({ ob->getModuleHandle(), ob.get() });
			assert(!isIteratingChildren);
			children.push_back(std::move(ob));
		}

		// Hook up host-connect manually.
		{
			int hostConnect = HC_PATCH_CABLES;
			int32_t attachedToHandle = -1; // = not attached.

			auto patchAutomator = dynamic_cast<GuiPatchAutomator3*>(getPatchAutomator(guiObjectMap)->getpluginParameters());

			int pmPinIdx = patchAutomator->Register(attachedToHandle, -1 - hostConnect, FT_VALUE); // PM->Plugin.
			const int pinId = 0;
			patchAutomatorWrapper_->AddConnection(pmPinIdx, patchCableNotifier, pinId);
			patchCableNotifier->AddConnection(pinId, patchAutomatorWrapper_, pmPinIdx);				// plugin->PM.
		}
	}

	ModuleViewPanel* ViewBase::getPatchAutomator(std::map<int, class ModuleView*>& guiObjectMap)
	{
		if(patchAutomatorWrapper_ == nullptr)
		{
			// Insert invisible objects for preset management etc.
			// Patch Manager.
			{
				auto ob = std::make_unique<ModuleViewPanel>(L"PatchAutomator", this, Presenter()->GenerateTemporaryHandle());
				patchAutomatorWrapper_ = ob.get();
				auto r = guiObjectMap.insert({ ob->getModuleHandle(), ob.get() });
				assert(r.second);

				assert(!isIteratingChildren);
				children.push_back(std::move(ob)); // ob now null.
			}

			auto patchAutomator = dynamic_cast<GuiPatchAutomator3*>(patchAutomatorWrapper_->getpluginParameters());
			patchAutomator->Sethost(Presenter()->GetPatchManager());
		}

		return patchAutomatorWrapper_;
	}

	// Resolve a connection's pin ID to its GUI pin description.
	//
	// The connection JSON carries each end's plug-description ID. For an
	// auto-duplicated pin that is the artificial ID the document assigned (2, 3, ...
	// past the declared pins), which Module_Info::gui_plugs does not hold, so a plain
	// lookup found nothing and the wire was connected with no type converter: a
	// wide (UTF-16) string from 'Fixed Values (text)' landed byte-for-byte in a
	// UTF-8 input of 'String Concat GUI'. Only the first wire, to the declared pin,
	// got its 'SE TextToText8Gui'. Resolve such IDs the way ModuleView::listGuiPins
	// does: every pin past the declared ones is a copy of the last declared pin,
	// when that pin auto-duplicates.
	static InterfaceObject* guiPinDescriptionForConnection(Module_Info* moduleInfo, int pinId)
	{
		if (auto* desc = moduleInfo->getGuiPinDescriptionById(pinId))
			return desc;

		if (moduleInfo->gui_plugs.empty())
			return nullptr;

		const auto& [lastId, lastDeclared] = *moduleInfo->gui_plugs.rbegin();
		if (pinId > lastId && lastDeclared->autoDuplicate())
			return lastDeclared;

		return nullptr;
	}

	// Initialise every GMPI editor in the tree BEFORE ConnectModules pushes a single
	// pin default.
	//
	// A GMPI editor creates its auto-duplicated pins in initialize() - it cannot know
	// the count until the host has told it (setTotalPins) - and the SDK helper drops
	// a value for a pin that does not exist yet. initialize() used to be called from
	// ConnectModules' default-setting loop, per module in document order, which only
	// protected a module from its OWN defaults: 'Fixed Values (text)', earlier in the
	// list, set its outputs while 'String Concat GUI' further down was still pinless,
	// and those strings were silently lost (setPin returned Fail, nobody looked).
	// Values that arrive later - a parameter from the patch manager, a control the
	// user moves - were fine, which is why only fixed values and defaults went missing.
	void ViewBase::initializeGmpiModulePins(const Json::Value& context)
	{
		for (const auto& module_element : context["modules"])
		{
			if (module_element["type"].asString() == "Container")
			{
				initializeGmpiModulePins(module_element);
				continue;
			}

			auto wrapper = Presenter()->HandleToObject(module_element["handle"].asInt());
			if (!wrapper || !wrapper->pluginParameters_GMPI)
				continue;

			// -1 not recorded/relevant. Only for auto-duplicating.
			const auto& pins_count = module_element["PinCount"];
			if (!pins_count.isNull())
				wrapper->setTotalPins(pins_count.asInt());

			wrapper->pluginParameters_GMPI->initialize();
		}
	}

	// A GUI pin's saved default, or "" when it has none. Pins without an "Id" follow on from the one before.
	static std::string guiPinDefault(const Json::Value& module_element, int wantedPinId)
	{
		int pinId = 0;
		for (auto& pin_element : module_element["Pins"])
		{
			if (!pin_element["Idx"].isNull()) // a DSP pin.
				continue;
			if (!pin_element["Id"].isNull())
				pinId = pin_element["Id"].asInt();
			if (pinId == wantedPinId)
				return pin_element["default"].asString();
			++pinId;
		}
		return {};
	}

	void ViewBase::ConnectModules(const Json::Value& context, std::map<int, class ModuleView*>& guiObjectMap)//, ModuleView* patchAutomatorWrapper)
	{
		const int32_t containerHandle = context["handle"].asInt();

		std::vector< std::pair< SE2::ModuleView*, int> > connectedInputs;

		// Publish Style and Use Style pins, by GUI pin id.
		constexpr int styleNamePin = 0;
		constexpr int publishedStyleOutPin = 2;
		constexpr int useStylePublishedPin = 2;

		// This container's published styles, visible here and in every container nested within it. The first of a name wins.
		publishedStyles_.emplace_back();
		for (auto& module_element : context["modules"])
		{
			if (module_element["type"].asString() != "SE: PublishStyle")
				continue;
			const auto name = guiPinDefault(module_element, styleNamePin);
			if (auto publisher = Presenter()->HandleToObject(module_element["handle"].asInt()); publisher && !name.empty())
				publishedStyles_.back().try_emplace(name, publisher);
		}

		// Step 1: Passively connect wires (no notification).
		// Doing this first allows defaults to be set strictly on only pins without wires.
		const Json::Value& modules_json = context["connections"];
		for(auto& lineElement : modules_json)
		{
			// or quicker to iterate?
//			int fromModule = -1;
//			int toModule = -1;
			auto fromModuleH = lineElement["fMod"].asInt();
			auto toModuleH = lineElement["tMod"].asInt();

			auto from = Presenter()->HandleToObject(fromModuleH); // !!! design problem, what if two objects have same handle (module + adorner)?
			auto to = Presenter()->HandleToObject(toModuleH);

			if(from && to) // are not muted.
			{
				int fromPinIndex = 0; // default if not specified.
				int toPinIndex = 0;
				fromPinIndex = lineElement["fPin"].asInt();
				toPinIndex = lineElement["tPin"].asInt();

				// Insert a type-converter module when the from/to pin datatypes differ.
				const auto fromModuleInfo = from->getModuleType();
				const auto toModuleInfo = to->getModuleType();
				if (fromModuleInfo && toModuleInfo
					&& fromModuleInfo->GuiPlugCount() > 0
					&& toModuleInfo->GuiPlugCount() > 0)
				{
					auto fromPinDesc = guiPinDescriptionForConnection(fromModuleInfo, fromPinIndex);
					auto toPinDesc = guiPinDescriptionForConnection(toModuleInfo, toPinIndex);

					if (fromPinDesc && toPinDesc)
					{
						// one converter, or two chained via wide text (e.g. float -> text -> UTF-8).
						for (auto converterId : getGuiConverterChain(fromPinDesc->GetDatatype(), toPinDesc->GetDatatype()))
						{
							auto converterModule = std::make_unique<ModuleViewPanel>(
								converterId, this, Presenter()->GenerateTemporaryHandle());
							auto converterRaw = converterModule.get();
							guiObjectMap.insert({converterRaw->getModuleHandle(), converterRaw});
							assert(!isIteratingChildren);
							children.push_back(std::move(converterModule));

							// Most converters are pin 0 in, pin 1 out, but not all ('Float To Text' has
							// 'Decimal Places' at pin 1). Use the converter's first input and first output.
							int converterIn = 0;
							int converterOut = 1;
							if (auto converterInfo = converterRaw->getModuleType())
							{
								int firstIn = -1;
								int firstOut = -1;
								for (auto& [id, pinDesc] : converterInfo->gui_plugs)
								{
									auto& first = pinDesc->GetDirection() == DR_OUT ? firstOut : firstIn;
									if (first == -1)
										first = id;
								}
								if (firstIn != -1)
									converterIn = firstIn;
								if (firstOut != -1)
									converterOut = firstOut;

								// The converter is not in the document, so STEP 2 won't set its defaults. Set them on
								// any other inputs (e.g. 'Decimal Places' = -1, automatic), else they'd be zero.
								for (auto& [id, pinDesc] : converterInfo->gui_plugs)
								{
									if (id == converterIn || pinDesc->GetDirection() != DR_IN)
										continue;

									auto dt = pinDesc->GetDatatype();
									if (dt == DT_ENUM)
										dt = DT_INT;

									const auto raw = ParseToRaw(dt, pinDesc->GetDefaultVal(), pinDesc->getClassName());
									converterRaw->setPin(0, 0, id, 0, (int32_t)raw.size(), (void*)raw.data());
								}
							}

							// Wire from[fromPinIndex] ↔ converter[in] (input side).
							from->AddConnection(fromPinIndex, converterRaw, converterIn);
							converterRaw->AddConnection(converterIn, from, fromPinIndex);
							connectedInputs.push_back({converterRaw, converterIn});

							// The next converter, or the normal connect below, wires on from converter[out].
							from = converterRaw;
							fromPinIndex = converterOut;
						}
					}
				}

				from->AddConnection(fromPinIndex, to, toPinIndex);
				to->AddConnection(toPinIndex, from, fromPinIndex);

				connectedInputs.push_back(std::make_pair(to, toPinIndex));
			}
		}

		// Wire each Use Style to the nearest Publish Style of its name: this container's, else an enclosing one's.
		std::vector<std::pair<SE2::ModuleView*, int>> styleWired;
		for (auto& module_element : context["modules"])
		{
			if (module_element["type"].asString() != "SE: UseStyle")
				continue;
			auto user = Presenter()->HandleToObject(module_element["handle"].asInt());
			const auto name = guiPinDefault(module_element, styleNamePin);
			if (!user || name.empty())
				continue;

			for (auto scope = publishedStyles_.rbegin(); scope != publishedStyles_.rend(); ++scope)
			{
				if (auto it = scope->find(name); it != scope->end())
				{
					it->second->AddConnection(publishedStyleOutPin, user, useStylePublishedPin);
					user->AddConnection(useStylePublishedPin, it->second, publishedStyleOutPin);
					connectedInputs.push_back({ user, useStylePublishedPin });
					styleWired.push_back({ user, useStylePublishedPin });
					break;
				}
			}
		}

		// STEP 2: Set pin defaults.

		// Iterate GUI modules.
		const Json::Value& modules_element = context["modules"];

		if(!modules_element.empty())
		{
			for(auto it = modules_element.begin(); it != modules_element.end(); ++it)
			{
				const auto& module_element = *it; // get actual pointer to json object (not a copy).

				int handle = 0;
				handle = module_element["handle"].asInt();
				std::string pluginType = module_element["type"].asString();

				Module_Info* moduleInfo;
				if(pluginType == "Container")
				{
					pluginType = "ContainerX"; // so GUI pin defaults handled correctly.
					ConnectModules(module_element, guiObjectMap);
				}

				moduleInfo = CModuleFactory::Instance()->GetById(JmUnicodeConversions::Utf8ToWstring(pluginType));

				auto wrapper = Presenter()->HandleToObject(handle);

				if(wrapper && moduleInfo) // should not usually be null, but avoid crash if it is.
				{
					const auto& pins_element = module_element["Pins"];

					std::vector<int> alreadSetDefault;
					if(!pins_element.isNull())
					{
						// Set GUI pin defaults.
						int pinId = 0;
						for(auto& pin_element : pins_element)
						{
							const auto& idx_e = pin_element["Idx"]; // indicates DSP Pin.
							if(idx_e.isNull())
							{
								const auto& id_e = pin_element["Id"];
								if(!id_e.isNull())
									pinId = id_e.asInt();

								// Set pin defaults.
								auto& default_element = pin_element["default"];
								if(!default_element.empty())
								{
									InterfaceObject* pinInfo{};

									// find the pin description for this pin.
									for(auto& pd : moduleInfo->gui_plugs)
									{
										if (pd.second->getPlugDescID() == pinId)
										{
											pinInfo = pd.second;
											break;
										}
									}

									// Can't find desc? assume it's an auto-duplicating pin.
									if(!pinInfo && !moduleInfo->gui_plugs.empty())
									{
										auto& last = *moduleInfo->gui_plugs.rbegin();

										if (last.second->autoDuplicate())
										{
											pinInfo = last.second;
										}
									}

									// A pin given a style wire above has no saved wire, so the editor still exports its (empty) default.
									if (pinInfo && std::find(styleWired.begin(), styleWired.end(), std::make_pair(wrapper, pinId)) == styleWired.end())
									{
										assert(pinInfo->GetDirection() == DR_OUT || !wrapper->isPinConnected(pinId) || !wrapper->isPinConnectionActive(pinId)); // can be connected to muted/unavailable module.

										auto dt = pinInfo->GetDatatype();
										if (dt == DT_ENUM) // special hack for enum lists on properties of GUI modules.
											dt = DT_INT;

										// className lets ParseToRaw convert struct:color defaults (hex -> raw Color).
										const auto raw = ParseToRaw(dt, default_element.asString(), pinInfo->getClassName());

										wrapper->setPin(0, 0, pinId, 0, (int32_t)raw.size(), (void*)raw.data());

										alreadSetDefault.push_back(pinId);
									}

#if 0
									auto def = default_element.asString();
									for(auto it2 = moduleInfo->gui_plugs.begin(); it2 != moduleInfo->gui_plugs.end(); ++it2)
									{
										auto& pinInfo = *(*it2).second;
										if(pinInfo.getPlugDescID() == pinId)
										{
											auto dt = pinInfo.GetDatatype();
											if(dt == DT_ENUM) // special hack for enum lists on properties of GUI modules.
											{
												dt = DT_INT;
											}

											auto raw = ParseToRaw(dt, def);

											assert(pinInfo.GetDirection() == DR_OUT || !wrapper->isPinConnected(pinId) || !wrapper->isPinConnectionActive(pinId)); // can be connected to muted/unavailable module.
											wrapper->setPin(0, 0, pinInfo.getPlugDescID(), 0, (int)raw.size(), (void*)(&raw[0]));

											alreadSetDefault.push_back(pinId);
											break;
										}
									}
#endif
								}

								++pinId; // Allows pinIdx to default to 1 + prev Idx. TODO, only used by slider2, could add this to exportXml.
							}
						}
					}

					// Standard defaults etc from module info.
					for(auto& plugInfoPair : moduleInfo->gui_plugs)
					{
						auto& pinInfo = *plugInfoPair.second;
						int pinId = pinInfo.getPlugDescID();

						// Default.
						if(pinInfo.GetDirection() == DR_IN)
						{
							wrapper->inputPinIds.push_back(pinId); // Cheap way of noting pin directions for correct feedback behaviour.

							if(!wrapper->isPinConnectionActive(pinId))
							{
								if(std::find(alreadSetDefault.begin(), alreadSetDefault.end(), pinId) == alreadSetDefault.end())
								{
									auto dt = pinInfo.GetDatatype();
									if(dt == DT_ENUM) // special hack for enum lists on properties of GUI modules.
									{
										dt = DT_INT;
									}
									// className lets ParseToRaw convert struct:color defaults (hex -> raw Color).
									auto raw = ParseToRaw(dt, pinInfo.GetDefaultVal(), pinInfo.getClassName());
									wrapper->setPin(0, 0, pinId, 0, (int)raw.size(), (void*)(&raw[0]));
								}
							}
						}

						if(pinInfo.isParameterPlug() || pinInfo.isHostControlledPlug())
						{
							int pmPinIdx = -1;
							auto patchAutomatorWrapper = wrapper->parent->getPatchAutomator(guiObjectMap);
							auto patchAutomator = dynamic_cast<GuiPatchAutomator3*>(patchAutomatorWrapper->getpluginParameters());

							//	bool isPolyphonic = false; // TODO.

							// Parameter.
							if(pinInfo.isParameterPlug())
							{
								pmPinIdx = patchAutomator->Register(handle, pinInfo.getParameterId(), (ParameterFieldType)pinInfo.getParameterFieldId()); // PM->Plugin.
							}
							else // Host-control.
							{
								assert(pinInfo.isHostControlledPlug());

								const int hostConnect = pinInfo.getHostConnect(); // pass as negative field to identify it as host-connect.

								int32_t attachedToHandle = -1; // = not attached.
								if(AttachesToVoiceContainer((HostControls)hostConnect))
								{
									attachedToHandle = module_element["VoiceContainer"].asInt();
								}
								else if (AttachesToParentContainer((HostControls)hostConnect))
								{
									attachedToHandle = containerHandle;
								}
								pmPinIdx = patchAutomator->Register(attachedToHandle, -1 - hostConnect, (ParameterFieldType)pinInfo.getParameterFieldId()); // PM->Plugin.
							}

							if(pmPinIdx != -1) // not available.
							{
								patchAutomatorWrapper->AddConnection(pmPinIdx, wrapper, pinId);
								wrapper->AddConnection(pinId, patchAutomatorWrapper, pmPinIdx);		// plugin->PM.
							}
						}
					}

					// -1 not recorded/relevant. Only for auto-duplicating.
					const auto& pins_count = module_element["PinCount"];
					if(!pins_count.isNull())
					{
						wrapper->setTotalPins(pins_count.asInt());

						// Auto-duplicated inputs are inputs too, else the mono-directional sort never looks upstream of them.
						if (!moduleInfo->gui_plugs.empty())
						{
							const auto& [lastId, lastDeclared] = *moduleInfo->gui_plugs.rbegin();
							if (lastDeclared->autoDuplicate() && lastDeclared->GetDirection() == DR_IN)
							{
								const int duplicates = pins_count.asInt() - static_cast<int>(moduleInfo->gui_plugs.size());
								for (int i = 1; i <= duplicates; ++i)
									wrapper->inputPinIds.push_back(lastId + i);
							}
						}
					}

					// GMPI editors were initialised (pins created) in initializeGmpiModulePins,
					// before any of the defaults above were pushed. A sub-container's wrapper is
					// the exception: its "editor" is the SubView, whose initialize() initialises
					// the children, so it stays here - after they are connected - as it always has.
					if (pluginType == "ContainerX" && wrapper->pluginParameters_GMPI)
						wrapper->pluginParameters_GMPI->initialize();
				}
			}
		}


		auto containerXmoduleInfo = CModuleFactory::Instance()->GetById(L"ContainerX"); // so GUI pin defaults handled correctly.
		const int64_t defaultPinValue = 0;

		// STEP3 : Push pin values down wires.
		for(auto& inputPin : connectedInputs)
		{
			auto to = inputPin.first;
			auto toPinIndex = inputPin.second;

			auto it = to->connections_.find(toPinIndex);
			if(it != to->connections_.end())
			{
				auto& connection = (*it).second;
				auto fromPinIndex = connection.otherModulePinIndex_;
				auto from = connection.otherModule_;

				// Has that module already output a value on the outgoing pin?
				// If so, pass it on.
				assert(!from->initialised_);

				// Sent before this wire existed (initializeGmpiModulePins runs before Step 1), so it went nowhere.
				bool delivered = false;
				for(const auto& value : from->undeliveredValues_)
				{
					if(value.pinIndex == fromPinIndex)
					{
						to->setPin(from, fromPinIndex, toPinIndex, value.voice, (int32_t)value.data.size(), value.data.data());
						delivered = true;
					}
				}

				if(!delivered && from->alreadySentDataPins_.end() == std::find(from->alreadySentDataPins_.begin(), from->alreadySentDataPins_.end(), fromPinIndex))
				{
					// Module hasn't sent anything yet.
					// When output pin is the default value (0), module won't ever send anything (then to-pin NEVER gets updated).
					// In this case send pin's default value. ('from' module can still override it later during initialisation).
					auto moduleInfo = to->getModuleType();
					
					if (!moduleInfo) // skip missing modules
						continue;

					if(moduleInfo->UniqueId() == L"Container")
					{
						moduleInfo = containerXmoduleInfo;
					}

					auto safePinIndex = (std::min)(toPinIndex, moduleInfo->GuiPlugCount() - 1); // Autoduplicating assume last index.
					if(safePinIndex >= 0) // ignore legacy SDK2 modules like "Bools to List"
					{
						auto datatype = moduleInfo->getGuiPinDescriptionByPosition(safePinIndex)->GetDatatype();
						to->setPin(from, fromPinIndex, toPinIndex, 0, getDataTypeSize(datatype), (void*)&defaultPinValue);
					}
				}
			}
		}

		publishedStyles_.pop_back();
	}

	int32_t ViewBase::setCapture(IViewChild* module)
	{
		//		assert(dynamic_cast<SE2::PatchCableView*>(module) == 0);
		mouseCaptureObject = module;
		return inputHost ? static_cast<int32_t>(inputHost->setCapture()) : gmpi::MP_FAIL;
	}

	int32_t ViewBase::releaseCapture()
	{
		mouseCaptureObject = nullptr;
		auto r = inputHost ? static_cast<int32_t>(inputHost->releaseCapture()) : gmpi::MP_FAIL;

		calcMouseOverObject(0);

		return r;
	}

	gmpi::ReturnCode ViewBase::getToolTip(gmpi::drawing::Point point, gmpi::api::IString* returnString)
	{
		// Convert from view-space (incoming, the same coords HostedView/onPointer*
		// receive) to document-space, where children's hit-test rects live.
		// Every other ViewBase input handler does this transform too — see
		// onPointerDown/onPointerMove/onPointerUp.
		point = point * inv_viewTransform;

		std::string returnToolTip;

		for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
		{
			auto& m = *it;
			if(m->hitTest(point, 0) == gmpi::ReturnCode::Ok)
			{
				returnToolTip = m->getToolTip(point);
				break;
			}
		}

		if (returnToolTip.empty())
			return gmpi::ReturnCode::Unhandled;

		returnString->setData(returnToolTip.data(), (int32_t)returnToolTip.size());
		return gmpi::ReturnCode::Ok;
	}

	void ViewBase::RemoveChild(IViewChild* child)
	{
		if (mouseOverObject == child)
		{
			mouseOverObject = nullptr;
		}
		if (frontMostHitObject == child)
		{
			frontMostHitObject = nullptr;
		}

		for (auto it = children.begin(); it != children.end(); ++it)
		{
			if ((*it).get() == child)
			{
				assert(!isIteratingChildren);
				children.erase(it);
				break;
			}
		}
	}

	void ViewBase::OnDragSelectionBox(int32_t flags, gmpi::drawing::Rect selectionRect)
	{
		// can't select them while iterating because fresh adorners invalidate vector.
		std::vector<int32_t> modulesToSelect;

		// MODULES
		for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
		{
			auto& m = *it;

			if (m->hitTestR(flags, selectionRect))
				modulesToSelect.push_back(m->getModuleHandle());
		}

		for(auto h : modulesToSelect)
			Presenter()->ObjectSelect(h);
	}

	gmpi::ReturnCode ViewBase::setHover(bool isMouseOverMe)
	{
		if (!isMouseOverMe && mouseOverObject)
		{
			mouseOverObject->setHover(false);
			mouseOverObject = {};

			return gmpi::ReturnCode::Ok;
		}

		return gmpi::ReturnCode::Unhandled;
	}

	void ViewBase::onSubPanelMadeVisible()
	{
		// if a sub-panel just blinked into existence, need to update mouse over object on myself AND on it. Else the next click will be ignored.
		// calling ViewBase to avoid the offset imposed by the sub-panel (which has already been accounted for)
		ViewBase::onPointerMove(lastMovePoint, 0);
	}

	void ViewBase::calcMouseOverObject(int32_t flags)
	{
#if DEBUG_MOUSEOVER
		_RPT0(0, "\n\nViewBase::calcMouseOverObject()\n");
#endif
		// When one object has captured the mouse — or a module drag is in progress —
		// don't recompute the hover object. The drag case keeps hover-scopes/connector
		// highlights suppressed for the duration of the drag (it's cleared at drag start).
		if (mouseCaptureObject || isDraggingModules)
		{
#if DEBUG_MOUSEOVER
			_RPT0(0, "Mouse already captured. exit.\n");
#endif
			return;
		}

		IViewChild* hitObject{};
		float bestScore = 25.0f;	// maximum distance from mouse pointer to be considered a 'hit' (e.g. for hitting pins slightly off-target).
									// objects can impose a lower threshhold. e.g. structureview is 12 pixels max.

		// The same contest WITHOUT the selected-module tie-break below: whatever the
		// user sees on top at this point. Kept so a click can still reach it.
		IViewChild* frontMost{};
		float frontMostScore = bestScore;

		const bool tracing = seInputTraceEnabled();
		const auto hitTestStartMs = tracing ? seInputTraceNowMs() : 0.0;

		isIteratingChildren = true;
		for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
		{
			auto& m = *it;
#if DEBUG_MOUSEOVER
#endif
			auto score = m->hitTestFuzzy(flags, lastMovePoint);

			// Strict Z-order: the front-most child to reach a given score keeps it.
			if(score < frontMostScore)
			{
				frontMost = m.get();
				frontMostScore = score;
			}

#if DEBUG_MOUSEOVER
			if (score < 30.f)
			{
				_RPTN(0, "%s : %f pixels\n", typeid(*m.get()).name(), score);
			}
#endif

			// Figma-style priority: on a tie, a selected module beats an unselected module stacked in front of it,
			// so the selection can be clicked and dragged out from underneath.
			// Modules only: adorners and cables keep strict Z-order (e.g. the selected module's own resize handles).
			const bool selectedModulePriority =
				   score == bestScore
				&& hitObject
				&& m->getSelected()
				&& !hitObject->getSelected()
				&& dynamic_cast<ModuleView*>(m.get())
				&& dynamic_cast<ModuleView*>(hitObject)
				&& Presenter()->editEnabled();

			if(score < bestScore || selectedModulePriority) // 'hard' hit test-> && score == 0.0f)
			{
#if DEBUG_MOUSEOVER
				_RPTN(0, "HIT: %s\n", typeid(*m.get()).name());
#endif
				hitObject = m.get();
				bestScore = score;
			}
			else
			{
//#if DEBUG_MOUSEOVER
//				_RPTN(0, "MISS: %s\n", typeid(*m.get()).name());
//#endif
			}
		}
		isIteratingChildren = false;

		if (tracing)
			seInputTrace("  hittest: %.3f ms children=%d hit=%d changed=%d",
				seInputTraceNowMs() - hitTestStartMs, (int)children.size(),
				hitObject ? hitObject->getModuleHandle() : -1, hitObject != mouseOverObject ? 1 : 0);

		frontMostHitObject = frontMost;

		if(hitObject != mouseOverObject)
		{
			if(mouseOverObject)
				mouseOverObject->setHover(false);

			mouseOverObject = hitObject;

			if(mouseOverObject)
				mouseOverObject->setHover(true);
		}
	}

	void ViewBase::OnChildDeleted(IViewChild* childObject)
	{
		if (mouseOverObject == childObject)
		{
			mouseOverObject = nullptr;
		}
		if (frontMostHitObject == childObject)
		{
			frontMostHitObject = nullptr;
		}
	}

	bool ViewBase::onTimer()
	{
		// Default: no timer work. TopView overrides for auto-scroll.
		return false;
	}

	// in an exported plugin the top-level panel is the plugin window, a size worth knowing (in panel units, so unzoomed).
	gmpi::drawing::Size TopView::sizeForParentSizeClients(const gmpi::drawing::Rect& finalRect) const
	{
		if (BundleInfo::instance()->isEditor)
			return ViewBase::sizeForParentSizeClients(finalRect);

		return { getWidth(finalRect) / zoomFactor, getHeight(finalRect) / zoomFactor };
	}

	gmpi::ReturnCode TopView::arrange(const gmpi::drawing::Rect* finalRect)
	{
		const auto result = ViewBase::arrange(finalRect);
		// drawingBounds has been updated; recompute pan/zoom mapping from centerPos+zoom.
		calcViewTransform();

		return result;
	}

	gmpi::ReturnCode TopView::onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta)
	{
		// NOTE: deliberately NOT early-ing out while isDraggingModules is set. Wheel
		// pan/zoom is allowed mid-drag so the user can scroll the canvas to an off-screen
		// drop location without releasing the module. The drag is re-synced to the cursor
		// at the end of this function (see the isDraggingModules block before the return).
		currentPointerPosAbsolute = point;
		point *= inv_viewTransform;

		const bool hasScrollbars = hscrollBar && vscrollBar;

		// <ALT> causes scroll wheel events to pass to client
		if ((flags & gmpi_gui_api::GG_POINTER_KEY_ALT) || !hasScrollbars)
			return ViewBase::onMouseWheel(currentPointerPosAbsolute, flags, delta);

		// <CTRL> wheel = zoom about the cursor
		if (flags & gmpi_gui_api::GG_POINTER_KEY_CONTROL)
		{
			const auto mouseDocPos = currentPointerPosAbsolute * inv_viewTransform;

			if (delta < 0)
				zoomFactor /= 1.25f;
			else
				zoomFactor *= 1.25f;

			zoomFactor = std::clamp(zoomFactor, 0.1f, 10.0f);

			// Compute the snapped zoom that calcViewTransform will actually use,
			// so centerPos keeps the doc point exactly under the mouse.
			constexpr float gridDips = 12.0f;
			const float dpiScale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
			const float snappedZoom = std::round(zoomFactor * gridDips * dpiScale) / (gridDips * dpiScale);

			// Solving view = (doc - centerPos)*zoom + canvasCenter() for the
			// centre that keeps mouseDocPos under the cursor. canvasCenter()
			// (the helper) is the pane's MIDPOINT -- its comment carries the
			// half-size trap this line shipped with (TIDE BACKLOG E67, E42's
			// defect one function from where E42 fixed it).
			const auto center = canvasCenter();
			centerPos.x = mouseDocPos.x + (center.x - currentPointerPosAbsolute.x) / snappedZoom;
			centerPos.y = mouseDocPos.y + (center.y - currentPointerPosAbsolute.y) / snappedZoom;

			Presenter()->SetPanZoom(centerPos, zoomFactor);
		}
		else
		{
			// shift+wheel or trackpad horizontal swipe = horizontal scroll, plain wheel = vertical scroll.
			// delta is in pixels; convert to doc coords.
			constexpr float pixelsPerDetent = 0.25f; // 120 delta per wheel detent
			const bool horizontal = (flags & (gmpi_gui_api::GG_POINTER_KEY_SHIFT | gmpi_gui_api::GG_POINTER_SCROLL_HORIZ)) != 0;
			if (horizontal)
				centerPos.x -= static_cast<float>(delta) * pixelsPerDetent / zoomFactor;
			else
				centerPos.y -= static_cast<float>(delta) * pixelsPerDetent / zoomFactor;

			Presenter()->SetViewCenter(centerPos);
		}

		// While a module drag is in progress, the pan/zoom above just moved the canvas
		// out from under the gesture. Replay a pointer-move at the current cursor so the
		// grabbed module(s) stay glued to the cursor instead of sliding away with the
		// canvas. The presenter round-trip (SetViewCenter/SetPanZoom →
		// OM_VIEW_PANORZOOM_CHANGED → setPanZoom → calcViewTransform) is synchronous, so
		// inv_viewTransform is already current here — same resync auto-scroll uses in onTimer().
		if (isDraggingModules)
			onPointerMove(currentPointerPosAbsolute, flags);

		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode TopView::onPointerDown(gmpi::drawing::Point point, int32_t flags)
	{
		// Middle-button press begins a grab-pan of the canvas. Intercept before the
		// normal hit-test/selection path so panning never disturbs the selection and
		// works regardless of what's under the cursor (like most node editors).
		// <ALT> passes the event to the module under the mouse instead (same
		// convention as the scroll wheel in onMouseWheel).
		if ((flags & gmpi_gui_api::GG_POINTER_FLAG_THIRDBUTTON) != 0
			&& (flags & gmpi_gui_api::GG_POINTER_KEY_ALT) == 0)
		{
			isPanning = true;
			panRefMouse = point;       // absolute (panel) coords
			panRefCenter = centerPos;  // document coords

			// Logical capture so the host's OnTimer cursor-poll keeps the pan alive when
			// the drag wanders outside the panel (same machinery as auto-scroll). Capture
			// directly via the host rather than ViewBase::setCapture(), which would also
			// route subsequent moves to a captured child — we want them here.
			if (inputHost)
				inputHost->setCapture();

			return gmpi::ReturnCode::Ok;
		}

		return ViewBase::onPointerDown(point, flags);
	}

	gmpi::ReturnCode TopView::onPointerMove(gmpi::drawing::Point point, int32_t flags)
	{
		if (isPanning)
		{
			// Pan so the document point grabbed at button-down stays under the cursor.
			// inv_viewTransform's _11/_22 are the screen->doc scale (1 / snappedZoom);
			// they depend only on zoom, not pan, so they're constant for the gesture.
			centerPos.x = panRefCenter.x - (point.x - panRefMouse.x) * inv_viewTransform._11;
			centerPos.y = panRefCenter.y - (point.y - panRefMouse.y) * inv_viewTransform._22;
			Presenter()->SetViewCenter(centerPos);
			return gmpi::ReturnCode::Ok;
		}

		return ViewBase::onPointerMove(point, flags);
	}

	gmpi::ReturnCode TopView::onPointerUp(gmpi::drawing::Point point, int32_t flags)
	{
		if (isPanning && (flags & gmpi_gui_api::GG_POINTER_FLAG_THIRDBUTTON) != 0)
		{
			isPanning = false;
			releaseCapture(); // drops logical capture and recalcs hover (calcMouseOverObject)
			return gmpi::ReturnCode::Ok;
		}

		return ViewBase::onPointerUp(point, flags);
	}

	void TopView::autoScrollStart()
	{
		isAutoScrolling = true;
		startTimer(24); // ms
	}

	void TopView::autoScrollStop()
	{
		isAutoScrolling = false;
	}

	bool TopView::onTimer()
	{
		if (!isAutoScrolling)
			return false;

		// Auto-scroll triggers when the mouse leaves drawingBounds. Compare
		// the mouse position to the actual edges; the previous formula used
		// (right - left) on one side, which only worked when drawingBounds
		// started at (0,0). In contexts where the view is arranged off-origin
		// (e.g. the TIDE plugin's three-pane layout, where the editor strip
		// starts at the browser-strip's right edge), that made auto-scroll
		// kick in well inside the visible area on the right and never fire
		// on the left.
		float autoScrolDx = (std::max)(0.0f, drawingBounds.left - currentPointerPosAbsolute.x) - (std::max)(0.0f, currentPointerPosAbsolute.x - drawingBounds.right);
		float autoScrolDy = (std::max)(0.0f, drawingBounds.top  - currentPointerPosAbsolute.y) - (std::max)(0.0f, currentPointerPosAbsolute.y - drawingBounds.bottom);

		constexpr float maxSpeed = 22.f; // pixels per timer tick (24ms)
		autoScrolDx = std::clamp(autoScrolDx * 0.5f, -maxSpeed, maxSpeed);
		autoScrolDy = std::clamp(autoScrolDy * 0.5f, -maxSpeed, maxSpeed);

		if (autoScrolDx != 0.f || autoScrolDy != 0.f)
		{
			// move the view (pixel deltas converted to doc coords)
			centerPos.x -= autoScrolDx / zoomFactor;
			centerPos.y -= autoScrolDy / zoomFactor;
			calcViewTransform(); // and redraws
			// Auto-scroll changes centerPos but calcViewTransform alone
			// doesn't refresh the scrollbar spec — external scrollbars
			// (TIDE's drawn ones, the GUI app's WinUI ones) stay frozen
			// while the canvas glides under the cursor unless we ping
			// updateScrollBars here.
			updateScrollBars();

			// pointer moves (relative to the view)
			int32_t flags = gmpi_gui_api::GG_POINTER_FLAG_INCONTACT | gmpi_gui_api::GG_POINTER_FLAG_PRIMARY | gmpi_gui_api::GG_POINTER_FLAG_CONFIDENCE;
			onPointerMove(currentPointerPosAbsolute, flags);
		}

		return true;
	}

	void TopView::calcViewTransform() // keywords: calcViewMatrix, calcTransform, updateTransform, updateViewMatrix
	{
		// Quantize zoom so that every 12 DIPs maps to an integer number of physical pixels.
		constexpr float gridDips = 12.0f;
		const float dpiScale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
		const float snappedGridPixels = std::round(zoomFactor * gridDips * dpiScale);
		const float snappedZoom = snappedGridPixels / (gridDips * dpiScale);

		// canvasCenter() is the pane's MIDPOINT, not half its SIZE -- the
		// full story (TIDE BACKLOG E42: three runs, two zooms, one constant
		// +240 DIP; and E67, the same defect in onMouseWheel) lives on the
		// helper's declaration, which is now the quantity's ONE owner.
		const gmpi::drawing::Point center = canvasCenter();

		// Derive scroll offset from center (doc coords) and snapped zoom.
		float scrollX = center.x - centerPos.x * snappedZoom;
		float scrollY = center.y - centerPos.y * snappedZoom;

		// Snap scroll to physical pixels so grid lines land exactly on pixel boundaries.
		scrollX = std::round(scrollX * dpiScale) / dpiScale;
		scrollY = std::round(scrollY * dpiScale) / dpiScale;

		// Single transform used for both rendering and coordinate mapping.
		viewTransform = gmpi::drawing::makeScale({ snappedZoom, snappedZoom });
		viewTransform *= gmpi::drawing::makeTranslation({ scrollX, scrollY });

		viewTransformPrecise = viewTransform;
		inv_viewTransform = invert(viewTransformPrecise);

		invalidateRect();

		if (onViewTransformChanged)
			onViewTransformChanged();
	}

	bool TopView::renderThumbnail(gmpi::drawing::Graphics& g, gmpi::drawing::Rect tileRect)
	{
		const float paneW = drawingBounds.right - drawingBounds.left;
		const float paneH = drawingBounds.bottom - drawingBounds.top;
		if (!Presenter() || paneW <= 0.0f || paneH <= 0.0f)
			return false;

		// Nothing to do unless the tile is being repainted.
		if (!overlaps(tileRect, g.getAxisAlignedClip()))
			return true;

		const bool tracing = seInputTraceEnabled();
		const auto startMs = tracing ? seInputTraceNowMs() : 0.0;

		// Scale the pane to cover the tile, centred.
		const float scale = (std::max)((tileRect.right - tileRect.left) / paneW, (tileRect.bottom - tileRect.top) / paneH);
		const auto paneCenter = canvasCenter();

		auto paneToTile = gmpi::drawing::makeTranslation({ -paneCenter.x, -paneCenter.y });
		paneToTile *= gmpi::drawing::makeScale({ scale, scale });
		paneToTile *= gmpi::drawing::makeTranslation({ (tileRect.left + tileRect.right) * 0.5f, (tileRect.top + tileRect.bottom) * 0.5f });

		const auto originalTransform = g.getTransform();

		g.pushAxisAlignedClip(tileRect);
		g.setTransform(paneToTile * originalTransform);

		render(gmpi::drawing::AccessPtr::get(g)); // applies viewTransform, so the tile shows what the pane shows

		g.setTransform(originalTransform);
		g.popAxisAlignedClip();

		if (tracing)
			seInputTrace("thumbnail-live: %.3f ms scale=%.4f visible=%d", seInputTraceNowMs() - startMs, scale, (int)visibleChildren.size());

		return true;
	}

	gmpi::ReturnCode TopView::setHost(gmpi::api::IUnknown* phost)
	{
		const auto r = ViewBase::setHost(phost);

		// A host can now report the real rasterization scale, so redo the
		// DPI-quantised zoom -- see the declaration for why it was wrong.
		// Cheap and idempotent: recomputing with an unchanged DPI produces the
		// identical matrix, and the trailing invalidateRect() only queues a
		// dirty rect (and no-ops while drawingHost is null).
		if (phost)
			calcViewTransform();

		return r;
	}

	void TopView::onHScroll(double visibleLeft)
	{
		if (avoidRecusion)
			return;

		const double viewWidth = drawingBounds.right - drawingBounds.left;
		centerPos.x = static_cast<float>(visibleLeft + viewWidth / (2.0 * zoomFactor));
		calcViewTransform();
	}

	void TopView::onVScroll(double visibleTop)
	{
		if (avoidRecusion)
			return;

		const double viewHeight = drawingBounds.bottom - drawingBounds.top;
		centerPos.y = static_cast<float>(visibleTop + viewHeight / (2.0 * zoomFactor));
		calcViewTransform();
	}

	void TopView::updateScrollBars()
	{
		if (!hscrollBar || !vscrollBar)
			return;

		avoidRecusion = true;

		constexpr double canvasSize = viewDimensions;
		const double viewWidth  = drawingBounds.right  - drawingBounds.left;
		const double viewHeight = drawingBounds.bottom - drawingBounds.top;

		// All values in document coordinates.
		const double visibleWidth  = viewWidth  / zoomFactor;
		const double visibleHeight = viewHeight / zoomFactor;
		const double visibleLeft   = centerPos.x - visibleWidth  * 0.5;
		const double visibleTop    = centerPos.y - visibleHeight * 0.5;
		const double visibleRight  = visibleLeft + visibleWidth;
		const double visibleBottom = visibleTop  + visibleHeight;

		const double scrollMinX = (std::min)(visibleLeft,  0.0);
		const double scrollMinY = (std::min)(visibleTop,   0.0);
		const double canScrollH = (std::max)(0.0, canvasSize - visibleRight)  + (std::max)(0.0, visibleLeft);
		const double canScrollV = (std::max)(0.0, canvasSize - visibleBottom) + (std::max)(0.0, visibleTop);

		scrollBarSpec h;
		h.Value        = visibleLeft;
		h.Minimum      = scrollMinX;
		h.Maximum      = scrollMinX + canScrollH;
		h.ViewportSize = visibleWidth;
		h.LargeChange  = canScrollH * 0.2;
		h.SmallChange  = canScrollH * 0.05;
		hscrollBar(h);

		scrollBarSpec v;
		v.Value        = visibleTop;
		v.Minimum      = scrollMinY;
		v.Maximum      = scrollMinY + canScrollV;
		v.ViewportSize = visibleHeight;
		v.LargeChange  = canScrollV * 0.2;
		v.SmallChange  = canScrollV * 0.05;
		vscrollBar(v);

		avoidRecusion = false;
	}

	gmpi::drawing::Point ViewBase::snapToGrid(gmpi::drawing::Point p)
	{
		const auto rack = Presenter()->getRackLayout();

		// snapWidth, not hpWidth -- see RackLayout. hpWidth stays the visual HP.
		gmpi::drawing::Size grid{ rack.snapWidth, rack.rowHeight };
		gmpi::drawing::Point origin = rack.origin;

		if (!rack.enabled)
		{
			const auto snapSize = static_cast<float>(Presenter()->GetSnapSize());
			grid = { snapSize, snapSize };
			origin = {};
		}

		return {
			origin.x + floorf((grid.width  * 0.5f + p.x - origin.x) / grid.width ) * grid.width,
			origin.y + floorf((grid.height * 0.5f + p.y - origin.y) / grid.height) * grid.height
		};
	}

	void TopView::renderRack(Graphics& g, const RackLayout& rack)
	{
		gmpi::drawing::Rect cliprect = g.getAxisAlignedClip();
		cliprect.left   = (std::max)(cliprect.left,   0.0f);
		cliprect.top    = (std::max)(cliprect.top,    0.0f);
		cliprect.right  = (std::min)(cliprect.right,  (float)viewDimensions);
		cliprect.bottom = (std::min)(cliprect.bottom, (float)viewDimensions);

		if (cliprect.right <= cliprect.left || cliprect.bottom <= cliprect.top)
			return;

		// BACKLOG E58 -- FILL THE WHOLE EDITING AREA FIRST, BEFORE ANY BAND CLAMPING.
		//
		// THIS FUNCTION OWNS THE FILL of the editing area: its call site is commented
		// "fill the drawing area" and the non-rack branch beside it fills the same
		// bounds with LightGray. E39 clamped cliprect to the row-aligned band BEFORE
		// the fill below, so the partial row at the canvas edge received no fill from
		// anything and showed stale framebuffer -- reported as "the area above the top
		// rail is drawing garbage, smears of the real content".
		//
		// It was invisible in a screenshot because a fresh launch has a black buffer,
		// so an unpainted hole and a deliberate black background look identical. It
		// only shows once something has been drawn there and scrolled away.
		//
		// 0x555555 is the SAME colour ContainerView fills outside editingBounds with,
		// so the region beyond the rack reads the same whether it is above, below or
		// beside it -- rather than a fourth colour invented here. E39's Accept is
		// still met: the partial region is not drawn AS RACK. It is drawn as surround,
		// which is what "not drawn as rack at all" was always meant to mean.
		auto brush = g.createSolidColorBrush(colorFromHex(0x555555u));
		g.fillRectangle(cliprect, brush);

		// BACKLOG E39 -- THE RACK IS A WHOLE NUMBER OF ROWS, AND A PARTIAL ROW AT THE
		// CANVAS EDGE IS NOT DRAWN AS RACK AT ALL.
		//
		// The rails are laid out from rack.origin, which is the panel rect's top-left
		// and is an arbitrary document coordinate -- so the canvas edges at 0 and
		// viewDimensions almost never land on a row boundary. The fill below covered
		// the whole cliprect regardless, which left a strip of case interior with a
		// rail on ONE side at the top of the canvas, and a much larger one at the
		// bottom. Measured on macOS before this change, at 1.5x: 102 px (0.18 of a
		// row) above the first rail and 452 px (0.78 of a row) below the last.
		//
		// A module dropped in either has nothing to seat against, and the top one is
		// the region a fresh document opens onto -- the first thing a new user sees.
		//
		// The band is computed against the CANVAS, not against the cliprect: the
		// cliprect is whatever dirty region is being repainted, so aligning to it
		// would make the rack's extent depend on what happened to need redrawing.
		// An earlier reading of this row blamed kRackViewDips for the same symptom;
		// four screenshots at different scroll positions gave four different strip
		// heights, which is what ruled a fixed canvas constant out.
		const float bandTop    = rack.origin.y + ceilf ((0.0f                    - rack.origin.y) / rack.rowHeight) * rack.rowHeight;
		const float bandBottom = rack.origin.y + floorf(((float)viewDimensions   - rack.origin.y) / rack.rowHeight) * rack.rowHeight;

		cliprect.top    = (std::max)(cliprect.top,    bandTop);
		cliprect.bottom = (std::min)(cliprect.bottom, bandBottom);

		// Nothing of the rack proper falls in this dirty region -- the surround above
		// is already painted, so there is nothing further to do.
		if (cliprect.right <= cliprect.left || cliprect.bottom <= cliprect.top)
			return;

		// The case interior, seen through empty slots. Band only, per E39.
		brush.setColor(colorFromHex(0x1B1B1Du));
		g.fillRectangle(cliprect, brush);

		pixelSnapper2 snap(g.getTransform(), drawingHost->getRasterizationScale());

		const auto zoom = g.getTransform()._11;
		const bool drawHoles = zoom > 0.5f; // too small to make out, and there are a lot of them

		// Whole rows only, per the band above. bandLastRow is one short of the row
		// that STARTS at bandBottom, because that row would run off the canvas.
		const int bandFirstRow = static_cast<int>(lroundf((bandTop    - rack.origin.y) / rack.rowHeight));
		const int bandLastRow  = static_cast<int>(lroundf((bandBottom - rack.origin.y) / rack.rowHeight)) - 1;

		const int firstRow = (std::max)(bandFirstRow, static_cast<int>(floorf((cliprect.top    - rack.origin.y) / rack.rowHeight)));
		const int lastRow  = (std::min)(bandLastRow,  static_cast<int>(floorf((cliprect.bottom - rack.origin.y) / rack.rowHeight)));
		const int firstCol = static_cast<int>(floorf((cliprect.left   - rack.origin.x) / rack.hpWidth));
		const int lastCol  = static_cast<int>(floorf((cliprect.right  - rack.origin.x) / rack.hpWidth));

		const auto railColor      = colorFromHex(0x9A9A9Eu);
		const auto railHighlight  = colorFromHex(0xC8C8CCu);
		const auto railShadow     = colorFromHex(0x5E5E62u);
		const auto holeColor      = colorFromHex(0x46464Au);

		const auto edge = snap.thickness(1.0f);
		const float holeRadius = rack.hpWidth * 0.13f;

		for (int row = firstRow; row <= lastRow; ++row)
		{
			const float rowTop = rack.origin.y + row * rack.rowHeight;

			// A rail at the top and the bottom of the row, as in a real case.
			const float railTops[2] = { rowTop, rowTop + rack.rowHeight - rack.railHeight };

			for (const float railTop : railTops)
			{
				const float top    = snap.snapY(railTop);
				const float bottom = snap.snapY(railTop + rack.railHeight);

				if (bottom < cliprect.top || top > cliprect.bottom)
					continue;

				brush.setColor(railColor);
				g.fillRectangle({ cliprect.left, top, cliprect.right, bottom }, brush);

				// Bevel the extruded aluminium: lit along the top, shaded along the bottom.
				brush.setColor(railHighlight);
				const auto lit = top + edge.center_offset;
				g.drawLine({ cliprect.left, lit }, { cliprect.right, lit }, brush, edge.width);

				brush.setColor(railShadow);
				const auto shaded = bottom - edge.width + edge.center_offset;
				g.drawLine({ cliprect.left, shaded }, { cliprect.right, shaded }, brush, edge.width);

				if (!drawHoles)
					continue;

				// One threaded mounting hole per HP.
				brush.setColor(holeColor);
				const float holeY = (top + bottom) * 0.5f;
				for (int col = firstCol; col <= lastCol; ++col)
				{
					const float holeX = rack.origin.x + (col + 0.5f) * rack.hpWidth;
					g.fillCircle({ holeX, holeY }, holeRadius, brush);
				}
			}
		}
	}

	void TopView::renderGrid(Graphics& g, Color gridColor)
	{
		const auto zoom = g.getTransform()._11;
		if (zoom <= 0.1f)
			return;

		auto brush = g.createSolidColorBrush(gridColor);

		pixelSnapper2 snap(g.getTransform(), drawingHost->getRasterizationScale());

		const auto thinLine = snap.thickness(1.0f);
		const auto thickLine = snap.thickness(3.0f);

		const auto drawFinegrid = zoom > 0.6f;

		gmpi::drawing::Rect cliprect = g.getAxisAlignedClip();
		cliprect.left   = (std::max)(cliprect.left,   0.0f);
		cliprect.top    = (std::max)(cliprect.top,    0.0f);
		cliprect.right  = (std::min)(cliprect.right,  (float)viewDimensions);
		cliprect.bottom = (std::min)(cliprect.bottom, (float)viewDimensions);

		constexpr int gridSize = 12;
		constexpr int gridBoarder = 2;
		constexpr int largeGridRatio = 5;
		constexpr int totalGrids = viewDimensions / gridSize - 2 * gridBoarder;

		int startX = static_cast<int>(cliprect.left) / gridSize;
		startX = (std::max)(startX, gridBoarder);
		startX = startX * gridSize;

		int startY = static_cast<int>(cliprect.top) / gridSize;
		startY = (std::max)(startY, gridBoarder);
		startY = startY * gridSize;

		int endX = (static_cast<int>(cliprect.right) + gridSize) / gridSize;
		endX = (std::min)(endX, totalGrids + gridBoarder);
		endX = endX * gridSize + 1;

		int endY = (static_cast<int>(cliprect.bottom) + gridSize) / gridSize;
		endY = (std::min)(endY, totalGrids + gridBoarder);
		endY = endY * gridSize + 1;

		// vertical lines.
		int thickLineCounter = ((startX + gridSize * (largeGridRatio - gridBoarder)) / gridSize) % largeGridRatio;
		const float y1 = startY + 0.5f;
		const float y2 = endY   - 0.5f;
		for (int x = startX; x < endX; x += gridSize)
		{
			const auto xo = snap.snapX(static_cast<float>(x));

			if (++thickLineCounter == largeGridRatio)
			{
				thickLineCounter = 0;
				const auto xsnapped = xo + thickLine.center_offset;
				g.drawLine({ xsnapped, y1 }, { xsnapped, y2 }, brush, thickLine.width);
			}
			else
			{
				if (!drawFinegrid)
					continue;
				const auto xsnapped = xo + thinLine.center_offset;
				g.drawLine({ xsnapped, y1 }, { xsnapped, y2 }, brush, thinLine.width);
			}
		}

		// horizontal lines.
		{
			thickLineCounter = ((startY + gridSize * (largeGridRatio - gridBoarder)) / gridSize) % largeGridRatio;
			const float x1 = startX + 0.5f;
			const float x2 = endX   - 0.5f;

			for (int y = startY; y < endY; y += gridSize)
			{
				const auto yo = snap.snapY(static_cast<float>(y));

				if (++thickLineCounter == largeGridRatio)
				{
					thickLineCounter = 0;
					const auto ysnapped = yo + thickLine.center_offset;
					g.drawLine({ x1, ysnapped }, { x2, ysnapped }, brush, thickLine.width);
				}
				else
				{
					if (!drawFinegrid)
						continue;
					const auto ysnapped = yo + thinLine.center_offset;
					g.drawLine({ x1, ysnapped }, { x2, ysnapped }, brush, thinLine.width);
				}
			}
		}

		// outline entire grid to clean up 4 corners.
		g.drawRectangle(
			gmpi::drawing::Rect{
				gridSize * 2 - 0.5f, gridSize * 2 - 0.5f,
				(float)viewDimensions - gridSize * 2 - 0.5f, (float)viewDimensions - gridSize * 2 - 0.5f
			}
			, brush
			, thickLine.width
		);
	}

	// dragStartPoint is the center of the pin we are dragging from, mousePoint is where the mouse is (usually very near)
	int32_t ViewBase::StartCableDrag(CableType type, IViewChild* fromModule, int fromPin, gmpi::drawing::Point dragStartPoint, gmpi::drawing::Point mousePoint)
	{
		auto fromPoint = dragStartPoint;

		auto cable = createCable(type, fromModule->getModuleHandle(), fromPin);

		cable->from_ = dragStartPoint;
		cable->to_ = mousePoint;

		cable->startDrag(1, mousePoint);

		assert(!isIteratingChildren);
		children.push_back(std::unique_ptr<IViewChild>(cable));

		int32_t flags = gmpi_gui_api::GG_POINTER_FLAG_NEW | gmpi_gui_api::GG_POINTER_FLAG_INCONTACT | gmpi_gui_api::GG_POINTER_FLAG_PRIMARY | gmpi_gui_api::GG_POINTER_FLAG_CONFIDENCE;
		flags |= gmpi_gui_api::GG_POINTER_FLAG_FIRSTBUTTON;

		setCapture(cable);
		autoScrollStart();

		return (int) gmpi::ReturnCode::Ok;
	}

	bool ViewBase::OnCableMove(ConnectorViewBase* dragline)
	{
		// 4x drawn size is maximum snap distance.
		constexpr float maxSnapRangeSquared = 4 * sharedGraphicResources_struct::plugDiameter * sharedGraphicResources_struct::plugDiameter; // 4x drawn size is maximum snap distance.
		float bestDistanceSquared = maxSnapRangeSquared;

		ModuleView* bestModule{};
		int bestPinIndex = 0;
		for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
			(*it)->OnCableDrag(dragline, dragline->dragPoint(), bestDistanceSquared, bestModule, bestPinIndex);

		if (!bestModule)
			return false;

		auto pinLocation = bestModule->getConnectionPoint(dragline->type, bestPinIndex);
		pinLocation = bestModule->parent->MapPointToView(this, pinLocation);

		// snap line to pin.
		if(dragline->draggingFromEnd == 0)
			dragline->from_ = pinLocation;
		else
			dragline->to_ = pinLocation;

		return true;
	}

	bool ViewBase::EndCableDrag(gmpi::drawing::Point point, ConnectorViewBase* dragline, int32_t keyFlags)
	{
		Presenter()->OnCommand(PresenterCommand::CancelPickupLine);

		// no <ESC> key don't. assert(mouseCaptureObject != dragline); // caller should have released capture.
		if (mouseCaptureObject == dragline)
			releaseCapture();

		// erase old line, important esp if drag was cancelled.
		const auto dragLineRect = dragline->getClipArea();
		ChildInvalidateRect(dragLineRect);

		if(dragline->type == CableType::StructureCable)
		{
			// which pin are we snapped to?
			// 4x drawn size is maximum snap distance.
			constexpr float maxSnapRangeSquared = 4 * sharedGraphicResources_struct::plugDiameter * sharedGraphicResources_struct::plugDiameter; // 4x drawn size is maximum snap distance.
			float bestDistanceSquared = maxSnapRangeSquared;

			ModuleView* bestModule{};
			int bestPinIndex = 0;
			for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
				(*it)->OnCableDrag(dragline, dragline->dragPoint(), bestDistanceSquared, bestModule, bestPinIndex);

/* just gets first compatible pin, not best.
			
			for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
			{
				if((*it)->EndCableDrag(point, dragline, keyFlags))
					return true; // connection made OK.
			}
*/
			if(bestModule && bestModule->EndCableDrag(dragline->dragPoint(), dragline, keyFlags))
				return true; // connection made OK.

			// unsuccessful, remove drag-line.
			RemoveChild(dragline); // WARNING children vector renewed, dragline no longer valid.
			return false;
		}
		else
		{
			const auto fromConnector = dragline->fmPin;
			const auto toConnector = dragline->toPin;

			gmpi::drawing::Point mousePos;
			int existingModuleHandle = -1;
			int existingModulePin = -1;

			if (dragline->draggingFromEnd == 0)
			{
				mousePos = dragline->from_;
				existingModuleHandle = toConnector.module;
				existingModulePin = toConnector.index;
			}
			else
			{
				mousePos = dragline->to_;
				existingModuleHandle = fromConnector.module;
				existingModulePin = fromConnector.index;
			}

			int newModuleHandle = -1;
			int newModulePin = -1;
			{
				constexpr float maxSnapRangeSquared = 4 * sharedGraphicResources_struct::plugDiameter * sharedGraphicResources_struct::plugDiameter; // 4x drawn size is maximum snap distance.
				float bestDistanceSquared = maxSnapRangeSquared;

				ModuleView* bestModule{};
				for(auto it = children.rbegin(); it != children.rend(); ++it) // iterate in reverse for correct Z-Order.
					(*it)->OnCableDrag(dragline, dragline->dragPoint(), bestDistanceSquared, bestModule, newModulePin);

				if(bestModule)
					newModuleHandle = bestModule->getModuleHandle();
			}

			const bool wasConnected = fromConnector.module != -1 && toConnector.module != -1;

			if (newModuleHandle == -1) // didn't hit any pin.
			{
				if (wasConnected)
				{
					// remove the cable from the model. The view will refresh automatically, deleting the dragline.
					Presenter()->RemovePatchCable(
						fromConnector.module,
						fromConnector.index,
						toConnector.module,
						toConnector.index
					);
				}
				else
				{
					RemoveChild(dragline); // WARNING children vector renewed, pointer no longer valid.
				}
				return false;
			}

			// we did hit, was it back in the original pin?
			bool droppedBackInPlace{};
			if (dragline->draggingFromEnd == 0)
				droppedBackInPlace = newModuleHandle == fromConnector.module && newModulePin == fromConnector.index;
			else
				droppedBackInPlace = newModuleHandle == toConnector.module && newModulePin == toConnector.index;

			if (droppedBackInPlace) // then nothing changes.
			{
				dragline->draggingFromEnd = -1;
				return true;
			}

			int colorIndex = 0;
			if (auto patchcable = dynamic_cast<PatchCableView*>(dragline); patchcable)
				colorIndex = patchcable->getColorIndex();

			if (wasConnected)
			{
				// remove the cable from the model. The view will refresh automatically, deleting the dragline.
				Presenter()->RemovePatchCable(
					fromConnector.module,
					fromConnector.index,
					toConnector.module,
					toConnector.index
				);
			}
			else
			{
				// attempt to add new line may or may not refresh view, remove dragline to avoid dead-line in view if it doesn't.
				RemoveChild(dragline); // WARNING children vector renewed, pointer no longer valid.
			}
			dragline = {};

			// brand new connection.
			Presenter()->AddPatchCable(existingModuleHandle, existingModulePin, newModuleHandle, newModulePin, colorIndex, droppedBackInPlace);
		}
		return true;
	}

	void ViewBase::UpdateCablesBounds()
	{
		// update cables
		for(auto& c : children)
		{
			if(auto l = dynamic_cast<ConnectorViewBase*>(c.get()); l)
				l->OnModuleMoved();
		}
	}

	void ViewBase::OnPatchCablesUpdate(RawView patchCablesRaw)
	{
		// Remove old lines.
		assert(!isIteratingChildren);
		for(auto it = children.begin(); it != children.end(); )
		{
			auto l = dynamic_cast<PatchCableView*>((*it).get());
			if(l)
			{
				//				_RPT2(_CRT_WARN, "Ers Cable %x -> %x\n", l->fmPin.module, l->toPin.module);
				if (mouseOverObject == (*it).get())
					mouseOverObject = {};

				it = children.erase(it);
				continue;
			}

			++it;
		}

		const auto firstNewLine = children.size();

		assert(!isIteratingChildren);

		SE2::PatchCables cableList(patchCablesRaw);
		for(auto& c : cableList.cables)
		{
			auto module1 = Presenter()->HandleToObject(c.fromUgHandle);
			auto module2 = Presenter()->HandleToObject(c.toUgHandle);

			// avoid creating pointless PatchCableViews when the patch points are not visible.
			if (module1 && module2)
				children.push_back(std::make_unique<PatchCableView>(this, c.fromUgHandle, c.fromUgPin, c.toUgHandle, c.toUgPin, c.colorIndex));
		}

		for(auto i = firstNewLine; i < children.size(); ++i)
		{
			gmpi::drawing::Size desiredMax(0, 0);
			children[i]->measure(gmpi::drawing::Size(100000, 100000), &desiredMax);
			children[i]->arrange(gmpi::drawing::Rect(0, 0, desiredMax.width, desiredMax.height));
		}

		// may need to differentiate cables added *after* view opened with normal measure/arrange so they don't get measured/arranged twice or too soon etc.
		invalidateRect();
	}

	void ViewBase::RemoveCables(ConnectorViewBase* cable)
	{
		for(auto& child : children)
		{
			if(child.get() == cable)
			{
				Presenter()->RemovePatchCable(cable->fmPin.module, cable->fmPin.index, cable->toPin.module, cable->toPin.index);
				break;
			}
		}
	}

	std::pair<ConnectorViewBase*, int> ViewBase::getTopCable(int32_t handle, int32_t pinIdx)
	{
		for(auto& child : children)
		{
			auto cable = dynamic_cast<ConnectorViewBase*>(child.get());
			if(!cable)
				continue;

			auto whichEnd = cable->isConnectedToWhichEnd(handle, pinIdx);
			if(whichEnd >= 0)
				return {cable, whichEnd};
		}
		return {nullptr, -1};
	}

	// remove one module without invalidating entire view.
	void ViewBase::RemoveModule(int32_t handle)
	{
		if (mouseOverObject && mouseOverObject->getModuleHandle() == handle)
			mouseOverObject = nullptr;

		if (frontMostHitObject && frontMostHitObject->getModuleHandle() == handle)
			frontMostHitObject = nullptr;

		assert(!isIteratingChildren);

		// Call preDelete on the module before erasing it (adorner's preDelete is a no-op).
		auto it = std::find_if(children.begin(), children.end(), [handle](const std::unique_ptr<IViewChild>& child) {
			return child->getModuleHandle() == handle;
		});

		if (it != children.end())
			(*it)->preDelete();

		// Erase the module AND any ResizeAdorner that shares the same handle, so the adorner
		// doesn't outlive the ModuleView* it holds (e.g. after containerize removes the module).
		children.erase(
			std::remove_if(children.begin(), children.end(), [handle](const std::unique_ptr<IViewChild>& child) {
				return child->getModuleHandle() == handle;
			}),
			children.end()
		);
	}

	void ViewBase::OnChangedChildHighlight(int phandle, int flags)
	{
		for(auto& m : children)
		{
			if(m->getModuleHandle() == phandle)
			{
				auto line = dynamic_cast<ConnectorViewBase*>(m.get());
				if(line)
					line->setHighlightFlags(flags);
				break;
			}
		}
	}

	void ViewBase::OnChildDspMessage(void* msg)
	{
		struct DspMsgInfo2
		{
			int id;
			int size;
			void* data;
			int handle;
		};

		const auto nfo = (DspMsgInfo2*)msg;

		if(auto m = Presenter()->HandleToObject(nfo->handle); m)
			m->receiveMessageFromAudio(msg);
	}

	void ViewBase::MoveToFront(IViewChild* child)
	{
		for(auto it = children.begin(); it != children.end(); ++it)
		{
			if (child == (*it).get())
			{
				auto c = std::move(*it);
				assert(!isIteratingChildren);
				it = children.erase(it);
				children.push_back(std::move(c));
				break;
			}
		}
	}

	void ViewBase::MoveToBack(IViewChild* child)
	{
		for(auto it = children.begin(); it != children.end(); ++it)
		{
			if (child == (*it).get())
			{
				assert(!isIteratingChildren);
				auto c = std::move(*it);
				it = children.erase(it);
				children.insert(children.begin(), std::move(c));
				break;
			}
		}
	}

	// Selected or dragged.
	void ViewBase::OnChangedChildSelected(int phandle, bool selected)
	{
		for(auto it = children.begin(); it != children.end(); ++it)
		{
			auto& m = *it;

			if(m->getModuleHandle() == phandle)
			{
				m->setSelected(selected);
				if(m->isVisable())
				{
					gmpi::drawing::Rect invalidRect;
					auto moduleview = dynamic_cast<ModuleView*>(m.get());
					if(selected && moduleview)
					{
						// Add resize adorner.
						std::unique_ptr<IViewChild> adorner = moduleview->createAdorner(this);

						gmpi::drawing::Size unused(0, 0);
						adorner->measure(gmpi::drawing::Size(0, 0), &unused); // provide for resizbility calc.
						invalidRect = adorner->getClipArea();
						assert(!isIteratingChildren);
						children.push_back(std::move(adorner));
					}
					else
					{
						invalidRect = m->getClipArea();
					}

					ChildInvalidateRect(invalidRect);

					// Avoid hitting Resize Adorner later in vector.
					if(selected)
						return;
				}

				if(!selected)
				{
					auto adorner = dynamic_cast<ResizeAdorner*>(m.get());
					if(adorner)
					{
//	needed?					auto r = m->getClipArea();
//						ChildInvalidateRect(&r);
                        
                        if (mouseOverObject == m.get())
                            mouseOverObject = {};
                        if (frontMostHitObject == m.get())
                            frontMostHitObject = {};

						assert(!isIteratingChildren);
						it = children.erase(it);

						return; // adorner should be last. no more to do.
					}
				}
			}
		}
	}

	void ViewBase::OnChangedChildPosition(int phandle, gmpi::drawing::Rect& newRect)
	{
		// Update module (and adorner position)
		bool needToUpdateCables = false;
		for(auto& m : children)
		{
			if(m->getModuleHandle() == phandle)
			{
				const auto originalRect = m->getLayoutRect();
				const gmpi::drawing::Size originalSize{ originalRect.right - originalRect.left, originalRect.bottom - originalRect.top };
				m->OnMoved(newRect);
				const auto movedRect = m->getLayoutRect();
				const gmpi::drawing::Size newSize{ movedRect.right - movedRect.left, movedRect.bottom - movedRect.top };

				// handle the case only of a container changing size becuase it's embedded sub-view changed siae (and we need to update any connected lines)
				needToUpdateCables |= originalSize != newSize;
			}
		}

		if(needToUpdateCables)
			UpdateCablesBounds();
	}

	void ViewBase::OnChangedChildNodes(int phandle, std::vector<gmpi::drawing::Point>& nodes)
	{
		for (auto& m : children)
		{
			if (m->getModuleHandle() == phandle)
			{
				m->OnNodesMoved(nodes);
			}
		}
	}

	// usefull for live reload of SEMs
	void ViewBase::Unload()
	{
		if(mouseCaptureObject || isDraggingModules)
			releaseCapture();

		// Clear out previous view.
			assert(!isIteratingChildren);
			mouseOverObject = nullptr;
			frontMostHitObject = nullptr;
			children.clear();
		parentSizeClients.clear(); // they were children
		children_monodirectional.clear();
		isDraggingModules = false;
		patchAutomatorWrapper_ = nullptr;

		// Detach from the drawing frame to prevent use-after-free
		// when DSP parameter updates arrive after the editor window is closed.
		// dialogHost included: frames are GMPI_REFCOUNT_NO_DELETE, so the shared_ptr
		// doesn't actually keep them alive, and getNativeWindowHandle reads it.
		drawingHost = {};
		inputHost = {};
		dialogHost = {};
	}

	void ViewBase::DragNewModule(const char* id)
	{
		if (id)
		{
			draggingNewModuleId = id;
			if (inputHost)
				inputHost->setCapture();
		}
		else // nullptr cancels drag
		{
			draggingNewModuleId.clear();
			if (inputHost)
				inputHost->releaseCapture();
			if (onDragNewModuleEnded)
				onDragNewModuleEnded();
		}
	}

	void ViewBase::Refresh(Json::Value* context, std::map<int, SE2::ModuleView*>& guiObjectMap)
	{
		assert(guiObjectMap.empty());

		// Clear out previous view.
		assert(!isIteratingChildren);

		mouseOverObject = nullptr;
		frontMostHitObject = nullptr;
		isDraggingModules = false;
		patchAutomatorWrapper_ = nullptr;

		// The old views outlive the build: they are the image and font caches' last clients, and freeing them first emptied the caches, so every edit re-decoded every skin image.
		auto previousChildren = std::move(children);
		children.clear();
		parentSizeClients.clear(); // they were children; the rebuild re-registers

		if (mouseCaptureObject)
		{
			releaseCapture();
			mouseCaptureObject = {};
		}

#ifdef _DEBUG
//		debugInitializeCheck_ = false; // satisfy checks in base-class.
#endif

		//////////////////////////////////////////////

		BuildModules(context, guiObjectMap);
		BuildPatchCableNotifier(guiObjectMap);
		initializeGmpiModulePins(*context);
		ConnectModules(*context, guiObjectMap);

		initMonoDirectionalModules(guiObjectMap);

		// remainder should mimic standard GUI module initialization.
		Presenter()->InitializeGuiObjects();
		initialize();

		gmpi::drawing::Size avail(drawingBounds.right - drawingBounds.left, drawingBounds.bottom - drawingBounds.top); // relying on frame to have set size already.
		gmpi::drawing::Size desired;
		measure(&avail, &desired);
		arrange(&drawingBounds);

		previousChildren.clear(); // before any cable drag restarts: a dying cable stops auto-scroll

		invalidateRect();

		if(!(*context)["draggingLineFromMod"].isNull() && !(*context)["draggingLineFromPin"].isNull())
		{
			const auto draggingLineFromMod = (*context)["draggingLineFromMod"].asInt();
			const auto draggingLineFromPin = (*context)["draggingLineFromPin"].asInt();
			const auto draggingLineToMod = (*context)["draggingLineToMod"].asInt();
			const auto draggingLineToPin = (*context)["draggingLineToPin"].asInt();

			if(draggingLineFromMod > -1)
			{
				auto fromView = Presenter()->HandleToObject(draggingLineFromMod);
				auto dragStartPoint = fromView->getConnectionPoint(CableType::StructureCable, draggingLineFromPin);

				// this is only an estimate of where the mouse is. Over the pin that it picked up the cable from.
				auto toView = Presenter()->HandleToObject(draggingLineToMod);
				auto mousePoint = toView->getConnectionPoint(CableType::StructureCable, draggingLineToPin);

				StartCableDrag(
					CableType::StructureCable,
					fromView,
					draggingLineFromPin,
					dragStartPoint,
					mousePoint
				);
			}
		}
	}

#if 0 // TODO support this
	int32_t ViewBase::populateContextMenu(float x, float y, gmpi::api::IUnknown* contextMenuItemsSink)
	{
		Presenter()->NotDragging();

		GmpiSdk::ContextMenuHelper menu(contextMenuCallbacks, contextMenuItemsSink);

		// Add items for Presenter
		// Cut, Copy, Paste etc.
		menu.currentCallback =
			[this](int32_t idx)
			{
				return Presenter()->onContextMenu(idx);
			};

		auto moduleHandle = mouseOverObject ? mouseOverObject->getModuleHandle() : -1; // -1 = no module under mouse.
		Presenter()->populateContextMenu(&menu, { x, y }, moduleHandle);

		if (mouseOverObject)
		{
//			menu.populateFromObject(x, y, mouseOverObject);

			menu.currentCallback =
				[this](int32_t idx)
				{
					return mouseOverObject->vc_onContextMenu(idx);
				};

			mouseOverObject->populateContextMenu(x, y, &menu);

		}
		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ViewBase::onContextMenu(int32_t idx)
	{
		return static_cast<gmpi::ReturnCode>(GmpiSdk::ContextMenuHelper::onContextMenu(contextMenuCallbacks, idx));
	}
#endif

	/*
	isArranging - Enables 3 pixel resize tolerance to cope with font size variation between GDI and DirectWrite. Not needed when user is dragging stuff.
	*/
	void ViewBase::OnChildResize(IViewChild* m)
	{
		if (m->isVisable() && dynamic_cast<ConnectorViewBase*>(m) == nullptr)
		{
			gmpi::drawing::Size savedSize(getWidth(m->getLayoutRect()), getHeight(m->getLayoutRect()));
			gmpi::drawing::Size desired;
			gmpi::drawing::Size actualSize;
			bool changedSize = false;
			/*
							if (debug)
							{
								_RPT4(_CRT_WARN, "savedSize r[ %f %f %f %f]\n", m->getBounds().left, m->getBounds().top, m->getBounds().left + m->getBounds().getWidth(), m->getBounds().top + m->getBounds().getHeight());
							}
			*/
			// Detect brand-new objects that haven't had size calculated yet.
			if (savedSize.width == 0 && savedSize.height == 0)
			{
				const float defaultDimensions = 100;
				gmpi::drawing::Size defaultSize(defaultDimensions, defaultDimensions);
				m->measure(defaultSize, &desired);
				actualSize = desired;
				// stick with integer sizes for compatibility.
				actualSize.height = ceilf(actualSize.height);
				actualSize.width = ceilf(actualSize.width);
				changedSize = true;
			}
			else
			{
#ifdef _DEBUG
				desired.width = std::numeric_limits<float>::quiet_NaN();
#endif

				m->measure(savedSize, &desired);

#ifdef _DEBUG
				assert(!std::isnan(desired.width)); // object does not implement measure()!
#endif
				/*
				if (debug)
				{
					_RPT2(_CRT_WARN, "desired s[ %f %f]\n", desired.width, desired.height);
				}
*/
// Font variations cause Slider to report different desired size.
// However resizing it causes alignment errors on Panel. It shifts left or right.
// Avoid resizing unless module clearly needs a different size. Structure view always sizes to fit (else plugs end up with wrapped text)
				float tolerence = getViewType() == CF_PANEL_VIEW ? 3.0f : 0.0f;
				if (isArranged || (fabsf(desired.width - savedSize.width) > tolerence || fabsf(desired.height - savedSize.height) > tolerence))
				{
					actualSize = desired;
					// stick with integer sizes for compatibility.
					actualSize.height = ceilf(actualSize.height);
					actualSize.width = ceilf(actualSize.width);
					changedSize = true;
				}
				else
				{
					// Used save size from project, even if it varies a little.
					actualSize = savedSize;
				}
			}

			if (changedSize)
			{
				gmpi::drawing::Rect newRect(m->getLayoutRect().left, m->getLayoutRect().top, m->getLayoutRect().left + actualSize.width, m->getLayoutRect().top + actualSize.height);
				m->OnMoved(newRect);
			}
		}
	}
	gmpi::ReturnCode ViewBase::measure(const gmpi::drawing::Size* availableSize, gmpi::drawing::Size* returnDesiredSize)
	{
		childrenDirty = true;
		processUnidirectionalModules(); // ensure images have loaded, otherwise measure will be immediatly invalidated.

		gmpi::drawing::Size veryLarge(10000, 10000);
		gmpi::drawing::Size notused;

		for (auto& c : children)
			c->measure(veryLarge, &notused);

		if(!parentSizeClients.empty()) // not working
			*returnDesiredSize = *availableSize;

		return gmpi::ReturnCode::Ok;
	}

	gmpi::ReturnCode ViewBase::arrange(const gmpi::drawing::Rect* finalRect)
	{
		drawingBounds = *finalRect;

		// support for Cadmium-style parent-size notification.
		const auto size = sizeForParentSizeClients(*finalRect);
		for(auto client : parentSizeClients)
			client->onParentSize(size.width, size.height);

		// Modules first, then lines (which rely on module position being finalized).
		for (auto& m : children)
		{
			if (m->isVisable() && dynamic_cast<ConnectorViewBase*>(m.get()) == nullptr)
			{
				auto layoutRect = m->getLayoutRect();
				gmpi::drawing::Size savedSize(getWidth(layoutRect), getHeight(layoutRect));
				gmpi::drawing::Size desired;
				gmpi::drawing::Size actualSize;
				bool changedSize = false;
				bool centeredFromIsNull = false;
				// Detect brand-new objects that haven't had size calculated yet.
				if (savedSize.width == 0 && savedSize.height == 0)
				{
					const float defaultDimensions = 100;
					gmpi::drawing::Size defaultSize(defaultDimensions, defaultDimensions);
					m->measure(defaultSize, &desired);
					actualSize = desired;
					// stick with integer sizes for compatibility.
					actualSize.height = ceilf(actualSize.height);
					actualSize.width = ceilf(actualSize.width);

					// when Containerizing object on the struct view, the panel view will default to top-left, center it on canvas instead.
					if(isNull(layoutRect))
					{
						// bounds_ (loaded from a JSON snapshot) may be stale
						// relative to the data model — e.g. the user has
						// already moved this module on the panel and the
						// snapshot was taken before. Check the persisted rect
						// first; only center if it's also null.
						const auto persistedRect = Presenter()->GetModuleRect(m->getModuleHandle());
						if (isNull(persistedRect))
						{
							// Use this view's current visible center (TopView pan position)
							// so an insert on Structure shows up at the visible center of
							// Panel when Panel later opens — and vice versa. Falls back to
							// the absolute canvas midpoint for plain ViewBase (no pan/zoom).
							const auto insertCenter = getCenter();
							layoutRect.left = insertCenter.x - actualSize.width / 2;
							layoutRect.top = insertCenter.y - actualSize.height / 2;
							centeredFromIsNull = true;
						}
						else
						{
							// Persisted rect is already correct — no need to
							// resize via ResizeModule. Sync savedSize to
							// actualSize so the post-arrange delta is zero,
							// otherwise ResizeModule(2,2, actualSize - 0)
							// would grow the persisted rect.
							layoutRect = persistedRect;
							actualSize.width  = layoutRect.right  - layoutRect.left;
							actualSize.height = layoutRect.bottom - layoutRect.top;
							savedSize = actualSize;
						}
					}

					layoutRect.right = layoutRect.left + actualSize.width;
					layoutRect.bottom = layoutRect.top + actualSize.height;

					changedSize = true;
				}
				else
				{
#ifdef _DEBUG
					desired.width = std::numeric_limits<float>::quiet_NaN();
#endif

					m->measure(savedSize, &desired);

#ifdef _DEBUG
					assert(!std::isnan(desired.width)); // object does not implement measure()!
#endif
					/*
					if (debug)
					{
						_RPT2(_CRT_WARN, "desired s[ %f %f]\n", desired.width, desired.height);
					}
*/
// Font variations and dynamic effects (e.g. shadow inflation) make
// measure() report a slightly different desired size from one call to
// the next. Honoring those tiny differences would (a) cause Slider to
// shift left/right between opens, and (b) cause Button-style modules
// with shadow padding to grow by a pixel each open as ceilf rounds the
// measurement upward. Only resize when the difference exceeds a
// tolerance — preserving the user's saved size across re-opens.
					float tolerence = getViewType() == CF_PANEL_VIEW ? 3.0f : 0.0f;
					if (fabsf(desired.width - savedSize.width) > tolerence || fabsf(desired.height - savedSize.height) > tolerence)
					{
						actualSize = desired;
						// stick with integer sizes for compatibility.
						actualSize.height = ceilf(actualSize.height);
						actualSize.width = ceilf(actualSize.width);
						changedSize = true;
					}
					else
					{
						// Use saved size from project, even if it varies a little.
						actualSize = savedSize;
					}
				}

				// Note, due to font width differences, this may result in different size/layout than original GDI graphics. e..g knobs shifting.
/* currently not used, also adorner could figure this out by itself
				gmpi::drawing::Size desiredMax(0, 0);
				m->measure(gmpi::drawing::Size(10000, 10000), &desiredMax);

				m->isResizableX = desired.width != desiredMax.width;
				m->isResizableY = desired.height != desiredMax.height;
*/
/*
				if (debug)
				{
					_RPT4(_CRT_WARN, "arrange r[ %f %f %f %f]\n", m->getBounds().left, m->getBounds().top, m->getBounds().left + actualSize.width, m->getBounds().top + actualSize.height);
				}
*/
				m->arrange(gmpi::drawing::Rect(layoutRect.left, layoutRect.top, layoutRect.left + actualSize.width, layoutRect.top + actualSize.height));

				// Typically only when new object inserted.
				if (changedSize)
				{
					if (centeredFromIsNull)
					{
						// Persist the absolute target rect. SetModuleRect calls
						// setViewObRect directly, bypassing ResizeModule's
						// drag-node-relative delta semantics — those compounded
						// badly when the persisted rect had drifted from
						// bounds_/JSON across view re-opens.
						Presenter()->SetModuleRect(m->getModuleHandle(),
							gmpi::drawing::Rect(layoutRect.left, layoutRect.top,
								layoutRect.right, layoutRect.bottom));
					}
					else
					{
						Presenter()->ResizeModule(m->getModuleHandle(), 2, 2, actualSize - savedSize);
					}
				}
			}
		}

		for (auto& m : children)
		{
			if (dynamic_cast<ConnectorViewBase*>(m.get()))
				m->arrange(gmpi::drawing::Rect(0, 0, 10, 10));
		}

		isArranged = true;
		traceSpecsDirty = true;

		return gmpi::ReturnCode::Ok;
	}

	void ViewBase::updateTraceSpecs()
	{
		traceSpecsDirty = false;

		// Only the top view pairs, over every nested sub-view at once: a source in a
		// container sits over a sink in the enclosing view (or the other way round),
		// and the two are never children of the same view. A sub-view's flag was
		// forwarded here by SubView::invalidateTraceSpecs, so nothing is missed.
		if (dynamic_cast<SubView*>(this))
			return;

		// Every module's plugin origin and size in THIS view's document space (the
		// space before this view's own pan/zoom), accumulated down through each
		// sub-view's pan and its container's position -- the same chain as
		// SubView::GetTransformToTopView, minus the top view's transform.
		struct Found
		{
			ModuleView* view;
			gmpi::drawing::Rect rect; // the plugin's graphics area, in document space
			gmpi::shared_ptr<synthedit::ITraceSource> source;
			gmpi::shared_ptr<synthedit::ITraceSink> sink;
		};
		std::vector<Found> found;

		const std::function<void(ViewBase*, const gmpi::drawing::Matrix3x2&)> gather =
			[&](ViewBase* view, const gmpi::drawing::Matrix3x2& toDoc)
		{
			for (auto& c : view->children)
			{
				auto m = dynamic_cast<ModuleView*>(c.get());
				if (!m)
					continue;

				// Module-local -> this view's child space -> document.
				const auto moduleToDoc = gmpi::drawing::makeTranslation(m->bounds_.left, m->bounds_.top) * toDoc;

				if (auto sub = dynamic_cast<SubView*>(m->subView.get()); sub && sub->isShown())
				{
					// Child-local * pan -> container plugin-local, + pluginGraphicsPos -> module-local.
					const auto childToDoc = sub->viewTransform
						* gmpi::drawing::makeTranslation(m->pluginGraphicsPos.left, m->pluginGraphicsPos.top)
						* moduleToDoc;
					gather(sub, childToDoc);
					continue;
				}

				if (!m->pluginGraphics_GMPI)
					continue;

				Found f{ m, transformRect(moduleToDoc, m->pluginGraphicsPos) };
				m->pluginGraphics_GMPI->queryInterface(&synthedit::ITraceSource::guid, f.source.put_void());
				m->pluginGraphics_GMPI->queryInterface(&synthedit::ITraceSink::guid, f.sink.put_void());
				if (f.source || f.sink)
					found.push_back(std::move(f));
			}
		};
		gather(this, gmpi::drawing::Matrix3x2{});

		for (auto& s : found)
		{
			if (!s.sink)
				continue;

			// A source belongs to the sink its centre is over. Both rects are in
			// document space, so the offset is a plain subtraction.
			const auto& sinkRect = s.rect;

			std::vector<std::string> specs;
			std::vector<synthedit::TraceSpecEntry> entries;
			for (auto& o : found)
			{
				if (!o.source || o.view == s.view)
					continue;

				const auto& r = o.rect;
				if (!pointInRect({ (r.left + r.right) * 0.5f, (r.top + r.bottom) * 0.5f }, sinkRect))
					continue;

				gmpi::ReturnString spec;
				if (o.source->getTraceSpec(&spec) != gmpi::ReturnCode::Ok || spec.cppString.empty())
					continue;

				specs.push_back(std::move(spec.cppString));
				entries.push_back({ nullptr, r.left - sinkRect.left, r.top - sinkRect.top });
			}

			// Pointers only once `specs` has stopped growing.
			for (size_t i = 0; i < entries.size(); ++i)
				entries[i].spec = specs[i].c_str();

			s.sink->setTraceSpecs(entries.data(), static_cast<int32_t>(entries.size()));
		}
	}

	void ViewBase::OnPatchCablesVisibilityUpdate()
	{
		for (auto& o : children)
		{
			auto l = dynamic_cast<PatchCableView*>(o.get());
			if (l)
			{
				l->OnVisibilityUpdate();
			}
		}
	}

	void ViewBase::preGraphicsRedraw()
	{
		// Get any meter updates from DSP. ( See also CSynthEditAppBase::OnTimer() )
		Presenter()->GetPatchManager()->serviceGuiQueue();

		processUnidirectionalModules();
	}

	void ViewBase::markDirtyChild(IViewChild* child)
	{
		child->setDirty();
		childrenDirty = true;
	}

	/// //////////////////////////////////////////////////////////////////////////////////////////////////
	struct FeedbackTraceUi
	{
		std::list< std::pair<feedbackPinUi, feedbackPinUi> > feedbackConnectors;
		int reason_;

		FeedbackTraceUi(int reason) : reason_(reason) {}
		void AddLine(ModuleView* modA, ModuleView* modB, int pinA, int pinB)
		{
			feedbackConnectors.emplace_back(feedbackPinUi{ modA->getModuleHandle(), pinA, modA->name }, feedbackPinUi{ modB->getModuleHandle(), pinB, modB->name });
		}

		void DebugDump() {}
	};

	FeedbackTraceUi* CalcSortOrder3(ModuleView* mod, int& maxSortOrderGlobal)
	{
		if (mod->SortOrder >= 0) // Skip sorted modules.
			return {};

		mod->SortOrder = -2; // prevent recursion back to this.

		for (auto& c : mod->connections_)
		{
			const auto pinId = c.first;
			const bool isInput = std::find(mod->inputPinIds.begin(), mod->inputPinIds.end(), pinId) != mod->inputPinIds.end();
			if (!isInput)
				continue; // skip output pins.

			auto from = c.second.otherModule_;
			const int order = from->SortOrder;
			if (order == -2) // Found an feedback path, report it.
			{
				mod->SortOrder = -1; // Allow this to be re-sorted after feedback (potentially) compensated.
				auto e = new FeedbackTraceUi(0);// SE_FEEDBACK_PATH);
				e->AddLine(from, mod, c.second.otherModulePinIndex_, pinId);
				return e;
			}

			if (order == -1) // Found an unsorted path, go up it.
			{
				auto e = CalcSortOrder3(from, maxSortOrderGlobal);

				if (e) // Upstream module encountered feedback.
				{
					mod->SortOrder = -1; // Allow this to be re-sorted after feedback (potentially) compensated.

					// If downstream module has feedback, add trace information.
					e->AddLine(from, mod, c.second.otherModulePinIndex_, pinId);

					//int32_t handle{};
					//mod->getHandle(handle);
					const auto handle = mod->getModuleHandle();

					if (e->feedbackConnectors.front().second.moduleHandle == handle) // only reconstruct feedback loop as far as nesc.
					{
#if defined( _DEBUG )
						e->DebugDump();
#endif
						throw e;
					}
					return e;
				}
			}
		}

	done:

		mod->SortOrder = ++maxSortOrderGlobal;

#if 0 // _DEBUG
		_RPTN(_CRT_WARN, " SortOrder: %3d  ", SortOrder2);
		DebugIdentify();
		_RPT0(_CRT_WARN, "\n");
#endif

		return {};
	}

	FeedbackTraceUi* SortOrderSetup3(std::vector<ModuleView*> children, int& maxSortOrderGlobal)
	{
		for (auto& ug : children)
		{
			if (ug->SortOrder != -1) // already sorted?
				continue;

			// skip intermediate modules, since we'll be sorting them from downstream anyhow.
			// this may include being sorted by an outer container later (i.e. not here).
			const bool hasOutputLines = !ug->connections_.empty();
			if (hasOutputLines)
				continue;

			// recurse upstream as far as possible, assigning sortorder
			auto e = CalcSortOrder3(ug, maxSortOrderGlobal);

			if (e)
			{
#if defined( _DEBUG )
				e->DebugDump();
#endif

				return e;
			}
		}

		// Rare case. when patch consists only of modules feeding back into each other (no 'downstream' module at all)
		for (auto& ug : children)
		{
			if (ug->SortOrder != -1) // already sorted?
				continue;

			// recurse upstream as far as possible, assigning sortorder
			auto e = CalcSortOrder3(ug, maxSortOrderGlobal);

			if (e)
			{
#if defined( _DEBUG )
				e->DebugDump();
#endif

				return e;
			}
		}

		return {};
	}

	void ViewBase::initMonoDirectionalModules(std::map<int, SE2::ModuleView*>& guiObjectMap)
	{
		Presenter()->ClearFeedbackHighlights();

		children_monodirectional.clear();

		// pull out all mono-directional modules.
		for (auto& m : guiObjectMap)
		{
			auto module = m.second;
			if (module->isMonoDirectional())
			{
				children_monodirectional.push_back(dynamic_cast<ModuleView*>(module));
			}
		}

		int maxSortOrderGlobal = -1;
		auto e = SortOrderSetup3(children_monodirectional, maxSortOrderGlobal);

		if (e)
		{
			_RPT0(_CRT_WARN, "ERROR: Feedback loop detected in module graph.\n");
			Presenter()->HighlightFeedback(e->feedbackConnectors);
		}

		std::sort(children_monodirectional.begin(), children_monodirectional.end(), [](const auto& a, const auto& b)
			{
				return a->SortOrder < b->SortOrder;
			});

#if 0 //def _DEBUG
		for (auto& ug : children_monodirectional)
		{
			_RPTN(_CRT_WARN, "%3d : %s\n", ug->SortOrder, ug->name.c_str());
		}
#endif
	}

	void ViewBase::processUnidirectionalModules()
	{
		if (!childrenDirty)
			return;

		childrenDirty = false;

		for (auto& m : children_monodirectional)
		{
			if (m->getDirty())
				m->process();
		}
	}

	int32_t ViewBase::OnKeyPress(wchar_t c) // SDK3 version, forward to new version.
	{
		return static_cast<int32_t>(onKeyPress(c));
	}

	gmpi::ReturnCode ViewBase::getDrawingFactory(gmpi::api::IUnknown** returnFactory)
	{
		if (!drawingHost)
			return gmpi::ReturnCode::NoSupport;

		return drawingHost->getDrawingFactory(returnFactory);
	}

	gmpi::ReturnCode ViewBase::onKey(int32_t key, gmpi::drawing::Point* pointerPosOrNull)
	{
		switch (key)
		{
		case 0x25: // left
		case 0x27: // right
		case 0x26: // up
		case 0x28: // down
			break;

		default:
			Presenter()->NotDragging();
			break;
		}

		switch (key)
		{
		case 0x25: // left
			Presenter()->DragSelection({ -1, 0 });
			break;

		case 0x27: // right
			Presenter()->DragSelection({ 1, 0 });
			break;

		case 0x26: // up
			Presenter()->DragSelection({ 0, -1 });
			break;

		case 0x28: // down
			Presenter()->DragSelection({ 0, 1 });
			break;

		case 0x1B: // <ESC> to cancel cable or module drag
			if (auto cable = dynamic_cast<SE2::ConnectorViewBase*>(mouseCaptureObject); cable)
			{
				autoScrollStop();
				EndCableDrag({ -10000, -10000 }, cable, 0);
				return gmpi::ReturnCode::Handled;
			}
			else if (!draggingNewModuleId.empty())
			{
				DragNewModule(nullptr);
				return gmpi::ReturnCode::Handled;
			}
			break;

		// TIDE BACKLOG E57 -- delete the selection.
		//
		// THREE codes, because three producers reach here and all three were
		// observed arriving: macOS sends 0x08 for the key labelled "delete" and
		// 0x7F for fn+delete; the mac backend maps NSDeleteFunctionKey (a PC
		// keyboard's forward-delete) to 0x2E; and SynthEdit's own HostedView
		// translates VK_DELETE to 0x7F before passing it down.
		//
		// Unhandled when the presenter declines -- a locked panel -- so the key is
		// not silently swallowed and the system can still beep for it.
		case 0x08: // backspace, the macOS "delete" key
		case 0x2E: // VK_DELETE
		case 0x7F: // forward delete
			if (Presenter()->DeleteSelection())
				return gmpi::ReturnCode::Handled;
			break;

		// CLIPBOARD SHORTCUTS.
		//
		// Ctrl+letter arrives here already encoded as an ASCII control code --
		// TranslateMessage turns Ctrl+A..Ctrl+Z into WM_CHAR 0x01..0x1A -- so unlike
		// Delete (not a character key, and therefore needing its own WM_KEYDOWN entry
		// in the frame) these need no host-side change at all. The control code also
		// carries the Ctrl state implicitly, which matters because onKeyPress() hands
		// us a bare wchar_t with no modifier flags.
		//
		// Paste goes to the command's default position, matching the Edit menu's
		// Paste (ID_EDIT_PASTE). The context menu's "paste here" is the variant that
		// drops the clipboard at the mouse (POPUP_MENU_PASTE) -- deliberately not
		// what a keyboard shortcut does, since the pointer may be anywhere.
		case 0x18: // Ctrl+X
			Presenter()->OnCommand(PresenterCommand::Cut);
			return gmpi::ReturnCode::Handled;

		case 0x03: // Ctrl+C
			Presenter()->OnCommand(PresenterCommand::Copy);
			return gmpi::ReturnCode::Handled;

		case 0x16: // Ctrl+V
			Presenter()->OnCommand(PresenterCommand::Paste);
			return gmpi::ReturnCode::Handled;

		case 0x01: // Ctrl+A -- select all
			Presenter()->OnCommand(PresenterCommand::SelectAll);
			return gmpi::ReturnCode::Handled;

		case 0x1A: // Ctrl+Z -- undo
			Presenter()->OnCommand(PresenterCommand::Undo);
			return gmpi::ReturnCode::Handled;

		case 0x19: // Ctrl+Y -- redo
			Presenter()->OnCommand(PresenterCommand::Redo);
			return gmpi::ReturnCode::Handled;

		// Ctrl+Shift+Z is deliberately absent: Shift does not alter the control
		// code, so it arrives as 0x1A and is indistinguishable from plain Ctrl+Z.
		// Telling them apart needs modifier flags, which onKeyPress() does not carry.

		case 0x04: // Ctrl+D -- attach the debugger (CPU meter) to the selection
			Presenter()->OnCommand(PresenterCommand::Debug);
			return gmpi::ReturnCode::Handled;

		case 'n': // new module picker
		case 'N':
			//if (pointerPosOrNull)
			//{
			//	if (DoModulePicker(*pointerPosOrNull))
			//		return gmpi::ReturnCode::Handled;
			//}
			break;

		default:
			break;
		}

		return gmpi::ReturnCode::Unhandled;
	}

	bool ViewBase::DoModulePicker(gmpi::drawing::Point currentPointerPos)
	{
		if(modulePicker)
			return false;

		modulePicker = Presenter()->createModulePicker(this);

		if (!modulePicker) // only in edit mode
			return false;

		assert(!isIteratingChildren);
		children.push_back(std::unique_ptr<IViewChild>(modulePicker));

		gmpi::drawing::Size desiredMax{};
		modulePicker->measure(gmpi::drawing::Size(100, 80), &desiredMax);
		modulePicker->arrange(gmpi::drawing::Rect(currentPointerPos.x, currentPointerPos.y, currentPointerPos.x + desiredMax.width, currentPointerPos.y + desiredMax.height));

//		modulePicker->init();

		const auto invalidRect = modulePicker->getClipArea();
		ChildInvalidateRect(invalidRect);
		return true;
	}

	void ViewBase::DismissModulePicker()
	{
		const auto invalidRect = modulePicker->getClipArea();
		RemoveChild(modulePicker);
		modulePicker = nullptr;
		ChildInvalidateRect(invalidRect);
	}

	IViewChild* ViewBase::Find(gmpi::drawing::Point& p)
	{
		for (auto it = children.rbegin(); it != children.rend(); ++it)
		{
			auto m = (*it).get();
			if (m)
			{
				auto b = m->getLayoutRect();
				if (p.y < b.bottom && p.y >= b.top && p.x < b.right && p.x >= b.left)
				{
					return m;
				}
			}
		}

		return nullptr;
	}

gmpi::ReturnCode ViewBase::setHost(gmpi::api::IUnknown* phost)
{
	const auto r = gmpi::editor::PluginEditor::setHost(phost);

	// Severing only -- see the declaration for why, and why not both directions.
	if (!phost)
	{
		for (auto& child : children)
		{
			auto* moduleView = dynamic_cast<ModuleView*>(child.get());
			if (!moduleView || !moduleView->subView)
				continue;

			// Recurses: a container inside a container copied the host down again.
			if (auto* sub = dynamic_cast<ViewBase*>(moduleView->subView.get()); sub)
				sub->setHost(nullptr);
		}
	}

	return r;
}

void ViewBase::registerParentSizeClient(synthedit::IParentSizeClient* client)
{
	parentSizeClients.push_back(client);
}

}// namespace
