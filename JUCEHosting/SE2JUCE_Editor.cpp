/*
  ==============================================================================

    This file contains the basic framework code for a JUCE plugin editor.

  ==============================================================================
*/

#include "SE2JUCE_Editor.h"
#include "SE2JUCE_Processor.h"
#include "SE2JUCE_Controller.h"
#include "../HostControls.h"

#ifdef _WIN32
#include <Windowsx.h>
#else

// without including objective-C headers, we need to create an NSView.
// forward declare function here to return the view, using void* as return type.
void* createNativeView(class IGuiHost2* controller, int width, int height);
void onCloseNativeView(void* ptr);

#endif

#include "../se_sdk3_hosting/JsonDocPresenter.h"
#include "../se_sdk3_hosting/ContainerView.h"

//==============================================================================
SynthEditEditor::SynthEditEditor (SE2JUCE_Processor& p, SeJuceController& pcontroller)
    : AudioProcessorEditor (&p)
    , controller(pcontroller)
{
    // Make sure that before the constructor has finished, you've set the
    // editor's size to whatever you need it to be.
    addAndMakeVisible(drawingframe);

	Json::Value document_json;
	{
		Json::Reader reader;
		reader.parse(BundleInfo::instance()->getResource("gui.se.json"), document_json);
	}

	auto& gui_json = document_json["gui"];

	baseWidth  = gui_json["width"].asInt();
	baseHeight = gui_json["height"].asInt();

	float uiScale = 1.0f;
	if (auto* param = controller.getHostParameter(HC_PLUGIN_UI_SCALE))
	{
		auto rawValue = param->getValueRaw(gmpi::MP_FT_VALUE, 0);
		uiScale = (float)rawValue;
	}
	setScaledSize(uiScale);

	// Runtime resize: when HC_PLUGIN_UI_SCALE changes, rescale the JUCE editor.
	// JUCE bridges setSize() to the host (VST3 / AU) internally.
	controller.onPluginUIScaleChanged = [this](float newScale) {
		setScaledSize(newScale);
	};
}

// Sizes the editor to the panel as it is drawn at this UI scale.
void SynthEditEditor::setScaledSize(float uiScale)
{
	float drawnScale = uiScale;

#ifdef _WIN32
	drawingframe.pluginUIScale = uiScale;

	// The view snaps its zoom to whole pixels, so at some scales it draws the panel a little bigger or smaller than asked.
	// An editor of any other size has its edges cropped, or a gap around them.
	drawnScale *= SE2::TopView::snapZoom(1.0f, drawingframe.getRasterizationScale());
#endif

	setSize(juce::roundToInt(baseWidth * drawnScale), juce::roundToInt(baseHeight * drawnScale));
}

SynthEditEditor::~SynthEditEditor()
{
	// Detach callback before we go away.
	controller.onPluginUIScaleChanged = nullptr;
}

void SynthEditEditor::parentHierarchyChanged()
{
	// this is an opportunity to detect when parent window is available for the first time.
	const auto r = getBounds();

#ifdef _WIN32
	auto parentHwnd = (HWND)getWindowHandle();
	if (parentHwnd && !drawingframe.getHWND())
	{
		HDC hdc = ::GetDC(parentHwnd);
		const int dpi = GetDeviceCaps(hdc, LOGPIXELSX);
		::ReleaseDC(parentHwnd, hdc);

		const gmpi::drawing::SizeL overrideSize{ (r.getWidth() * dpi) / 96, (r.getHeight() * dpi) / 96 };

		drawingframe.open(
			parentHwnd,
			(const gmpi::drawing::SizeL*) &overrideSize
		);

		auto presenter = new JsonDocPresenter(dynamic_cast<IGuiHost2*>(&controller));

		{
			// The view is sized in DIPs - the size the JSON declares - while open() above got
			// physical pixels. The frame's rasterization scale (DPI * pluginUIScale) bridges the
			// two. Same split as se_vst3's SEVSTGUIEditorWin, the other plugin-side editor.
			const gmpi::drawing::Size viewSize{ static_cast<float>(baseWidth), static_cast<float>(baseHeight) };

			auto cv = new SE2::ContainerViewPanel(viewSize);
			cv->setCenter({ 0.5f * viewSize.width, 0.5f * viewSize.height }); // center scrolling. needed for plugin but screws with editor.

			// take ownership, so its refcount gets released correctly.
			gmpi::shared_ptr<gmpi::api::IDrawingClient> gfx;
			gfx.attach(cv);

			drawingframe.attachClient(gfx);

			cv->setDocument(presenter);
		}

		presenter->RefreshView();
	}
#else
	if (!drawingframe.getView())
	{
		drawingframe.open(&controller, r.getWidth(), r.getHeight());
	}
#endif
}

//==============================================================================
void SynthEditEditor::paint (juce::Graphics& g)
{
}

void SynthEditEditor::resized()
{
	drawingframe.setBounds(getLocalBounds());
}

#ifdef _WIN32

#if 0
LRESULT CALLBACK DrawingFrameWindowProc(HWND hwnd,
	UINT message,
	WPARAM wParam,
	LPARAM lParam)
{
	auto drawingFrame = (JuceDrawingFrame*)(LONG_PTR)GetWindowLongPtr(hwnd, GWLP_USERDATA);
	if (drawingFrame)
	{
		return drawingFrame->WindowProc(hwnd, message, wParam, lParam);
	}

	return DefWindowProc(hwnd, message, wParam, lParam);
}

// copied from MP_GetDllHandle
HMODULE local_GetDllHandle_randomshit()
{
    HMODULE hmodule = 0;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)&local_GetDllHandle_randomshit, &hmodule);
    return (HMODULE)hmodule;
}

bool registeredWindowClass = false;
WNDCLASS windowClass;
wchar_t gClassName[100];

void JuceDrawingFrame::open(void* pParentWnd, int width, int height)
{
	parentWnd = (HWND)pParentWnd;

	RECT r{0, 0, width ,height };
	/* while constructing editor, JUCE main window is a small fixed size, so no point querying it. easier to just pass in required size.
    GetClientRect(parentWnd, &r);
	*/

    if (!registeredWindowClass)
    {
        registeredWindowClass = true;
        OleInitialize(0);

        swprintf(gClassName, sizeof(gClassName) / sizeof(gClassName[0]), L"GMPIGUI%p", local_GetDllHandle_randomshit());

        windowClass.style = CS_GLOBALCLASS;// | CS_DBLCLKS;//|CS_OWNDC; // add Private-DC constant 

        windowClass.lpfnWndProc = DrawingFrameWindowProc;
        windowClass.cbClsExtra = 0;
        windowClass.cbWndExtra = 0;
        windowClass.hInstance = local_GetDllHandle_randomshit();
        windowClass.hIcon = 0;

        windowClass.hCursor = LoadCursor(NULL, IDC_ARROW);
#if DEBUG_DRAWING
        windowClass.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
#else
        windowClass.hbrBackground = 0;
#endif
        windowClass.lpszMenuName = 0;
        windowClass.lpszClassName = gClassName;
        RegisterClass(&windowClass);

        //		bSwapped_mouse_buttons = GetSystemMetrics(SM_SWAPBUTTON) > 0;
    }

    int style = WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS;// | WS_OVERLAPPEDWINDOW;
    int extended_style = 0;

    const auto windowHandle = CreateWindowEx(extended_style, gClassName, L"",
        style, 0, 0, r.right - r.left, r.bottom - r.top,
		(HWND)parentWnd, NULL, local_GetDllHandle_randomshit(), NULL);

    if (windowHandle)
    {
		setHWND(windowHandle);

        SetWindowLongPtr(windowHandle, GWLP_USERDATA, (__int3264)(LONG_PTR)this);
        //		RegisterDragDrop(windowHandle, new CDropTarget(this));

		CreateSwapPanel();

        initTooltip();

		startTimer(15); // 16.66 = 60Hz. 16ms timer seems to miss v-sync. Faster timers offer no improvement to framerate.
    }
}
#endif

#else

// macOS
void JuceDrawingFrame::open(class IGuiHost2* controller, int width, int height)
{
    auto nsView = createNativeView(controller, width, height); // !!!probly need to pass controller
    
    setView(nsView);
//    auto y = CFGetRetainCount(nsView);
}

JuceDrawingFrame::~JuceDrawingFrame()
{
    onCloseNativeView(getView());
}
#endif
