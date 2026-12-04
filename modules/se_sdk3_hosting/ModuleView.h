#pragma once

#include "./IViewChild.h"
#include <array>
#include <string>
#include <memory>
#include <unordered_map>
#include "mp_sdk_gui2.h"
#include "Extensions/EmbeddedFile.h"
#include "Extensions/PinCount.h"
#include "Extensions/ParentSize.h"
#include "Extensions/DrawsInParent.h"
#include "Extensions/Designer.h"

#include "Core/GmpiSdkCommon.h"
#include "Core/GmpiApiEditor.h"
#include "helpers/NativeUi.h"

#include "modules/se_sdk3_hosting/GmpiResourceManager.h"
#include "plug_description.h"
#include "RawView.h"

class Module_Info;
class cpu_accumulator;

namespace se
{
class GmpiToSDK3Factory;
}

namespace SE2
{
class IPresenter;
class IViewChild;
class Sdk3Helper;
}

class DECLSPEC_NOVTABLE ISubView : public gmpi::api::IUnknown
{
public:
	virtual void OnCableDrag(SE2::ConnectorViewBase* dragline, gmpi::drawing::Point dragPoint, float& bestDistance, SE2::ModuleView*& bestModule, int& bestPinIndex) = 0;
	virtual bool MP_STDCALL isVisible() = 0;
	virtual void process() = 0;

	// {4F6B4050-F169-401C-AAEB-D6057ECDF58E}
	inline static const gmpi::api::Guid guid =
	{ 0x4f6b4050, 0xf169, 0x401c, { 0xaa, 0xeb, 0xd6, 0x5, 0x7e, 0xcd, 0xf5, 0x8e } };
};

namespace SE2
{
	constexpr float minimalDimension = 1.0f;

	class ResizeAdorner;
	class ResizeAdornerStructure;

	template< class T>
	class GraphicsResourceCache
	{
		std::unordered_map< gmpi::drawing::api::IFactory*, std::weak_ptr<T> > resourceStructs;

	public:
		std::shared_ptr<T> get(gmpi::drawing::Graphics& g)
		{
			auto f = g.getFactory();
	        auto factory = gmpi::drawing::AccessPtr::get(f);
			auto resourcePtr = resourceStructs[factory].lock();

			if(!resourcePtr)
			{
				resourcePtr = std::make_shared<T>(g);
				resourceStructs[factory] = resourcePtr;
			}

			return resourcePtr;
		}
		std::shared_ptr<T> get(gmpi::drawing::Factory& factory)
		{
			auto resourcePtr = resourceStructs[gmpi::drawing::AccessPtr::get(factory)].lock();

			if(!resourcePtr)
			{
				resourcePtr = std::make_shared<T>(factory);
				resourceStructs[gmpi::drawing::AccessPtr::get(factory)] = resourcePtr;
			}

			return resourcePtr;
		}
	};

	// adapts a GMPI-UI plugin to a moduleview
	class GmpiHelper :
		  public gmpi::api::IInputHost
		, public gmpi::api::IDialogHost
		, public gmpi::api::IEditorHost
		, public gmpi::api::IEditorHost2
		, public gmpi::api::IDrawingHost
		, public gmpi::api::IParameterSetter
		, public synthedit::IEmbeddedFileSupport
		, public synthedit::IPinCount
		, public synthedit::IParentSize
		, public synthedit::IDrawsInParent
		, public synthedit::IDesigner
	{
		class ModuleView& moduleview;
	public:
		GmpiHelper(ModuleView& pmoduleview) : moduleview(pmoduleview) {}

		// IInputHost
		gmpi::ReturnCode setCapture() override;
		gmpi::ReturnCode getCapture(bool& returnValue) override;
		gmpi::ReturnCode releaseCapture() override;

		// IEditorHost
		gmpi::ReturnCode setPin(int32_t pinId, int32_t voice, int32_t size, const uint8_t* data) override;
		int32_t getHandle() override;
		// IDrawingHost
		gmpi::ReturnCode getDrawingFactory(gmpi::api::IUnknown** returnFactory) override;
		void invalidateRect(const gmpi::drawing::Rect* invalidRect) override;
		void invalidateMeasure() override;
		float getRasterizationScale() override;
		// IDialogHost
		gmpi::ReturnCode createTextEdit(const gmpi::drawing::Rect* r, gmpi::api::IUnknown** returnTextEdit) override;
		gmpi::ReturnCode createPopupMenu(const gmpi::drawing::Rect* r, gmpi::api::IUnknown** returnPopupMenu) override;
		gmpi::ReturnCode createKeyListener(const gmpi::drawing::Rect* r, gmpi::api::IUnknown** returnKeyListener) override; // why here not IInputHost? becuase it is effectivly an invisible text-edit
		gmpi::ReturnCode createFileDialog(int32_t dialogType, gmpi::api::IUnknown** returnDialog) override;
		gmpi::ReturnCode createStockDialog(int32_t dialogType, const char* title, const char* text, gmpi::api::IUnknown** returnDialog) override;
		gmpi::ReturnCode createColorDialog(gmpi::drawing::Color initialColor, gmpi::api::IUnknown** returnDialog) override;

		// IParameterSetter_x
		gmpi::ReturnCode getParameterHandle(int32_t moduleParameterId, int32_t& returnHandle) override;
		gmpi::ReturnCode setParameter(int32_t parameterHandle, gmpi::Field fieldId, int32_t voice, int32_t size, const uint8_t* data) override;

		// IEmbeddedFileSupport
		gmpi::ReturnCode findResourceUri(const char* fileName, /*const char* resourceType,*/ gmpi::api::IString* returnFullUri) override;
		gmpi::ReturnCode registerResourceUri(const char* fullUri) override;
		gmpi::ReturnCode openUri(const char* fullUri, gmpi::api::IUnknown** returnStream) override;
		gmpi::ReturnCode clearResourceUris() override;

		// IEditorHost2_x
		gmpi::ReturnCode setDirty() override;

		// IPinCount
		int32_t getAutoduplicatePinCount_deprecated() override;
		void listPins(gmpi::api::IUnknown* callback) override;

		// IParentSize
		void relayParentSize(synthedit::IParentSizeClient* client) override;

		// IDrawsInParent
		gmpi::ReturnCode getPositionInParent(float* returnX, float* returnY) override;
		bool isInPanelSubView() const;
		void noteDrawsInParent();

		// IDesigner
		gmpi::ReturnCode setPinDefault(int32_t pinId, int32_t size, const uint8_t* data, bool notify) override;
		bool canDesign() const;

		gmpi::ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
		{
			*returnInterface = {};
			// only offered where the design can be edited. Locking the panel rebuilds the view, and us with it.
			if (*iid == synthedit::IDesigner::guid)
			{
				if (!canDesign())
					return gmpi::ReturnCode::NoSupport;

				*returnInterface = static_cast<synthedit::IDesigner*>(this);
				addRef();
				return gmpi::ReturnCode::Ok;
			}
			// only offered inside a panel sub-view; fixed for our lifetime because the module's parent never changes.
			if (*iid == synthedit::IDrawsInParent::guid && isInPanelSubView())
			{
				noteDrawsInParent();
				*returnInterface = static_cast<synthedit::IDrawsInParent*>(this);
				addRef();
				return gmpi::ReturnCode::Ok;
			}
			GMPI_QUERYINTERFACE(gmpi::api::IInputHost);
			GMPI_QUERYINTERFACE(gmpi::api::IDialogHost);
			GMPI_QUERYINTERFACE(gmpi::api::IEditorHost);
			GMPI_QUERYINTERFACE(gmpi::api::IEditorHost2);
			GMPI_QUERYINTERFACE(gmpi::api::IDrawingHost);
			GMPI_QUERYINTERFACE(gmpi::api::IParameterSetter);
			GMPI_QUERYINTERFACE(synthedit::IEmbeddedFileSupport);
			GMPI_QUERYINTERFACE(synthedit::IPinCount);
			GMPI_QUERYINTERFACE(synthedit::IParentSize);
			return gmpi::ReturnCode::NoSupport;
		}
        GMPI_REFCOUNT_NO_DELETE
	};

	// adapt a legacy (SDK3) module to moduleview
	class Sdk3Helper :
		  public gmpi::IMpUserInterfaceHost2
		, public gmpi::IMpUserInterfaceHost
		, public gmpi_gui::IMpGraphicsHost
	{
		friend class PatchCableChangeNotifier;

	protected:
		class ModuleView& moduleview;

		// Fallback SDK3 factory adaptor, lazily created in GetDrawingFactory when
		// the host's drawing factory doesn't natively answer SE_IID_FACTORY_MPGUI
		// (i.e. plain GMPI-UI hosts like the VST3/CLAP wrapper's DrawingFrame).
		// wrappedGmpiFactory_ tracks which native factory it wraps so we recreate
		// it if the host's factory changes (re-attach).
		std::unique_ptr<se::GmpiToSDK3Factory> sdk3FactoryAdaptor_;
		gmpi::drawing::api::IFactory* wrappedGmpiFactory_ = {};

	public:
		// ctor/dtor are out-of-line so the std::unique_ptr<se::GmpiToSDK3Factory>
		// member only needs the complete type in ModuleView.cpp, not every TU
		// that includes this header.
		explicit Sdk3Helper(ModuleView& pmoduleview);
		virtual ~Sdk3Helper();
		ModuleView& getModuleView() { return moduleview; } // for internal modules that read editor state

		void OnPatchCablesUpdate(RawView patchCablesRaw); // from PatchCableChangeNotifier

		// IMpGraphicsHost
		int32_t GetDrawingFactory(GmpiDrawing_API::IMpFactory** returnFactory) override;
		void invalidateRect(const GmpiDrawing_API::MP1_RECT* invalidRect) override;
		void invalidateMeasure() override;
		int32_t setCapture() override;
		int32_t getCapture(int32_t& returnValue) override;
		int32_t releaseCapture() override;
		int32_t createFileDialog(int32_t dialogType, gmpi_gui::IMpFileDialog** returnFileDialog) override;
		int32_t createOkCancelDialog(int32_t dialogType, gmpi_gui::IMpOkCancelDialog** returnDialog) override;
		int32_t createPlatformMenu(GmpiDrawing_API::MP1_RECT* rect, gmpi_gui::IMpPlatformMenu** returnMenu) override;
		int32_t createPlatformTextEdit(GmpiDrawing_API::MP1_RECT* rect, gmpi_gui::IMpPlatformText** returnTextEdit) override;

		// Native handle (HWND) of the window hosting this module's view, for parenting
		// native dialogs the SDK interfaces don't cover. Null when unavailable.
		void* getNativeWindowHandle();

		// IMpUserInterfaceHost2
		int32_t pinTransmit(int32_t pinId, int32_t size, const void* data, int32_t voice) override;
		int32_t sendMessageToAudio(int32_t id, int32_t size, const void* messageData) override;
		int32_t getHandle(int32_t& returnValue) override;
		int32_t createPinIterator(gmpi::IMpPinIterator** returnIterator) override;
		int32_t ClearResourceUris() override;
		int32_t RegisterResourceUri(const char* resourceName, const char* resourceType, gmpi::IString* returnString) override;
		int32_t FindResourceU(const char* resourceName, const char* resourceType, gmpi::IString* returnString) override;
		int32_t LoadPresetFile_DEPRECATED(const char* presetFilePath) override;
		int32_t OpenUri(const char* fullUri, gmpi::IProtectedFile2** returnStream) override;

		// IMpUserInterfaceHost
		int32_t pinTransmit(int32_t pinId, int32_t size, void* data, int32_t voice = 0) override;
		int32_t sendMessageToAudio(int32_t id, int32_t size, void* messageData) override;
		int32_t setIdleTimer(int32_t active) override;
		int32_t getHostId(int32_t maxChars, wchar_t* returnString) override;
		int32_t getHostVersion(int32_t& returnValue) override;
		int32_t resolveFilename(const wchar_t* shortFilename, int32_t maxChars, wchar_t* returnFullFilename) override;
		int32_t addContextMenuItem(wchar_t* menuText, int32_t index, int32_t flags) override;
		int32_t getPinCount(int32_t& returnCount) override;
		int32_t openProtectedFile(const wchar_t* shortFilename, gmpi::IProtectedFile** file) override;

		int32_t queryInterface(const gmpi::MpGuid& iid, void** object) override;
        GMPI_REFCOUNT_NO_DELETE
	};

	class ModuleView : public ViewChild
	{
	public:
		void setSelected(bool pselected) override;
		void beginEditing(); // as a double-click would, where the module designs itself (synthedit::IDesignerClient)
		gmpi::drawing::Size pluginSize() const { return { getWidth(pluginGraphicsPos), getHeight(pluginGraphicsPos) }; }
		void userResized(gmpi::drawing::Size from); // the user resized us from this pluginSize(): a module that designs itself may stretch to fit
		Module_Info* moduleInfo = {};

		std::unique_ptr<GmpiHelper> gmpiHelper;
		std::unique_ptr<Sdk3Helper> sdk3Helper;
		
		static const int SelectionFrameOffset = 1;
		static const int ResizeHandleRadius = 3;
		inline static const float fuzzyLimit = 12.f;
		inline static const float solidHit = 0.f;
		inline static const float weakHit = 6.f;
		inline static const float totalMiss = 1000.f;

		bool initialised_;
		std::vector<int> inputPinIds;
		bool ignoreMouse;
		bool drawsInParent = false; // draws at its 'Panel Rect', which can lie outside its layout rect: its own hit-test decides.
		int SortOrder = -1;
		bool isHovered_ = false;

		ModuleView(const wchar_t* typeId, ViewBase* pParent, int handle);
		ModuleView(Json::Value* context, ViewBase* pParent);
		~ModuleView();

		Module_Info* getModuleType()
		{
			return moduleInfo;
		}

		std::string name;

		void BuildContainer(Json::Value* context, std::map<int, class ModuleView*>& guiObjectMap);
		void BuildContainerCadmium(Json::Value* context, std::map<int, class ModuleView*>& guiObjectMap);
		void Build();
		void queryPluginInterfaces(gmpi::shared_ptr<gmpi::api::IUnknown>& object);
		void CreateGraphicsResources();
		virtual gmpi::drawing::PathGeometry getOutline(gmpi::drawing::Factory drawingFactory);
		bool isMonoDirectional() const
		{
			return !pluginEditor2.isNull();
		}

		// unidirectional modules
		virtual void setDirty() override { dirty = true; }
		virtual bool getDirty() override
		{
			return dirty;
		}
		void process() override;

		void AddConnection(int myPinIndex, ModuleView* otherModule, int otherModulePinIndex)
		{
			connections_.insert({ myPinIndex, connection(myPinIndex, otherModule, otherModulePinIndex) });
			//_RPT2(0, "m:%d AddConnection pin: %d\n", handle, myPinIndex);
		}
		void setTotalPins(int totalPins)
		{
			totalPins_ = totalPins;
		}

		gmpi::IMpUserInterface2* getpluginParameters()
		{
			return pluginParameters;
		}

		void initialize();

		virtual int32_t setPin(ModuleView* fromModule, int32_t fromPinIndex, int32_t pinIndex, int32_t voice, int32_t size, const void* data);
		virtual int32_t pinTransmit(int32_t pinIndex, int32_t size, const void* data, int32_t voice);

		bool isPinConnected(int pinIndex)
		{
			return connections_.find(pinIndex) != connections_.end();
		}

		bool isPinConnectionActive(int pinIndex) const;

		// IViewChild.
		gmpi::ReturnCode hitTest(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode setHover(bool mouseIsOverMe) override;

		gmpi::drawing::Matrix3x2 OffsetToClient()
		{
			return gmpi::drawing::makeTranslation(-bounds_.left - pluginGraphicsPos.left, -bounds_.top - pluginGraphicsPos.top);
		}

		gmpi::drawing::Point PointToPlugin(gmpi::drawing::Point point)
		{
			return gmpi::drawing::transformPoint(OffsetToClient(), point);
		}

		gmpi::drawing::Rect MapPluginRectToView(const gmpi::drawing::Rect& localRect) const;
		void InvalidatePluginRect(const gmpi::drawing::Rect* invalidRect);
		void InvalidateMeasure();
		gmpi::ReturnCode setCaptureFromHost();
		gmpi::ReturnCode releaseCaptureFromHost();
		bool getCaptureFromHost() const;

		// Get the compound transform matrix from this ModuleView to the topmost view (including zoom and pan)
		gmpi::drawing::Matrix3x2 GetTransformToTopView() const;

		gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override;
		gmpi::ReturnCode onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta) override;

		gmpi::ReturnCode populateContextMenu(gmpi::drawing::Point point, gmpi::api::IUnknown* contextMenuItemsSink) override;
#if 0// todo update these
		int32_t vc_onContextMenu(int32_t idx) override;
#endif

		std::string getToolTip(gmpi::drawing::Point point) override;
		void receiveMessageFromAudio(void*) override;

		void OnCableDrag(ConnectorViewBase* dragline, gmpi::drawing::Point dragPoint, float& bestDistance, ModuleView*& bestModule, int& bestPinIndex) override;
		gmpi::drawing::Point getConnectionPoint(CableType cableType, int pinIndex) override;
		std::vector<patchpoint_description>* getPatchPoints();
		void listGuiPins(synthedit::IPinsCallback* callback);

		void OnMoved(gmpi::drawing::Rect& newRect) override;
		void OnNodesMoved(std::vector<gmpi::drawing::Point>& newNodes) override {}
		virtual std::unique_ptr<SE2::IViewChild> createAdorner(ViewBase* pParent) = 0;
		virtual bool isMuted()
		{
			return false;
		}

		virtual void OnCpuUpdate(cpu_accumulator* cpuInfo) {}
		virtual void SetHoverScopeText(const char* text) {}
		virtual void SetHoverScopeWaveform(std::unique_ptr< std::vector<float> > data) {}

		// Render a legacy (SDK3) plugin (pluginGraphics) into the GMPI-UI context
		// wrapped by g. Bridges to the SDK3 IMpDeviceContext interface, handling
		// both SynthEdit.exe (native UniversalGraphicsContext) and plain GMPI-UI
		// hosts (VST3/CLAP wrapper — wrap in a UniversalGraphicsContext2).
		void renderLegacyClient(gmpi::drawing::Graphics& g);

		// SDK3
		gmpi_sdk::mp_shared_ptr<gmpi::IMpUserInterface> pluginParametersLegacy;
		gmpi_sdk::mp_shared_ptr<gmpi::IMpUserInterface2> pluginParameters;
		gmpi_sdk::mp_shared_ptr<gmpi::IMpUserInterface2B> pluginParameters2B;
		gmpi_sdk::mp_shared_ptr<gmpi_gui_api::IMpGraphics> pluginGraphics;
		gmpi_sdk::mp_shared_ptr<gmpi_gui_api::IMpGraphics2> pluginGraphics2;
		gmpi_sdk::mp_shared_ptr<gmpi_gui_api::IMpGraphics3> pluginGraphics3;
		gmpi_sdk::mp_shared_ptr<gmpi_gui_api::IMpGraphics4> pluginGraphics4; // includes pluginGraphics3

		// 'real' GMPI
		gmpi::shared_ptr<gmpi::api::IEditor> pluginParameters_GMPI;
		gmpi::shared_ptr<gmpi::api::IInputClient> pluginInput_GMPI;
		gmpi::shared_ptr<gmpi::api::IDrawingClient> pluginGraphics_GMPI;
		gmpi::shared_ptr<gmpi::api::IDrawingLayer> pluginDrawingLayer_GMPI;
		gmpi::shared_ptr<synthedit::IDesignerClient> pluginDesignerClient_GMPI;
		gmpi::shared_ptr<gmpi::api::IEditor2> pluginEditor2;

		// SubView
		gmpi::shared_ptr<ISubView> subView;
		gmpi::drawing::Rect pluginGraphicsPos;

		// GUI connections.
		struct connection
		{
			connection(int myPinIndex, class ModuleView* otherModule, int otherModulePinIndex) : otherModule_(otherModule), myPinIndex_(myPinIndex), otherModulePinIndex_(otherModulePinIndex) {}
			class ModuleView* otherModule_;
			int myPinIndex_;
			int otherModulePinIndex_;
		};
		int recursionStopper_;
		std::multimap<int, connection> connections_;
		int totalPins_ = -1; // only supplied for autoduplicating modules.

		// While connections are being made, note which pins already sent data.
		std::vector<int> alreadySentDataPins_;

		// Values sent before the pin was wired (e.g. from initialize()). ConnectModules STEP 3 delivers them.
		struct UndeliveredValue { int pinIndex; int voice; std::vector<uint8_t> data; };
		std::vector<UndeliveredValue> undeliveredValues_;

		bool mouseCaptured = false;
		bool dirty{ true };
		virtual bool isRackModule() = 0;
		void preDelete() override;
		void disconnectAll();
	};

	struct pinViewInfo
	{
		std::string name;
		int indexCombined; // Numbers both GUI and DSP pins into one long list.
		int plugDescID;
		char direction;
		char datatype;
		bool isGuiPlug;
		bool isVisible;
		bool isIoPlug;
		bool isAutoduplicatePlug;
		bool isTiedToUnconnected;
	};

	struct sharedGraphicResources_struct
	{
		inline static const int plugTextSize = 10;
		inline static const int plugDiameter = 12;
		inline static constexpr std::array<std::array<uint32_t, 2>, 15> pinColors =
		{{
			//  inner      outline
			{0x00BB00u, 0x008C00u}, // ENUM green
			{0xFF0000u, 0xBF0000u}, // TEXT red
			{0xFFCC00u, 0xBF9900u}, // MIDI2 yellow
			{0x00BCBCu, 0x00BCBCu}, // DOUBLE
			{0x555555u, 0x404040u}, // BOOL - grey.
			{0x0044FFu, 0x0033BFu}, // float-audio blue
			{0x00CCEEu, 0x0099B3u}, // FLOAT green-blue
			{0x008989u, 0x008989u}, // unused
			{0xFF8800u, 0xBF6600u}, // INT orange
			{0xFF8800u, 0xBF6600u}, // INT64 orange
			{0xFF55FFu, 0xBF40BFu}, // BLOB -purple
			{0xFF55FFu, 0xBF40BFu}, // Class -purple
			{0xFF0000u, 0xBF0000u}, // string (utf8) red
			{0xFF55FFu, 0xBF40BFu}, // OBJECT -purple
			{0xFFFFFFu, 0x808080u}, // Spare - white.
		}};

		sharedGraphicResources_struct(gmpi::drawing::Factory& factory)
		{
			// Selawik is bundled (Shared/BundledFonts_se.h) so every platform measures
			// text identically; Verdana remains as a degradation path if the asset is
			// missing, which is what SynthEdit drew with before.
			const std::array<std::string_view, 2> pinFontFamilies{ "Selawik", "Verdana" };

			// Left justified text.
			tf_plugs_left = factory.createTextFormat(static_cast<float>(plugTextSize), pinFontFamilies); // see also measure
			tf_plugs_left.setLineSpacing(static_cast<float>(plugDiameter), static_cast<float>(plugDiameter - 2)); // squish up text a bit.
			tf_plugs_left.setTextAlignment(gmpi::drawing::TextAlignment::Leading);

			// Right justified text.
			tf_plugs_right = factory.createTextFormat(static_cast<float>(plugTextSize), pinFontFamilies);
			tf_plugs_right.setLineSpacing(static_cast<float>(plugDiameter), static_cast<float>(plugDiameter - 2)); // squish up text a bit.
			tf_plugs_right.setTextAlignment(gmpi::drawing::TextAlignment::Trailing);

			// Header.
			tf_header = factory.createTextFormat(static_cast<float>(plugTextSize) + 2.0f);
			tf_header.setTextAlignment(gmpi::drawing::TextAlignment::Center);
		}

		~sharedGraphicResources_struct()
		{
			// _RPT0(0, "~sharedGraphicResources_struct\n");
		}

		void initializePinFillBrushes(gmpi::drawing::Graphics& g)
		{
			if (pinBrushesInitialized)
				return;

			moduleOutlineBrush = g.createSolidColorBrush(gmpi::drawing::colorFromHex(0x7C7C7Cu));
			moduleOutlineBrushHovered = g.createSolidColorBrush(gmpi::drawing::Colors::DodgerBlue);

			// Fixed-color brushes formerly created inside every
			// ModuleViewStruct::render call — brush creation per module per
			// frame was a major slice of scroll-redraw cost (see
			// tests/profile/OPTIMIZATIONS.md).
			textBrush           = g.createSolidColorBrush(gmpi::drawing::Colors::Black);
			unconnectedPinBrush = g.createSolidColorBrush(gmpi::drawing::Colors::White);
			zoomedOutBodyBrush  = g.createSolidColorBrush(gmpi::drawing::colorFromHex(0xE5E5E5u));
			mutedBodyBrush      = g.createSolidColorBrush(gmpi::drawing::Colors::DarkGray);

			for (size_t i = 0; i < pinColors.size(); ++i)
			{
				const auto fillColor = gmpi::drawing::colorFromHex(pinColors[i][0]);
				pinFillBrushes[i] = g.createSolidColorBrush(fillColor);

				const auto hoveredFillColor = gmpi::drawing::Color(
					fillColor.r + (1.0f - fillColor.r) * 0.35f,
					fillColor.g + (1.0f - fillColor.g) * 0.35f,
					fillColor.b + (1.0f - fillColor.b) * 0.35f,
					fillColor.a + (1.0f - fillColor.a) * 0.35f
				);
				pinFillBrushesHovered[i] = g.createSolidColorBrush(hoveredFillColor);

				const auto outlineColor = gmpi::drawing::colorFromHex(pinColors[i][1]);
				pinOutlineBrushes[i] = g.createSolidColorBrush(outlineColor);

				const auto hoveredOutlineColor = gmpi::drawing::Color(
					outlineColor.r + (1.0f - outlineColor.r) * 0.25f,
					outlineColor.g + (1.0f - outlineColor.g) * 0.25f,
					outlineColor.b + (1.0f - outlineColor.b) * 0.25f,
					outlineColor.a + (1.0f - outlineColor.a) * 0.25f
				);
				pinOutlineBrushesHovered[i] = g.createSolidColorBrush(hoveredOutlineColor);
			}

			pinBrushesInitialized = true;
		}

		// Label widths, kept across view rebuilds: re-measuring every pin label of every module was most of a rebuild on a big patch.
		float plugLabelWidth(const std::string& text) { return cachedWidth(plugLabelWidths, tf_plugs_left, text); }
		float headerWidth(const std::string& text) { return cachedWidth(headerWidths, tf_header, text); }

		gmpi::drawing::TextFormat tf_plugs_left;
		gmpi::drawing::TextFormat tf_plugs_right;
		gmpi::drawing::TextFormat tf_header;
		std::array<gmpi::drawing::SolidColorBrush, pinColors.size()> pinFillBrushes;
		std::array<gmpi::drawing::SolidColorBrush, pinColors.size()> pinFillBrushesHovered;
		std::array<gmpi::drawing::SolidColorBrush, pinColors.size()> pinOutlineBrushes;
		std::array<gmpi::drawing::SolidColorBrush, pinColors.size()> pinOutlineBrushesHovered;
		gmpi::drawing::SolidColorBrush moduleOutlineBrush;
		gmpi::drawing::SolidColorBrush moduleOutlineBrushHovered;
		gmpi::drawing::SolidColorBrush textBrush;
		gmpi::drawing::SolidColorBrush unconnectedPinBrush;
		gmpi::drawing::SolidColorBrush zoomedOutBodyBrush;
		gmpi::drawing::SolidColorBrush mutedBodyBrush;
		bool pinBrushesInitialized = false;

	private:
		std::unordered_map<std::string, float> plugLabelWidths;
		std::unordered_map<std::string, float> headerWidths;

		static float cachedWidth(std::unordered_map<std::string, float>& widths, gmpi::drawing::TextFormat& format, const std::string& text)
		{
			auto [it, added] = widths.try_emplace(text, 0.0f);
			if (added)
				it->second = format.getTextExtentU(text).width;
			return it->second;
		}

	public:

		std::unordered_map< std::string, gmpi::drawing::PathGeometry > outlineCache;
	};

	class ModuleViewPanel : public ModuleView
	{
		bool isRackModule_ = {};

	public:
		ModuleViewPanel(const wchar_t* typeId, ViewBase* pParent, int handle);
		ModuleViewPanel(Json::Value* context, class ViewBase* pParent, std::map<int, class ModuleView*>& guiObjectMap);
		virtual void render(gmpi::drawing::Graphics& g) override;
		bool hasRenderLayers() const override;
		void renderPluginLayer(gmpi::drawing::Graphics& g, int32_t layer) override;
		virtual void measure(gmpi::drawing::Size availableSize, gmpi::drawing::Size* returnDesiredSize) override;
		virtual void arrange(gmpi::drawing::Rect finalRect) override;
		gmpi::drawing::Rect getClipArea() override;

		bool EndCableDrag(gmpi::drawing::Point point, ConnectorViewBase* dragline, int32_t keyFlags) override;

		bool isVisable() override
		{
			return pluginGraphics || pluginGraphics_GMPI;
		}
		gmpi::ReturnCode hitTest(gmpi::drawing::Point point, int32_t flags) override;
		bool hitTestR(int32_t flags, gmpi::drawing::Rect selectionRect) override;
		float hitTestFuzzy(int32_t flags, gmpi::drawing::Point point) override;
		gmpi::ReturnCode setHover(bool mouseIsOverMe) override;

		bool isShown() override;
		bool isDraggable(bool editEnabled) override;

		std::unique_ptr<SE2::IViewChild> createAdorner(ViewBase* pParent) override;
		bool isRackModule() override
		{
			return isRackModule_;
		}
	};
}
