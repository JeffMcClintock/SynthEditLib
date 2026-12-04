#pragma once

/*
#include "Controller.h"
*/

#include <map>
#include <memory>
#include <mutex>
#include <vector>
#include <functional>
#include "../se_sdk3/TimerManager.h"
#include "../se_sdk3/mp_gui.h"
#include "../shared/FileWatcher.h"
#include "IGuiHost2.h"
#include "MpParameter.h"
#include "ControllerHost.h"
#include "ProcessorStateManager.h"
#include "SeParameterInfo.h"
#include "ProcessorWatchdog.h"
#include "Shared/se_logger.h"
#include "Hosting/message_queues.h"
#include "GmpiSdkCommon.h"
#include "RefCountMacros.h"

// Manages SEM plugin's controllers.
class ControllerManager : public gmpi::api::IParameterObserver
{
public:
	std::vector< std::pair<int32_t, std::unique_ptr<ControllerHost> > > childPluginControllers;
	std::vector< std::unique_ptr<GmpiControllerHost> > gmpiControllers; // GMPI (gmpi::api::IController) controllers.
	IGuiHost2* patchManager;

    virtual ~ControllerManager(){}

	gmpi::ReturnCode setParameter(int32_t parameterHandle, gmpi::Field fieldId, int32_t voice, int32_t size, const uint8_t* data) override
	{
		int32_t moduleHandle = -1;
		int32_t moduleParameterId = -1;
		patchManager->getParameterModuleAndParamId(parameterHandle, &moduleHandle, &moduleParameterId);

		for (auto& m : childPluginControllers)
		{
			if (m.first == moduleHandle)
			{
				m.second->setPluginParameter(parameterHandle, static_cast<int32_t>(fieldId), voice, data, size);
			}
		}

		// GMPI controllers identify parameters by handle, and can subscribe to all parameters.
		for (auto& c : gmpiControllers)
		{
			if (c->initialized && (c->subscribed || c->moduleHandle == moduleHandle))
			{
				c->controller->setParameter(parameterHandle, fieldId, voice, size, data);
			}
		}

		return gmpi::ReturnCode::Ok;
	}

	void addGmpiController(int32_t handle, gmpi::shared_ptr<gmpi::api::IController> controller, class MpController* mpController)
	{
		auto& chost = gmpiControllers.emplace_back(std::make_unique<GmpiControllerHost>());
		chost->controller = controller;
		chost->moduleHandle = handle;
		chost->patchManager = mpController;
	}

	void addController(int32_t handle, gmpi_sdk::mp_shared_ptr<gmpi::IMpController> controller)
	{
		childPluginControllers.push_back({ handle, std::make_unique<ControllerHost>() });
		auto chost = childPluginControllers.back().second.get();

		chost->controller_ = controller;
		chost->patchManager = patchManager;
		chost->handle = handle;
		controller->setHost(chost);

		/* TODO
		int indx = 0;
		auto p = GetParameter(this, indx);
		while (p != nullptr)
		{
		p->RegisterWatcher(chost);
		// possibly don't need to unregister. Param will get deleted when this does anyhow.
		p = GetParameter(this, ++indx);
		}
		*/
	}

	GMPI_QUERYINTERFACE_METHOD(gmpi::api::IParameterObserver);
	GMPI_REFCOUNT_NO_DELETE
};

class MpController;

class UndoManager
{
	std::vector< std::pair< std::string, std::unique_ptr<const DawPreset> >> history;
	DawPreset AB_storage;

	int undoPosition = -1;
	bool AB_is_A = true;

	int size()
	{
		return static_cast<int>(history.size());
	}

	void setPreset(MpController* controller, DawPreset const* preset);
	DawPreset const* push(std::string description, std::unique_ptr<const DawPreset> preset);

public:
	bool enabled = {};

	void initial(MpController* controller, std::unique_ptr<const DawPreset> preset);

	void snapshot(class MpController* controller, std::string description);

	void undo(MpController* controller);
	void redo(MpController* controller);
	void getA(MpController* controller);
	void getB(MpController* controller);
	void copyAB(MpController* controller);
	void UpdateGui(MpController* controller);
	void debug();
	bool canUndo();
	bool canRedo();
	bool isPresetModified();
};

struct ParameterAttachment : gmpi::api::IParameterObserver
{
	std::function<void(int32_t parameterIndex, gmpi::Field fieldId, int32_t voice, RawView value)> callback = [](int32_t,  gmpi::Field, int32_t, RawView) {};

	virtual ~ParameterAttachment() = default;

	gmpi::ReturnCode setParameter(int32_t parameterIndex, gmpi::Field fieldId, int32_t voice, int32_t size, const uint8_t* data) override
	{
		callback(parameterIndex, fieldId, voice, RawView(data, size));
		return gmpi::ReturnCode::Ok;
	}

	GMPI_QUERYINTERFACE_METHOD(gmpi::api::IParameterObserver);
	GMPI_REFCOUNT;
};


class MpController : public IGuiHost2, public gmpi::hosting::interThreadQueUser, public se_sdk::TimerClient
{
	friend class UndoManager;
	friend class SubPresetManager;
	static const int UI_MESSAGE_QUE_SIZE2 = 0x500000; // 5MB. see also AUDIO_MESSAGE_QUE_SIZE

public:
	// presets from factory.xmlpreset resource.
	struct presetInfo
	{
		std::string name;
		std::string category;
		int index = -1;			// Internal Factory presets only.
		std::wstring filename;	// External disk presets only.
		std::size_t hash = 0;
		bool isFactory = false;
		bool isSession = false; // is temporary preset to accommodate preset loaded from DAW session (but not an existing preset)
	};

protected:
	static const int timerPeriodMs = 35;

private:
	ControllerManager semControllers;
	// When syncing Preset Browser to a preset from the DAW, inhibit normal preset loading behaviour. Else preset gets loaded twice.
	bool inhibitProgramChangeParameter = {};
    file_watcher::FileWatcher fileWatcher;

	// Ignore-Program-Change support
	static const int ignoreProgramChangeStartupTimeMs = 2000;
	static const int startupTimerInit = ignoreProgramChangeStartupTimeMs / timerPeriodMs;

	int startupTimerCounter = startupTimerInit;
	ProcessorWatchdog processorWatchdog{timerPeriodMs};
	bool presetsFolderChanged = false;

protected:
	const std::map<int32_t, paramInfo>& parametersInfo;	// the plugin's parameters.se.xml, one shared copy per process (seParameterInfo); for parsing xml presets
	std::string full_reset_preset_name;
	::UndoManager undoManager;

    bool isInitialized = {};

	std::vector< std::unique_ptr<MpParameter> > parameters_;
	std::map< std::pair<int, int>, int > moduleParameterIndex;		// Module Handle/ParamID to Param Handle.
	std::unordered_map< int, MpParameter* > ParameterHandleIndex;	// Param Handle to Parameter*.
	std::vector<gmpi::api::IParameterObserver*> m_guis2;
	std::unordered_map< int32_t, gmpi::shared_ptr<ParameterAttachment> > parameterAttachments;
	SE2::IPresenter* presenter_ = nullptr;

	GmpiGui::FileDialog nativeFileDialog;

	gmpi::hosting::interThreadQue message_que_dsp_to_ui;
	bool isSemControllersInitialised = false;

	// see also VST3Controller.programNames
	std::vector< presetInfo > presets;
	DawPreset session_preset;

	GmpiGui::OkCancelDialog okCancelDialog;

	void OnFileDialogComplete(int mode, int32_t result);
	virtual void OnStartupTimerExpired();

	bool ignoreProgramChangeActive() const;
	int32_t getCurrentPresetIndex();

public:

	MpController() :
		parametersInfo(seParameterInfo()),
		message_que_dsp_to_ui(UI_MESSAGE_QUE_SIZE2)
	{
		semControllers.patchManager = this;
		RegisterGui2(&semControllers);
	}
    
    ~MpController();

	void ScanPresets();
	virtual void setPreset(DawPreset const* preset);
	void syncPresetControls(DawPreset const* preset);

	void SavePreset(int32_t presetIndex);
	void SavePresetAs(const std::string& presetName);
	void DeletePreset(int presetIndex);
	void UpdatePresetBrowser();
	std::pair<bool, bool> CategorisePresetName(const std::string& name);

	void Initialize();

	void initSemControllers();

	int32_t getController(int32_t moduleHandle, gmpi::IMpController ** returnController) override;

	// for GMPI controllers. c.f. CPatchManager::listParameters
	void listParameters(gmpi::api::IUnknown* callback);

	void setMainPresenter(SE2::IPresenter* presenter) override
	{
		presenter_ = presenter;
	}

	// Override these
	virtual void ParamGrabbed(MpParameter_native* param) = 0;

	// Presets
	// asking platform-specific controller to set preset on both controller and processor.
	// the preset originates from the plugins preset browser, not from the DAW.
	virtual void setPresetXmlFromSelf(const std::string& xml) = 0;
	virtual void setPresetFromSelf(DawPreset const* preset) = 0;
	virtual std::string loadNativePreset(std::wstring sourceFilename) = 0;
	// Reads a .vstpreset or .aupreset by extension (so either plugin format can load
	// the other's presets), falling back to the format-specific loadNativePreset for
	// anything else (e.g. .fxp).
	std::string loadNativePresetAnyFormat(const std::wstring& sourceFilename);
	// What a .vstpreset or .aupreset holds, as preset XML. It is that already, unless the plug-in's DAW state has another form.
	virtual std::string presetXmlFromPayload(std::string payload) { return payload; }
	virtual void saveNativePreset(const char* filename, const std::string& presetName, const std::string& xml) = 0;
	virtual std::wstring getNativePresetExtension() = 0;
	int getPresetCount()
	{
		return static_cast<int>(presets.size());
	}
	presetInfo getPresetInfo(int index) // return a copy on purpose so we can rescan presets from inside PresetMenu.callbackOnDeleteClicked lambda
	{
		if (index < 0 || index >= presets.size())
			return { {}, {}, -1, {}, 0, false, true };

		return presets[index];
	}
	bool isPresetModified();

	presetInfo parsePreset(const std::wstring& filename, const std::string& xml);
	std::vector< presetInfo > scanNativePresets();
	virtual std::vector< presetInfo > scanFactoryPresets() = 0;
	virtual std::string getFactoryPresetXml(std::string filename) = 0;
	std::vector<presetInfo> scanPresetFolder(platform_string PresetFolder, platform_string extension);
	virtual std::wstring getCategoryOverride() { return {}; }
	virtual void ParamToDsp(MpParameter* param, int32_t voice = 0);
	void SerialiseParameterValueToDsp(gmpi::hosting::my_msg_que_output_stream& stream, MpParameter* param, int32_t voice = 0);
	void UpdateProgramCategoriesHc(MpParameter * param);
	MpParameter* createHostParameter(int32_t hostControl);
	virtual int32_t sendSdkMessageToAudio(int32_t handle, int32_t id, int32_t size, const void* messageData) override;
	void OnSetHostControl(int hostControl, int32_t paramField, int32_t size, const void * data, int32_t voice);

	// IGuiHost2
	int32_t RegisterGui2(gmpi::api::IParameterObserver* gui) override
	{
		m_guis2.push_back(gui);
		return gmpi::MP_OK;
	}
	int32_t UnRegisterGui2(gmpi::api::IParameterObserver* gui) override
	{
#if _HAS_CXX20
		std::erase(m_guis2, gui);
#else
		if (auto it = find(m_guis2.begin(), m_guis2.end(), gui); it != m_guis2.end())
			m_guis2.erase(it);
#endif
		return gmpi::MP_OK;
	}
	void initializeGui(gmpi::api::IParameterObserver* gui, int32_t parameterHandle, gmpi::Field FieldId) override;
	int32_t getParameterHandle(int32_t moduleHandle, int32_t moduleParameterId) override;
	int32_t getParameterModuleAndParamId(int32_t parameterHandle, int32_t* returnModuleHandle, int32_t* returnModuleParameterId) override;
	RawView getParameterValue(int32_t parameterHandle, int32_t fieldId, int32_t voice = 0) override;

	MpParameter* getHostParameter(int32_t hostControl);

	// Fired when HC_PLUGIN_UI_SCALE is changed. Editor subscribes to trigger a host-level resize.
	// Not fired during initial load from disk (the editor reads the value directly at construction time).
	std::function<void(float newScale)> onPluginUIScaleChanged;

	static float getStoredUIScale(); // the user's saved Plugin/UIScale, 1 if none
	void storeUIScale(float scale);

	void ImportPresetXml(const char* filename, int presetIndex = -1);
	std::unique_ptr<const DawPreset> getPreset(std::string presetNameOverride = {});
	void ExportPresetXml(const char* filename, std::string presetNameOverride = {});
	void ImportBankXml(const char * filename);
	void setModified(bool presetIsModified);
	void ExportBankXml(const char * filename);
	// Just the MIDI-Learn assignments of a preset, none of the parameter values.
	void ImportMidiSettingsXml(const char * filename);
	void ExportMidiSettingsXml(const char * filename);
	void setParameterMidiAssignment(MpParameter* param, int32_t automation, const std::wstring& sysex);

	void setParameterValue(RawView value, int32_t parameterHandle, gmpi::FieldType moduleFieldId = gmpi::MP_FT_VALUE, int32_t voice = 0) override;
	void undoTransanctionStart() override;
	void undoTransanctionEnd() override;
	gmpi_gui::IMpGraphicsHost * getGraphicsHost();
	void* getNativeWindowHandle(); // HWND on Windows. Null when GUI closed or unsupported.
	virtual int32_t resolveFilename(const wchar_t* shortFilename, int32_t maxChars, wchar_t* returnFullFilename) override;

	void updateGuis(MpParameter* parameter, int voice)
	{
		const auto rawValue = parameter->getValueRaw(gmpi::MP_FT_VALUE, voice);
		const float normalized = parameter->getNormalized(); // voice !!!?

#if 0 // AI Master only
		if (se_logger::is_log_enabled() && parameter->parameterHandle_ == 2) // 2 = PARAM_AIP12 (not-analysed, float)
		{
			se_logger::log("updateGuis: isAnalysed=" + std::to_string(normalized == 0.0f) + "\n");
		}
#endif

		for (auto pa : m_guis2)
		{
			// Update value.
			pa->setParameter(parameter->parameterHandle_, gmpi::Field::Value, voice, (int32_t)rawValue.size(), (const uint8_t*)rawValue.data());

			// Update normalized.
			pa->setParameter(parameter->parameterHandle_, gmpi::Field::Normalized, voice, (int32_t)sizeof(normalized), (const uint8_t*)&normalized);
		}

		// Call parameter attachments
		if (auto it = parameterAttachments.find(parameter->parameterHandle_); it != parameterAttachments.end())
		{
			it->second->setParameter(parameter->parameterHandle_, gmpi::Field::Value, voice, (int32_t)rawValue.size(), (const uint8_t*)rawValue.data());
			it->second->setParameter(parameter->parameterHandle_, gmpi::Field::Normalized, voice, (int32_t)sizeof(normalized), (const uint8_t*)&normalized);
		}
	}

	void updateGuis(MpParameter* parameter, gmpi::FieldType fieldType, int voice = 0 )
	{
		auto rawValue = parameter->getValueRaw(fieldType, voice);

#if 0 // AI Master only
		if (se_logger::is_log_enabled() && parameter->parameterHandle_ == 2 && gmpi::FieldType::MP_FT_VALUE == fieldType) // 2 = PARAM_AIP12 (not-analysed, float)
		{
			se_logger::log("updateGuis: isAnalysed=" + std::to_string(*((const float*)rawValue.data()) == 0.0f) + "\n");
		}
#endif
		for (auto pa : m_guis2)
		{
			pa->setParameter(parameter->parameterHandle_, static_cast<gmpi::Field>(fieldType), voice, (int32_t)rawValue.size(), (const uint8_t*)rawValue.data());
		}

		// Call parameter attachments
		if (auto it = parameterAttachments.find(parameter->parameterHandle_); it != parameterAttachments.end())
		{
			it->second->setParameter(parameter->parameterHandle_, static_cast<gmpi::Field>(fieldType), voice, (int32_t)rawValue.size(), (const uint8_t*)rawValue.data());
		}
	}

	// interThreadQueUser
	bool OnTimer() override;
	bool onQueMessageReady(int handle, int msg_id, gmpi::hosting::my_input_stream& p_stream) override;

	void serviceGuiQueue() override
	{
		message_que_dsp_to_ui.pollMessage(this);
	}

	virtual gmpi::hosting::IWriteableQue* getQueueToDsp() = 0;

	gmpi::hosting::interThreadQue* getQueueToGui()
	{
		return &message_que_dsp_to_ui;
	}

	virtual void ResetProcessor() {} // not used?
	void ResetProcessor2();
	virtual void OnStartPresetChange() {}
	virtual void OnEndPresetChange();
	virtual void notifyDawLatencyChanged() {} // called on the Controller (foreground) thread to notify the DAW of a latency change.
	virtual void notifyDawStateChanged() {} // foreground thread. saved state changed in a way the DAW can't see (private param, preset, MIDI learn).
	virtual MpParameter_native* makeNativeParameter(int ParameterTag, bool isInverted = false) = 0;
};

struct IPresetsModel
{
	virtual int getPresetCount() = 0;
	virtual int getPresetIndex() = 0; // index according to controller (not nesc order displayed in combo)
	virtual void setPresetIndex(int) = 0;
	virtual MpController::presetInfo getPresetInfo(int index) = 0;
	virtual std::pair<bool, bool> CategorisePresetName(const std::string& name) = 0;
	virtual void SavePresetAs(const std::string& presetName) = 0;
	virtual void DeletePreset(int presetIndex) = 0;
	virtual bool isPresetModified() = 0;
};
