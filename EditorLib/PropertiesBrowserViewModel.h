#pragma once
#include <algorithm>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "notify.h"
#include "IPluginGui.h"
#include "experimental/forms.h"
#include "mp_sdk_common.h"
#include "PatchParameter.h"
#include "ParameterEdit.h"
#include "ModuleEdit.h"

// What the properties browser's widgets show, and what an entry in each does. The layout is PropertiesBrowserView's;
// the edits themselves, each one undo step, are ModuleEdit's and ParameterEdit's.

class ApplicationBase;
class CContainer;
enum class PanelBackground : int32_t;

struct ParamObserver
{
	PatchParameter_base* parameter = {};
	ParameterFieldType fieldType = ParameterFieldType::FT_VALUE;

	ParamObserver(PatchParameter_base* p, ParameterFieldType ft = ParameterFieldType::FT_VALUE)
		: parameter(p), fieldType(ft)
	{
	}

	virtual ~ParamObserver() = default;

	virtual void onParameterChanged(int32_t voice, const void* data, int32_t size) = 0;
};


// A parameter field for a widget to bind to. It shows the field's value; a widget's entry is an undo step (see ParameterEdit.h).
// With no parameter, it is a field this parameter doesn't have.
template <typename T>
struct ParamField : public ParamObserver, public gmpi_forms::State<T>
{
	ParamField(PatchParameter_base* p, ParameterFieldType field) : ParamObserver(p, field)
	{
		if (!p)
			return;

		const auto now = p->GetValue(field);
		this->set(RawToValue<T>(now.data(), static_cast<int32_t>(now.size())));
	}

	void onParameterChanged(int32_t, const void* data, int32_t size) override
	{
		this->set(RawToValue<T>(data, size));
	}

	void request(const T& v) override
	{
		if (parameter)
			editParameterField(parameter, fieldType, RawView(v));
	}
};

// The same, shown as text: a number, text, or bytes in hex.
struct ParamText : public ParamObserver, public gmpi_forms::State<std::string>
{
	ParamText(PatchParameter_base* p, ParameterFieldType field);

	void onParameterChanged(int32_t voice, const void* data, int32_t size) override;
	void request(const std::string& text) override;

private:
	int datatype{};
};

// A file-name parameter's full path, for a browse dialog. The file picked is saved shortened, as an undo step.
struct ParamFilePath : public ParamObserver, public gmpi_forms::State<std::string>
{
	explicit ParamFilePath(PatchParameter_base* p);

	void onParameterChanged(int32_t voice, const void* data, int32_t size) override;
	void request(const std::string& fullPath) override;
};

// A parameter's MIDI automation, as text. It follows however that is set: its menu, the MIDI dialog, a controller the DSP learns.
struct ParamMidi : public ParamObserver, public gmpi_forms::State<std::string>
{
	gmpi_forms::State<std::string> menu; // "name=id,..."

	explicit ParamMidi(PatchParameter_base* p);

	void onParameterChanged(int32_t voice, const void* data, int32_t size) override;
	// an item of 'menu' was picked.
	void choose(int32_t menuId);
};

// the editor a parameter's value gets.
enum class ValueKind { None, Text, Choice, Tick };

// A parameter as the browser shows it.
struct ParameterViewModel
{
	const int32_t handle;

	// what the layout depends on.
	const bool canRename;
	const bool namesFile;  // has a browse button
	const bool writesFile; // the module writes the file: it is browsed for with a Save dialog
	const bool hasRange;  // a number: has Low and High
	const bool hasMidi;   // can be automated by MIDI
	const ValueKind valueKind;
	const bool valueMultiLine; // text or bytes, which can run to several lines

	ParamText name;
	ParamText hint;
	ParamText value;            // ValueKind::Text
	ParamField<int32_t> choice; // ValueKind::Choice: an id in 'choices'
	ParamText choices;          // "name=id,..."
	ParamField<bool> tick;      // ValueKind::Tick
	ParamFilePath filePath;     // namesFile
	ParamText low;              // hasRange
	ParamText high;
	ParamField<bool> ignoreProgramChange;
	ParamField<bool> isPrivate;
	ParamField<bool> stateful;
	ParamMidi midi;             // hasMidi

	explicit ParameterViewModel(PatchParameter_base* p);

	// a field's new value, from the model.
	void onParameterChanged(ParameterFieldType field, int32_t voice, const void* data, int32_t size);
};


struct PropertiesBrowserViewModel;

// A field of a module's, or of one of its pins, for a widget to bind to. A widget's entry is an edit: an undo step (see ModuleEdit.h).
// A widget can outlive its module, so an entry for a module no longer shown is dropped (E61).
template <typename T>
struct ModuleField : public gmpi_forms::State<T>
{
	// an entry does 'entered', while 'ofModule' is shown.
	void onEntry(const PropertiesBrowserViewModel& shownBy, const void* ofModule, std::function<void(const T&)> entered);
	// it shows this of 'source', a pin's default, kept current.
	void show(gmpi_forms::State<std::wstring>& source, std::function<T(const std::wstring&)> as);

	void request(const T& v) override;
	// a picker's entry, which comes when it closes, perhaps after this field is gone: dropped as request() drops one, and once the browser is gone.
	std::function<void(const T&)> requestLater() override;

private:
	std::function<void(const T&)> edit; // what an entry does
	const PropertiesBrowserViewModel* browser{};
	const void* module{}; // compared, never dereferenced: it may be dead
	gmpi_forms::StateRef<std::wstring> from;
};

// The editor a pin's value gets. None: its value isn't set here (it can't be, or a wire drives it), and its name has the row.
// NoEditor: a value with no editor, such as a transform.
enum class PinValueKind { None, NoEditor, Text, Choice, Tick, Color };

// The row a pin gets. Under a Style, a part of it is there or not: '+' adds it, '-' removes it.
enum class PinRowKind
{
	Value,   // its name, then its value
	Paint,   // a Fill or Stroke with a brush: the kind of paint and '-', then the brush's own pins
	NoPaint, // one with no brush: its name and '+'
	Glow,    // a Glow Radius: 'Glow' and '-', above its own row
	NoGlow,  // 'Glow' and '+', in place of its row
};

struct PinListViewModel;

// A pin as the browser shows it.
struct PinViewModel
{
	CPlug4* const pin;

	// what the layout depends on.
	const bool canRename;
	const PinValueKind valueKind;
	const bool valueMultiLine; // text or bytes, which can run to several lines
	const bool namesFile;      // has a browse button
	const bool writesFile;     // the module writes the file: it is browsed for with a Save dialog

	ModuleField<std::string> name;
	ModuleField<std::string> value;            // PinValueKind::Text: a number or text. Color: as hex
	ModuleField<int32_t> choice;               // PinValueKind::Choice: an id in 'choices'
	gmpi_forms::State<std::string> choices; // "name=id,..."
	ModuleField<bool> tick;                    // PinValueKind::Tick
	ModuleField<gmpi::drawing::Color> color;   // PinValueKind::Color: its swatch
	ModuleField<std::string> filePath;         // namesFile: the full path, for the browse dialog

	// As a part of a Style (see PinListViewModel).
	PinRowKind row = PinRowKind::Value;
	bool startsGroup{};                    // a line above it: a Style's fill, stroke and glow are groups
	std::function<void()> add;             // '+'
	std::function<void()> remove;          // '-'
	PinListViewModel* brush{};             // Paint: the brush's pins
	ModuleField<int32_t> paint;               // Paint: the brush's kind, an id in 'paints'
	gmpi_forms::State<std::string> paints; // "name=id,..."
	std::string otherBrush;                // Paint: a brush that is none of 'paints' is only named
	gmpi_forms::StateRef<std::wstring> radius; // Glow, NoGlow: watched, to list the pins again when it crosses zero

	PinViewModel(const PropertiesBrowserViewModel& browser, CUG* module, CPlug4* pin);
};

// A gradient's stop, as a row. A cell is null where the stop's pin isn't set here: a wire drives it.
struct StopViewModel
{
	PinViewModel* position{};
	PinViewModel* color{};
	std::function<void()> remove; // '-'
};

// A module's pins as the browser lists them: those with a row, in order.
// A Style, or a module styling the current one (its Style or Font, a Style's brushes), is listed as a drawing program shows it:
// in groups, each part there or not, without the settings of a part that isn't there.
struct PinListViewModel
{
	std::list<PinViewModel> pins;

	// such a gradient lists its stops after its pins, under a heading.
	bool listsStops{};
	std::function<void()> addStop; // '+'. Unset: another can't be added
	std::list<StopViewModel> stops;
};

// A Font or Style pin of the current module, with the module wired to it listed under its name.
struct SectionViewModel
{
	std::string name;             // the pin's
	std::function<void()> add;    // '+': none is wired, and one can be made
	std::function<void()> remove; // '-'
	PinListViewModel* pins{};     // the module wired to it. Null: none

	// a Style pin's four circles, where Use Style is installed: the styles published where the module can use one, the one it uses ticked. A choice applies one.
	bool listsStyles{};
	gmpi_forms::State<std::string> styles; // "name=id,...". Empty: none is published
	ModuleField<int32_t> style;            // -1: none of them
	std::optional<std::string> applied;    // a Use Style is wired: the name it looks up, shown in place of a Style's rows
};

// The current module's own fields, as the browser shows them.
struct ModuleViewModel
{
	const std::string type;           // its type's name
	ModuleField<std::string> name;    // an entry renames it

	// The Layout section: where it is on its panel. X and Y move it, W and H resize it (min 1px).
	const bool hasLayout;             // the panel view is the one in use, and it has a place there
	ModuleField<std::string> layoutX, layoutY, layoutW, layoutH;

	ModuleViewModel(const PropertiesBrowserViewModel& browser, CUG* module);
	// re-seed the Layout numbers: it was moved or resized on its panel.
	void refreshLayout();

private:
	CUG* const shown;
	gmpi_forms::StateRef<std::string> nameNow; // the module's name, which 'name' follows
};

// A style a page publishes: a Publish Style in its container, with the Style wired to it.
struct PublishedStyleViewModel
{
	ModuleField<std::string>* name{};    // what a Use Style looks it up by. Null: it isn't set here
	std::optional<PinViewModel> nameRow; // its own: a private pin has no row among the publisher's
	std::function<void()> remove;        // '-'
	PinListViewModel* pins{};            // the Style's, as a Style section lists them. Null: none is wired
};

// A container's page, as the browser shows it when nothing on its panel is selected: as a drawing program shows a page.
struct PageViewModel
{
	// what its panel shows behind its modules: an id in 'backgrounds'.
	ModuleField<int32_t> background;
	gmpi_forms::State<std::string> backgrounds; // "name=id,..."

	// what the layout depends on: a Brush has a colour. A choice of background has the view rebuilt.
	const bool hasBrush;
	ModuleField<std::string> color;           // as hex
	ModuleField<gmpi::drawing::Color> swatch; // and its swatch

	// the styles it publishes for the Use Styles on its panel, as a drawing program lists a page's. Listed by the browser.
	std::list<PublishedStyleViewModel> styles;
	std::function<void()> addStyle; // '+'. Unset: Publish Style isn't installed

	PageViewModel(const PropertiesBrowserViewModel& browser, CContainer* page);

private:
	gmpi_forms::StateRef<PanelBackground> backgroundNow; // the page's, which 'background' follows
	gmpi_forms::StateRef<std::string> colorNow;
	void showColor(const std::string& hex);
};

// a module's parameters, in the order they are listed.
std::multimap<std::wstring, PatchParameter_base*> parametersOf(CUG* module);

// The editor a parameter field gets: its datatype, but DT_ENUM for an int value with an enum list.
int editorDatatype(PatchParameter_base* p, ParameterFieldType field);
// a text parameter with a file extension set: it names a file. Every text parameter has the field, most leave it empty. (TODO: Text Entries connected to text-to-float show as having filename???)
bool namesFile(PatchParameter_base* p);
bool isNumeric(EPlugDataType dt);

// This bridges the Module from the SE notification system (Notifiable) with the GMPI-UI system (IObservableObject)
struct PropertiesBrowserViewModel : public gmpi_forms::IObservableObject, public Notifiable, public gmpi::api::IParameterObserver
{
	CDocOb* currentModule = {};
	std::vector<const void*> linkedModules; // other modules whose pins are shown: a Style, its brushes. Filled as they are listed.
	class CPatchManager* currentPatchManager = {};

	// BACKLOG E61 -- HAS THE MODULE AN EDIT CAPTURED OUTLIVED THE PANE'S
	// VIEW OF IT?
	//
	// A field's edit, and a button's action, capture the module (or one of its
	// pins) as a RAW POINTER, and a native text edit can outlive both. On macOS
	// GMPI_MAC_TextEdit::showAsync calls addRef() on ITSELF -- "self-extend
	// lifetime" -- and ~GMPI_MAC_TextEdit only removes the NSTextField from its
	// superview; it never calls dismissTextField. So tearing this pane's widgets
	// down does NOT dismiss an open field. It keeps first responder, and when the
	// user clicks away Cocoa sends textDidEndEditing, which commits into a lambda
	// whose captured module was freed some time earlier.
	//
	// That is the crash Jeff hit: delete a container while its child's pin-name
	// field is open, then finish the edit --
	//   PropertiesBrowser::Body()::$_13 <- GMPI_MAC_TextEdit::dismissTextField
	//   <- -[NSTextField textDidEndEditing:]
	// EXC_BAD_ACCESS with a pointer-authentication failure, which is the
	// signature of a call through freed memory rather than through a null.
	//
	// COMPARING IS SAFE WHERE DEREFERENCING IS NOT. This only ever compares
	// addresses; it never touches `module`. OM_DELETE sets currentModule to
	// nullptr at the last moment the module is still valid (SynthEditLib#64), so
	// a freed module can no longer equal it and every edit declines.
	// #64's guard and this one are the same fix seen from two ends, which is why
	// "the pane still shows the dead child" was never merely cosmetic.
	//
	// THE RESIDUAL, STATED BECAUSE IT IS REAL: if the allocator hands the same
	// address to a NEW module and that module becomes the one on show, this would
	// wrongly allow the edit. Closing that needs a re-resolvable handle rather
	// than a pointer, and EditorLib has no handle->module lookup today. Recorded
	// on E61 rather than left implicit.
	bool shows(const void* module) const
	{
		return module && (static_cast<const void*>(currentModule) == module || static_cast<const void*>(currentPage) == module
			|| std::find(linkedModules.begin(), linkedModules.end(), module) != linkedModules.end());
	}

	// expires with it: a picker that answers after it is gone asks nothing.
	std::weak_ptr<void> lifetime() const { return alive; }

	// List all that is shown of the current module, as it is now. Any widget bound to what was listed is gone first.
	void list();

	// The current module's own fields. None: there is no module.
	std::optional<ModuleViewModel> current;
	Notifier* layoutContainer = {}; // the container watched for the module's moves on its panel

	// The page shown: a container's panel, clicked where nothing is. None while a module is shown.
	CContainer* currentPage = {};
	// its fields. None: no page is shown.
	std::optional<PageViewModel> page;

	// The current module's parameters, in the order they are listed.
	std::list<ParameterViewModel> parameters;
	// list them as they are now. Any widget bound to the old ones is gone first.
	void listParameters();

	// The pins listed, of each module shown: the current one, and those linked to it.
	std::map<CUG*, PinListViewModel> pins;
	// list the current module's, and its sections, as they are now. Any widget bound to the old ones is gone first.
	void listPins();
	// the current module's own. Null: there is no module.
	PinListViewModel* ownPins{};
	// a module's, listed if they aren't yet.
	PinListViewModel& pinsOf(CUG* module);
	// one of them, by name. Null for none.
	PinViewModel* pinNamed(CUG* module, const wchar_t* name);
	// re-seed their names from the model: a rename can come from this form, another view, or a tied IO pin.
	void refreshPinNames();

	// The modules wired to the current module's Font pins, then to its Style pins: as a drawing program shows text's typography,
	// then a shape's fill and stroke. And each such pin with none, where one can be made.
	std::list<SectionViewModel> sections;

	// The font families a Font's Family is chosen from, as the drawing system lists them: the view's. Unset, a Family is typed.
	std::function<const std::vector<std::string>&()> installedFonts;

	// Set by the view: rebuild at the next paint. For a change an entry makes, whose editor invalidateView() would destroy under it.
	std::function<void()> invalidateViewLater;

	// An edit that deletes modules empties the browser, and its module is shown again. Meanwhile the view keeps its place.
	bool reshowing{};

	~PropertiesBrowserViewModel();

	// The view drops its widgets at once, and builds them again at its next paint. What was listed for them is forgotten.
	void invalidateView()
	{
		ObjectWillChange();
		current.reset();
		page.reset();
		parameters.clear();
		linkedModules.clear();
		ownPins = {};
		pins.clear();
		sections.clear();
	}

	void OnNotify(Notifier* sender, int lHint, void* pHint = 0) override;

	// IParameterObserver
	gmpi::ReturnCode setParameter(int32_t parameterHandle, gmpi::Field fieldId, int32_t voice, int32_t size, const uint8_t* data) override;

	GMPI_QUERYINTERFACE_METHOD(gmpi::api::IParameterObserver);
	GMPI_REFCOUNT_NO_DELETE

private:
	std::shared_ptr<char> alive = std::make_shared<char>(); // see lifetime()

	// a module, or a page. Neither: the browser is empty.
	void showProperties(CDocOb* module, CContainer* shownPage);
	void listPageStyles();
	void listPublishedStyles(SectionViewModel& section, CUG* module, IPlug* pin, CUG* source);

	// the Layout section came or went: a switch of view, or the module was given its place on the panel. The rebuild waits: an edit may be under way.
	void followLayout();
	void keepShowing(const std::function<bool(CDocOb* shown)>& edit);
	// '-' on a Font or Style section, a Fill or Stroke, or a gradient's stop.
	void removeWired(IPlug* pin, const char* objectClass);
	// a Fill's or Stroke's brush becomes one of this kind.
	void setPaint(IPlug* pin, int32_t kind);
};

template <typename T>
void ModuleField<T>::onEntry(const PropertiesBrowserViewModel& shownBy, const void* ofModule, std::function<void(const T&)> entered)
{
	browser = &shownBy;
	module = ofModule;
	edit = std::move(entered);
}

template <typename T>
void ModuleField<T>::show(gmpi_forms::State<std::wstring>& source, std::function<T(const std::wstring&)> as)
{
	from.addObserver([this, as]() { this->set(as(from.get())); });
	from.setSource(&source);
	this->set(as(source.get()));
}

template <typename T>
void ModuleField<T>::request(const T& v)
{
	if (!edit || !browser || !browser->shows(module))
		return;

	const auto entered = edit; // it may list the pins again, this field gone
	entered(v);
}

template <typename T>
std::function<void(const T&)> ModuleField<T>::requestLater()
{
	if (!edit || !browser)
		return {};

	return [shownBy = browser, lives = browser->lifetime(), ofModule = module, entered = edit](const T& v)
		{
			if (!lives.expired() && shownBy->shows(ofModule))
				entered(v);
		};
}
