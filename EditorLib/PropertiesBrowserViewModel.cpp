#include "PropertiesBrowserViewModel.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>
#include <string_view>
#include <utility>
#include "Application.h"
#include "CUG.h"
#include "CLine2.h"
#include "CContainer.h"
#include "PatchManager.h"
#include "Notify_msg.h"
#include "midi_defs.h" // ControllerType
#include "UgDatabase.h"
#include "SynthEditDocBase.h" // SelectedViewType

namespace
{
	// a float edit is a no-op when it parses to the stored value, or to the rounded text that was displayed.
	template<typename T>
	bool isUnchangedEdit(T stored, T typed)
	{
		return typed == stored || typed == static_cast<T>(atof(NiceDoubleToString(stored).c_str()));
	}

	// shortest decimal that round-trips, with no exponent, for the saved default.
	std::string fullPrecisionString(double v)
	{
		char buf[400]; // fixed notation of a tiny double is long
		const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed);
		return { buf, r.ptr };
	}

	// what a Fill or Stroke can be painted with, in the order they are listed (ids from 1).
	const wchar_t* const kPaintModuleIds[] = { kSolidBrushModuleId, kLinearGradientModuleId, kRadialGradientModuleId };
	const char* const kPaintNames[] = { "Solid", "Linear Gradient", "Radial Gradient" };

	// Which installed font a Font's Family (CSS's font-family: "Inter, 'Segoe UI', Arial") comes to: the first of
	// them that is installed, else Arial. As an index from 1, 0 = none.
	int32_t familyInUse(const std::wstring& familyList, const std::vector<std::string>& installed)
	{
		const auto find = [&installed](std::string name) -> int32_t
			{
				const auto lower = [](std::string& text) { for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
				lower(name);

				for (size_t i = 0; i < installed.size(); ++i)
				{
					auto candidate = installed[i];
					lower(candidate);
					if (candidate == name)
						return static_cast<int32_t>(i) + 1;
				}
				return 0;
			};

		const auto list = WStringToUtf8(familyList);
		for (size_t start = 0; start <= list.size();)
		{
			auto end = list.find(',', start);
			if (end == std::string::npos)
				end = list.size();

			const auto name = list.substr(start, end - start);
			constexpr const char* trim = " \t\"'";
			if (const auto first = name.find_first_not_of(trim); first != std::string::npos)
			{
				if (const auto found = find(name.substr(first, name.find_last_not_of(trim) + 1 - first)))
					return found;
			}
			start = end + 1;
		}
		return find("Arial");
	}
}

bool isNumeric(EPlugDataType dt)
{
	switch (dt)
	{
	case DT_BOOL:
	case DT_INT:
	case DT_INT64:
	case DT_FLOAT:
	case DT_DOUBLE:
	case DT_FSAMPLE:
		return true;
	default:
		return false;
	}
}

// Convert FT_AUTOMATION integer value to display string.
std::string AutomationToDisplayString(int32_t automation)
{
	if (automation == ControllerType::Learn)
		return "Learn..."; // armed, waiting for the next incoming controller

	if (automation < 0)
		return "<none>";

	const int controllerType = automation >> 24;
	const int controllerNumber = automation & 0xFFFF;

	struct ControllerInfo { const char* name; int id; bool showNumber; int numberMask; };
	static const ControllerInfo controllerInfo[] =
	{
		{ "<none>",					-1, false, 0 },
		{ "CC",						2,  true,  0x7F },
		{ "RPN",					3,  true,  0x3FFF },
		{ "NRPN",					4,  true,  0x3FFF },
		{ "SYSEX",					5,  false, 0 },
		{ "Poly Trigger",			24, true,  0x7F },
		{ "Poly Gate",				20, true,  0x7F },
		{ "Poly Pitch",				19, true,  0x7F },
		{ "Poly Velocity Key On",	21, true,  0x7F },
		{ "Poly Velocity Key Off",	22, true,  0x7F },
		{ "Poly Aftertouch",		23, true,  0x7F },
		{ "Voice ID",				27, false, 0 },
		{ "Bender",					6,  false, 0 },
		{ "Channel Pressure",		7,  false, 0 },
		{ "GlideStartPitch",		18, false, 0 },
	};

	for (const auto& info : controllerInfo)
	{
		if (info.id == controllerType)
		{
			if (info.showNumber)
				return std::format("{} {}", info.name, controllerNumber & info.numberMask);
			else
				return info.name;
		}
	}

	return "<unknown>";
}

ParamMidi::ParamMidi(PatchParameter_base* p) : ParamObserver(p, FT_AUTOMATION), menu("Learn=1,Unlearn,Edit...")
{
	if (!p)
		return;

	const auto now = p->GetValue(FT_AUTOMATION);
	onParameterChanged(0, now.data(), static_cast<int32_t>(now.size()));
}

void ParamMidi::onParameterChanged(int32_t, const void* data, int32_t size)
{
	set(AutomationToDisplayString(RawToValue<int32_t>(data, size)));
}

// the parameter acts on it: it learns, unlearns or opens the MIDI dialog.
void ParamMidi::choose(int32_t menuId)
{
	if (parameter)
		parameter->SetValue(RawView(menuId), FT_MENU_SELECTION);
}

ParamFilePath::ParamFilePath(PatchParameter_base* p) : ParamObserver(p, FT_VALUE)
{
	if (!p)
		return;

	const auto now = p->GetValue(FT_VALUE);
	onParameterChanged(0, now.data(), static_cast<int32_t>(now.size()));
}

void ParamFilePath::onParameterChanged(int32_t, const void* data, int32_t size)
{
	const auto extension = (std::wstring)parameter->GetValue(FT_FILE_EXTENSION);
	auto app = parameter->getPatchManager()->Application();

	set(WStringToUtf8(app->ResolveFilename(RawToValue<std::wstring>(data, size), extension)));
}

void ParamFilePath::request(const std::string& fullPath)
{
	if (!parameter)
		return;

	const auto extension = WStringToUtf8((std::wstring)parameter->GetValue(FT_FILE_EXTENSION));
	auto app = parameter->getPatchManager()->Application();

	const auto shortened = Utf8ToWstring(app->ShortenFilename(fullPath, extension));
	editParameterField(parameter, FT_VALUE, RawView(shortened));
}

// Format the raw value into the textbox's display string. Driven by 'data' (not a re-fetch),
// keyed on the datatype captured at bind time.
void ParamText::onParameterChanged(int32_t, const void* data, int32_t size)
{
	switch (datatype)
	{
	case DT_INT:
		set(std::to_string(RawToValue<int32_t>(data, size)));
		break;

	case DT_INT64:
		set(std::to_string(RawToValue<int64_t>(data, size)));
		break;

	case DT_FLOAT:
		set(NiceDoubleToString(RawToValue<float>(data, size)));
		break;

	case DT_DOUBLE:
		set(NiceDoubleToString(RawToValue<double>(data, size)));
		break;

	case DT_TEXT:
		set(WStringToUtf8(RawToValue<std::wstring>(data, size)));
		break;

	case DT_STRING_UTF8:
		set(RawToValue<std::string>(data, size));
		break;

	case DT_BLOB:
	case DT_OBJECT:
	{
		std::string result;
		if (size > 256)
		{
			result = "<large blob>";
		}
		else
		{
			// convert to hex string.
			result.reserve(size * 3);
			const auto* bytes = static_cast<const uint8_t*>(data);
			for (int i = 0; i < size; ++i)
				result += std::format("{:02X} ", bytes[i]);

			if (!result.empty())
				result.pop_back(); // remove trailing space
		}

		set(result);
	}
	break;

	default:
		break;
	}
}

namespace
{
	// Strip a leading '#' or '0x'/'0X' and validate a user-typed colour hex, returning a
	// canonical uppercase RRGGBB / AARRGGBB string, or "" if it isn't valid 6- or 8-digit hex.
	std::string normalizeHexColor(std::string s)
	{
		const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
		size_t b = 0, e = s.size();
		while (b < e && isSpace(s[b])) ++b;
		while (e > b && isSpace(s[e - 1])) --e;
		s = s.substr(b, e - b);

		if (!s.empty() && s.front() == '#') s.erase(0, 1);
		if (s.size() >= 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.erase(0, 2);

		if (s.size() != 6 && s.size() != 8) return {};

		std::string out;
		for (char c : s)
		{
			if (c >= '0' && c <= '9') out += c;
			else if (c >= 'A' && c <= 'F') out += c;
			else if (c >= 'a' && c <= 'f') out += static_cast<char>(c - 'a' + 'A');
			else return {}; // not a hex digit
		}
		return out;
	}

	// Format a colour as a canonical uppercase hex string — RRGGBB when opaque, else AARRGGBB
	// (alpha in the high byte, matching colorFromHexString). Channels are linear-light, so
	// re-encode each to sRGB 8-bit (the inverse of colorFromHex's decode) for a lossless round-trip.
	std::string colorToHex(gmpi::drawing::Color c)
	{
		const int r = gmpi::drawing::linearPixelToSRGB(c.r);
		const int g = gmpi::drawing::linearPixelToSRGB(c.g);
		const int b = gmpi::drawing::linearPixelToSRGB(c.b);
		if (c.a >= 0.999f)
			return std::format("{:02X}{:02X}{:02X}", r, g, b);
		const int a = static_cast<int>(std::lround(c.a * 255.0f));
		return std::format("{:02X}{:02X}{:02X}{:02X}", a, r, g, b);
	}

	// a colour typed or picked. Text that isn't 6- or 8-digit hex leaves the stored value as it is.
	void editColor(CPlug4* pin, const std::string& text)
	{
		const auto hex = normalizeHexColor(text);
		if (hex.empty())
			return;

		const auto newValue = Utf8ToWstring(hex);
		if (newValue != pin->GetDefault())
			editDefault(pin, newValue);
	}
}

PropertiesBrowserViewModel::~PropertiesBrowserViewModel()
{
	if (currentPatchManager)
		currentPatchManager->UnRegisterGui2(static_cast<gmpi::api::IParameterObserver*>(this));
}

void PropertiesBrowserViewModel::showProperties(CDocOb* module, CContainer* shownPage)
{
	if (module == currentModule && shownPage == currentPage)
		return;

	currentModule = module;
	currentPage = shownPage;

	auto cug = dynamic_cast<CUG*>(currentModule);
	auto newPm = cug ? cug->get_patch_manager() : nullptr;
	if (newPm != currentPatchManager)
	{
		if (currentPatchManager)
			currentPatchManager->UnRegisterGui2(static_cast<gmpi::api::IParameterObserver*>(this));

		currentPatchManager = newPm;

		if (currentPatchManager)
			currentPatchManager->RegisterGui2(static_cast<gmpi::api::IParameterObserver*>(this));
	}

	// Watch the module's container so the layout States track panel moves/resizes.
	// Watched regardless of view type (costs nothing); the Layout section binds the
	// States only when the panel view is showing. A page is watched for its deletion.
	{
		Notifier* newContainer = shownPage ? shownPage : (cug ? cug->Container() : nullptr); // main view has null container
		if (newContainer != layoutContainer)
		{
			if (layoutContainer)
				layoutContainer->UnRegisterObserver(this);

			layoutContainer = newContainer;

			if (layoutContainer)
				layoutContainer->RegisterObserver(this);
		}
	}

	invalidateView();
}

void PropertiesBrowserViewModel::OnNotify(Notifier* sender, int lHint, void* pHint)
{
	switch (lHint)
	{
	case OM_SHOW_PROPERTIES:
		showProperties(reinterpret_cast<CDocOb*>(pHint), nullptr);
		break;

	case OM_SHOW_PAGE_PROPERTIES:
		showProperties(nullptr, reinterpret_cast<CContainer*>(pHint));
		break;

	case OM_BROWSER_FONT_SIZE_CHANGED:
	{
		// Row heights and font sizes are chosen in Body(), so the new preference only
		// reaches the screen through a rebuild.
		invalidateView();
	}
	break;

	case OM_ONCHANGE_CHILD_POSITION_PANEL:
	{
		// current module moved/resized on the panel (dragged in the editor, or a committed
		// edit in a layout field). Only writes States — never invalidateView(), which would
		// synchronously destroy the very text editor whose commit fired this.
		if (pHint == (void*)currentModule && current)
		{
			current->refreshLayout();
			followLayout(); // it may have just been given its place
		}
	}
	break;

	case OM_SELECTED_VIEW_CHANGED:
		followLayout(); // the Layout section is the panel view's
		break;

	case OM_NAME_CHANGE:
	{
		// a pin was renamed (this form's field, another view, or a tied IO pin propagating).
		// pHint doesn't identify the pin, so re-seed all of them. States only — see above.
		refreshPinNames();
	}
	break;

	case OM_ADD_CHILD:
	case OM_REMOVE_CHILD:
	{
		// A wire was added or removed in the watched container. If it touches the current
		// module, the pin rows' composition changes (a newly wired pin hides its value
		// editor, a disconnected one shows it again, autoduplicating modules grow/lose
		// pins) — that needs a rebuild; States can't add or remove rows. Safe here, unlike
		// mid-commit: wire changes originate on the structure view, never from inside one
		// of this form's own edit commits. The actual rebuild is deferred to the next
		// paint, by which time the connect/disconnect (including pin add/remove) is done.
		auto line = dynamic_cast<CLine2*>(reinterpret_cast<CDocOb*>(pHint));
		if (line && line->FromPlug && line->ToPlug)
		{
			if (shows(line->FromPlug->UG()) || shows(line->ToPlug->UG()))
				invalidateView();
		}
		else if (currentPage && publishesStyle(reinterpret_cast<CDocOb*>(pHint)))
		{
			invalidateView(); // one of the page's styles came or went
		}
	}
	break;

	case OM_DELETE:
	{
		// the watched container is being destroyed. Unregistering here is mandatory:
		// ~Notifier's NotifySafe(OM_DELETE) loops until each observer removes itself.
		if (sender == layoutContainer)
		{
			// currentModule lives INSIDE this container -- OM_SHOW_PROPERTIES sets the
			// two together, layoutContainer = cug->Container() -- and it is about to be
			// freed. ~CContainer sends this notify FIRST, then DeleteAll(), which frees
			// each child with a bare `delete d` and never calls OnDelete(); so no child
			// ever sends the OM_SHOW_PROPERTIES(nullptr) that clears the pane on the
			// ordinary single-module delete path. This notify is the last moment
			// currentModule is still valid.
			//
			// #59 closes this for a container that OWNS a patch manager, from
			// ~CPatchManager. A container with none never reaches that line at all --
			// `if (m_patch_manager) delete m_patch_manager;` -- and that leaf case is
			// exactly what #59's comment says it does not fix. TIDE BACKLOG E47.
			//
			// Cleared, not invalidated: #59 does the same for the neighbouring case,
			// and a repaint driven from inside a destructor is more than removing a
			// dangling pointer requires.
			currentModule = nullptr;
			currentPage = nullptr; // or it is this container

			if (currentPatchManager)
			{
				currentPatchManager->UnRegisterGui2(static_cast<gmpi::api::IParameterObserver*>(this));
				currentPatchManager = nullptr;
			}

			layoutContainer->UnRegisterObserver(this);
			layoutContainer = nullptr;

			// BACKLOG E61 -- AND STOP SHOWING IT. #64 stopped at the pointer, saying
			// "a repaint driven from inside a destructor is more than removing a
			// dangling pointer requires", and the pane went on rendering the dead
			// module's fields -- Jeff: "why are we even showing the deleted modules
			// properties in the first place?". That stale display is what handed the
			// user a live text edit over freed memory (the E61 crash, reproduced
			// 2026-08-28 and stopped by the moduleStillShown guards).
			//
			// The caution turns out to be answerable, not wrong: invalidateView()
			// synchronously runs only OnModelWillChange -- clear() plus redraw() --
			// and Body() does NOT re-run here. It reruns at the NEXT PAINT, after
			// this destructor has finished, sees currentModule == nullptr, and
			// returns before building anything: the blank pane is its ordinary
			// launch state. clear() destroys only the pane's own widgets, which
			// reference the pane's own States, not the dying container; and E61
			// established the one thing teardown does NOT do -- dismiss a live
			// native field -- which is exactly why the commit guards must stay even
			// with this repaint in place. The two are one fix: the guard makes a
			// stale commit safe, this makes the stale display not exist.
			invalidateView();
		}
	}
	break;
	}
}

namespace
{
// The Layout section's numbers: X and Y move a module's panel rect, W and H resize it (min 1px).
enum class PanelRectField { X, Y, W, H };

// non-panel modules have an empty one.
bool hasPanelRect(CUG* module)
{
	const auto r = module->getViewObRect(CF_PANEL_VIEW);
	return (r.right > r.left) && (r.bottom > r.top);
}

std::string panelRectText(CUG* module, PanelRectField field)
{
	const auto r = module->getViewObRect(CF_PANEL_VIEW);
	switch (field)
	{
	case PanelRectField::X: return std::to_string(r.left);
	case PanelRectField::Y: return std::to_string(r.top);
	case PanelRectField::W: return std::to_string(r.right - r.left);
	default:                return std::to_string(r.bottom - r.top);
	}
}

// the panel view is the one in use, and the module has a place there.
bool showsLayout(CUG* module)
{
	return module->Document() && module->Document()->SelectedViewType == CF_PANEL_VIEW && hasPanelRect(module);
}

void editPanelRect(CUG* module, PanelRectField field, const std::string& text)
{
	auto r = module->getViewObRect(CF_PANEL_VIEW);
	const int v = atoi(text.c_str());

	switch (field)
	{
	case PanelRectField::X: { const int w = r.right - r.left; r.left = v; r.right = v + w; } break; // keeps its size
	case PanelRectField::Y: { const int h = r.bottom - r.top; r.top = v; r.bottom = v + h; } break;
	case PanelRectField::W: r.right = r.left + std::max(1, v); break;
	case PanelRectField::H: r.bottom = r.top + std::max(1, v); break;
	}

	// setViewObRect no-ops if unchanged, else sets the modified flag, repaints the panel, and notifies the view-model,
	// which re-seeds all four layout numbers.
	setPanelRect(module, r);
}
}

ModuleViewModel::ModuleViewModel(const PropertiesBrowserViewModel& browser, CUG* module)
	: type(WStringToUtf8(std::wstring(GetName(module->getType()))))
	, hasLayout(showsLayout(module))
	, shown(module)
{
	name.onEntry(browser, module, [module](const std::string& entry) { renameModule(module, entry); });
	nameNow.addObserver([this] { name.set(nameNow.get()); });
	nameNow.setSource(&module->name);
	name.set(module->name.get());

	// a number typed moves or resizes it. This rebuilds nothing: the editor is mid-entry.
	const auto number = [&](ModuleField<std::string>& of, PanelRectField which)
		{
			of.onEntry(browser, module, [module, which, &of](const std::string& text)
				{
					editPanelRect(module, which, text);
					of.set(panelRectText(module, which)); // an unchanged rect sends no notification, so correct what is shown regardless
				});
		};
	number(layoutX, PanelRectField::X);
	number(layoutY, PanelRectField::Y);
	number(layoutW, PanelRectField::W);
	number(layoutH, PanelRectField::H);

	refreshLayout();
}

void ModuleViewModel::refreshLayout()
{
	layoutX.set(panelRectText(shown, PanelRectField::X));
	layoutY.set(panelRectText(shown, PanelRectField::Y));
	layoutW.set(panelRectText(shown, PanelRectField::W));
	layoutH.set(panelRectText(shown, PanelRectField::H));
}

PageViewModel::PageViewModel(const PropertiesBrowserViewModel& browser, CContainer* page)
	: hasBrush(page->background.get() == PanelBackground::Brush)
{
	constexpr auto isDefault = static_cast<int32_t>(PanelBackground::Default);
	constexpr auto isBrush = static_cast<int32_t>(PanelBackground::Brush);
	backgrounds.set(std::format("Default={},Brush={}", isDefault, isBrush));

	background.onEntry(browser, page, [page](const int32_t& id)
		{
			if (id == isDefault || id == isBrush)
				setPageBackground(page, static_cast<PanelBackground>(id));
		});
	color.onEntry(browser, page, [page](const std::string& text)
		{
			if (const auto hex = normalizeHexColor(text); !hex.empty())
				setPageBackgroundColor(page, hex);
		});
	swatch.onEntry(browser, page, [page](const gmpi::drawing::Color& picked) { setPageBackgroundColor(page, colorToHex(picked)); });

	// they follow the page, however it is set. The colour row comes and goes with a Brush: that is a rebuild.
	backgroundNow.addObserver([this, &browser]
		{
			const auto now = backgroundNow.get();
			background.set(static_cast<int32_t>(now));
			if ((now == PanelBackground::Brush) != hasBrush && browser.invalidateViewLater)
				browser.invalidateViewLater();
		});
	backgroundNow.setSource(&page->background);
	background.set(static_cast<int32_t>(page->background.get()));

	colorNow.addObserver([this] { showColor(colorNow.get()); });
	colorNow.setSource(&page->backgroundColor);
	showColor(page->backgroundColor.get());
}

void PageViewModel::showColor(const std::string& hex)
{
	color.set(hex);
	swatch.set(gmpi::drawing::colorFromHexString(normalizeHexColor(hex)));
}

void PropertiesBrowserViewModel::followLayout()
{
	const auto module = dynamic_cast<CUG*>(currentModule);
	if (current && module && current->hasLayout != showsLayout(module) && invalidateViewLater)
		invalidateViewLater();
}

void PropertiesBrowserViewModel::list()
{
	current.reset();
	if (auto module = dynamic_cast<CUG*>(currentModule))
		current.emplace(*this, module);

	page.reset();
	if (currentPage)
		page.emplace(*this, currentPage);

	listParameters();
	listPins();
	listPageStyles();
}

void PropertiesBrowserViewModel::refreshPinNames()
{
	for (auto& [module, listed] : pins)
	{
		if (!shows(module))
			continue; // it may be dead

		// the module's live pins: one listed may be gone.
		for (auto pin : module->Plugs)
		{
			for (auto& shown : listed.pins)
			{
				if (shown.pin == pin)
					shown.name.set(WStringToUtf8(pin->getName()));
			}
		}
	}
}

// handle parameter update by dirtying relevant view.
gmpi::ReturnCode PropertiesBrowserViewModel::setParameter(int32_t handle, gmpi::Field pfield, int32_t voice, int32_t size, const uint8_t* data)
{
	const auto field = static_cast<ParameterFieldType>(pfield);

	for (auto& parameter : parameters)
	{
		if (parameter.handle == handle)
			parameter.onParameterChanged(field, voice, data, size);
	}

	return gmpi::ReturnCode::Ok;
}

namespace
{
// a number: it has a Low and a High.
bool isRanged(int datatype)
{
	return DT_FLOAT == datatype || DT_DOUBLE == datatype || DT_INT == datatype || DT_INT64 == datatype;
}

ValueKind valueKindOf(int datatype)
{
	switch (datatype)
	{
	case DT_ENUM:
		return ValueKind::Choice;

	case DT_BOOL:
		return ValueKind::Tick;

	case DT_TEXT:
	case DT_STRING_UTF8:
	case DT_FLOAT:
	case DT_DOUBLE:
	case DT_INT:
	case DT_INT64:
	case DT_BLOB:
	case DT_OBJECT:
		return ValueKind::Text;

	default:
		return ValueKind::None;
	}
}

// text or bytes run to several lines. A number or a file name is one.
bool runsToLines(PatchParameter_base* p)
{
	const auto datatype = editorDatatype(p, FT_VALUE);
	return DT_BLOB == datatype || DT_OBJECT == datatype || ((DT_TEXT == datatype || DT_STRING_UTF8 == datatype) && !namesFile(p));
}

// bytes typed as hex, spaces ignored. None where a digit isn't hex.
std::optional<std::vector<uint8_t>> bytesFromHex(const std::string& hex)
{
	const auto digit = [](char c) -> int
		{
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			return -1;
		};

	std::vector<uint8_t> bytes;
	bytes.reserve(hex.size() / 2);

	for (size_t i = 0; i < hex.size(); )
	{
		while (i < hex.size() && hex[i] == ' ')
			++i;

		if (i + 1 >= hex.size())
			break;

		const int hi = digit(hex[i]);
		const int lo = digit(hex[i + 1]);
		if (hi < 0 || lo < 0)
			return {};

		bytes.push_back(static_cast<uint8_t>((hi << 4) | lo));
		i += 2;
	}
	return bytes;
}

// the parameter, for a field it has.
PatchParameter_base* when(bool has, PatchParameter_base* p)
{
	return has ? p : nullptr;
}
}

ParamText::ParamText(PatchParameter_base* p, ParameterFieldType field) : ParamObserver(p, field)
{
	if (!p)
		return;

	p->GetDatatype(field, &datatype);

	const auto now = p->GetValue(field);
	onParameterChanged(0, now.data(), static_cast<int32_t>(now.size()));
}

// What was typed becomes the field's value. Text that isn't one (bad hex, a number that reads the same) changes nothing.
void ParamText::request(const std::string& text)
{
	if (!parameter)
		return;

	const auto edit = [this](RawView value) { editParameterField(parameter, fieldType, value); };

	switch (datatype)
	{
	case DT_INT:
		edit(RawView(static_cast<int32_t>(atoi(text.c_str()))));
		break;

	case DT_INT64:
		edit(RawView(static_cast<int64_t>(atoll(text.c_str()))));
		break;

	case DT_FLOAT:
	{
		const auto typed = static_cast<float>(atof(text.c_str()));
		if (!isUnchangedEdit((float)parameter->GetValue(fieldType), typed))
			edit(RawView(typed));
	}
	break;

	case DT_DOUBLE:
	{
		const auto typed = atof(text.c_str());
		if (!isUnchangedEdit((double)parameter->GetValue(fieldType), typed))
			edit(RawView(typed));
	}
	break;

	case DT_TEXT:
		edit(RawView(Utf8ToWstring(text)));
		break;

	case DT_STRING_UTF8:
		edit(RawView(text));
		break;

	case DT_BLOB:
	case DT_OBJECT:
		if (const auto bytes = bytesFromHex(text))
			edit(RawView(*bytes));
		break;

	default:
		assert(false);
		break;
	}
}

ParameterViewModel::ParameterViewModel(PatchParameter_base* p)
	: handle(p->Handle())
	, canRename(p->can_rename())
	, namesFile(::namesFile(p))
	, writesFile(p->isFilenameWritable())
	, hasRange(isRanged(editorDatatype(p, FT_VALUE)))
	// a list (List Entry) takes a controller too: the CC picks an item.
	, hasMidi(isNumeric(static_cast<EPlugDataType>(editorDatatype(p, FT_VALUE))) || DT_ENUM == editorDatatype(p, FT_VALUE))
	, valueKind(valueKindOf(editorDatatype(p, FT_VALUE)))
	, valueMultiLine(runsToLines(p))
	, name(p, FT_SHORT_NAME)
	, hint(p, FT_HINT)
	, value(when(ValueKind::Text == valueKind, p), FT_VALUE)
	, choice(when(ValueKind::Choice == valueKind, p), FT_VALUE)
	, choices(when(ValueKind::Choice == valueKind, p), FT_ENUM_LIST)
	, tick(when(ValueKind::Tick == valueKind, p), FT_VALUE)
	, filePath(when(namesFile, p))
	, low(when(hasRange, p), FT_RANGE_LO)
	, high(when(hasRange, p), FT_RANGE_HI)
	, ignoreProgramChange(p, FT_IGNORE_PROGRAM_CHANGE)
	, isPrivate(p, FT_PRIVATE)
	, stateful(p, FT_STATEFUL)
	, midi(when(hasMidi, p))
{
}

void ParameterViewModel::onParameterChanged(ParameterFieldType field, int32_t voice, const void* data, int32_t size)
{
	ParamObserver* const fields[] = { &name, &hint, &value, &choice, &choices, &tick, &filePath, &low, &high, &ignoreProgramChange, &isPrivate, &stateful, &midi };

	for (auto* shown : fields)
	{
		if (shown->parameter && shown->fieldType == field)
			shown->onParameterChanged(voice, data, size);
	}
}

void PropertiesBrowserViewModel::listParameters()
{
	parameters.clear();

	if (auto module = dynamic_cast<CUG*>(currentModule))
	{
		for (auto& [name, parameter] : parametersOf(module))
			parameters.emplace_back(parameter);
	}
}

namespace
{
// a pin the browser lists.
bool hasRow(IPlug* pin)
{
	return !(pin->DisableIfNotConnected() || (!pin->can_rename() && !pin->can_set_value()));
}

// A connected pin's value is driven by its wire, so it isn't edited here. An editable (settable) output sets its own.
bool valueDrivenByWire(IPlug* pin)
{
	return pin->HasActiveConnections() && !pin->isSettableOutput();
}

bool isFilenamePin(IPlug* pin)
{
	return (pin->getDatatype() == DT_TEXT || pin->getDatatype() == DT_STRING_UTF8) && pin->is_filename();
}

bool isColorPin(IPlug* pin)
{
	return pin->getDatatype() == DT_STRUCT && pin->getClassName() == "color";
}

bool isNumber(EPlugDataType datatype)
{
	return DT_INT == datatype || DT_INT64 == datatype || DT_FLOAT == datatype || DT_DOUBLE == datatype || DT_FSAMPLE == datatype;
}

// A Font's Family is chosen from the fonts installed, where they can be listed.
bool choosesFont(const PropertiesBrowserViewModel& browser, CUG* module, IPlug* pin)
{
	return module->getType()->UniqueId() == kFontModuleId && pin->getName() == L"Family" && pin->getDatatype() == DT_STRING_UTF8
		&& pin->can_set_value() && !pin->HasActiveConnections()
		&& browser.installedFonts && !browser.installedFonts().empty();
}

PinValueKind valueKindOf(const PropertiesBrowserViewModel& browser, CUG* module, IPlug* pin)
{
	if (!pin->can_set_value() || valueDrivenByWire(pin))
		return PinValueKind::None;

	if (choosesFont(browser, module, pin))
		return PinValueKind::Choice;

	switch (pin->getDatatype())
	{
	case DT_ENUM:
		return PinValueKind::Choice;

	case DT_BOOL:
		return PinValueKind::Tick;

	case DT_STRUCT:
		return isColorPin(pin) ? PinValueKind::Color : PinValueKind::NoEditor;

	default:
		return PinValueKind::Text;
	}
}

// A Style's glow is there or not, as its fill and stroke are: a radius of zero is none.
bool isGlowRadius(IPlug* pin)
{
	return pin->getName() == L"Glow Radius" && pin->getDatatype() == DT_FLOAT && !pin->HasActiveConnections();
}

bool isGlowSetting(IPlug* pin)
{
	return pin->getName().starts_with(L"Glow");
}

bool hasGlow(const std::wstring& radius)
{
	return atof(WStringToUtf8(radius).c_str()) > 0.0;
}

// a stroke's settings mean nothing without a stroke.
bool isStroke(IPlug* pin)
{
	return takesObject(pin, "brush") && pin->getName() == L"Stroke";
}

bool isStrokeSetting(IPlug* pin)
{
	return pin->getName() == L"Stroke Width" || pin->getName() == L"Cap";
}

bool moduleInstalled(const wchar_t* typeId)
{
	return ModuleFactory()->GetById(typeId) != nullptr;
}

// The kinds of paint a Fill or Stroke can be, as a combo lists them: those installed, ids from 1.
std::string paintKinds()
{
	std::string kinds;
	for (int32_t i = 0; i < static_cast<int32_t>(std::size(kPaintModuleIds)); ++i)
	{
		if (moduleInstalled(kPaintModuleIds[i]))
			kinds += (kinds.empty() ? "" : ",") + std::string(kPaintNames[i]) + "=" + std::to_string(i + 1);
	}
	return kinds;
}

// which kind a brush is. None for a brush of another kind.
std::optional<int32_t> paintKindOf(CUG* brush)
{
	for (int32_t i = 0; i < static_cast<int32_t>(std::size(kPaintModuleIds)); ++i)
	{
		if (brush->getType()->UniqueId() == kPaintModuleIds[i])
			return i + 1;
	}
	return {};
}

// the brush module of a kind. Null for none.
const wchar_t* paintModuleId(int32_t kind)
{
	return kind >= 1 && kind <= static_cast<int32_t>(std::size(kPaintModuleIds)) ? kPaintModuleIds[kind - 1] : nullptr;
}
}

PinViewModel::PinViewModel(const PropertiesBrowserViewModel& browser, CUG* module, CPlug4* ppin)
	: pin(ppin)
	, canRename(ppin->can_rename())
	, valueKind(valueKindOf(browser, module, ppin))
	, valueMultiLine(PinValueKind::Text == valueKind && !isNumber(ppin->getDatatype()) && !isFilenamePin(ppin))
	, namesFile(PinValueKind::Text == valueKind && isFilenamePin(ppin))
	, writesFile(ppin->is_filename_writable())
{
	name.onEntry(browser, module, [module, ppin](const std::string& entry) { renamePin(module, ppin, Utf8ToWstring(entry)); });
	name.set(WStringToUtf8(ppin->getName()));

	// a field shows this of the pin's default, and an entry in it does that.
	const auto field = [&](auto& of, auto show, auto entered)
		{
			of.onEntry(browser, module, std::move(entered));
			of.show(ppin->m_default, std::move(show));
		};

	const auto asText = [](const std::wstring& val) { return WStringToUtf8(val); };

	switch (valueKind)
	{
	case PinValueKind::Text:
		switch (ppin->getDatatype())
		{
		case DT_INT:
		case DT_INT64:
			field(value
				, [](const std::wstring& val) { return std::to_string(atoi(WStringToUtf8(val).c_str())); } // nicely formatted
				, [ppin](const std::string& val)
					{
						// only a meaningful change. e.g. "0" -> "0.0" = NO change.
						const auto prevText = std::to_string(atoi(WStringToUtf8(ppin->GetDefault()).c_str()));
						const auto newText  = std::to_string(atoi(val.c_str()));

						if (prevText != newText)
							editDefault(ppin, Utf8ToWstring(newText));
					});
			break;

		case DT_FLOAT:
		case DT_DOUBLE:
		case DT_FSAMPLE:
			field(value
				, [](const std::wstring& val) { return NiceDoubleToString(atof(WStringToUtf8(val).c_str())); }
				, [ppin](const std::string& val)
					{
						const auto stored = atof(WStringToUtf8(ppin->GetDefault()).c_str());
						const auto newVal = atof(val.c_str());

						if (!isUnchangedEdit(stored, newVal))
							editDefault(ppin, Utf8ToWstring(fullPrecisionString(newVal))); // full precision, the display rounds.
					});
			break;

		default:
			assert(ppin->getDatatype() == DT_TEXT || ppin->getDatatype() == DT_STRING_UTF8 || ppin->getDatatype() == DT_BLOB || ppin->getDatatype() == DT_OBJECT);
			field(value, asText, [ppin](const std::string& val) { editDefault(ppin, Utf8ToWstring(val)); });
			break;
		}
		break;

	case PinValueKind::Choice:
		if (choosesFont(browser, module, ppin))
		{
			// The one in use is the first of the Family's list that is installed, else Arial.
			const auto& fonts = browser.installedFonts();
			field(choice
				, [&fonts](const std::wstring& val) { return familyInUse(val, fonts); }
				, [ppin, &fonts](const int32_t& selectedId)
					{
						if (selectedId >= 1 && selectedId <= static_cast<int32_t>(fonts.size()))
							editDefault(ppin, Utf8ToWstring(fonts[selectedId - 1]));
					});

			std::string list;
			int32_t id = 0;
			for (const auto& font : fonts)
				list += (list.empty() ? "" : ",") + font + "=" + std::to_string(++id);

			choices.set(list);
		}
		else
		{
			field(choice
				, [](const std::wstring& val) { return (int32_t)StringToInt(val); }
				, [ppin](const int32_t& selectedId) { editDefault(ppin, std::to_wstring(selectedId)); });

			choices.set(WStringToUtf8(ppin->getDefaultEnumList()));
		}
		break;

	case PinValueKind::Tick:
		field(tick
			, [](const std::wstring& val) { return 1 == StringToInt(val); }
			, [ppin](const bool& newValue) { editDefault(ppin, std::to_wstring(newValue)); });
		break;

	case PinValueKind::Color:
		field(value, asText, [ppin](const std::string& val) { editColor(ppin, val); });
		field(color
			, [](const std::wstring& val) { return gmpi::drawing::colorFromHexString(normalizeHexColor(WStringToUtf8(val))); }
			, [ppin](const gmpi::drawing::Color& picked) { editColor(ppin, colorToHex(picked)); });
		break;

	case PinValueKind::NoEditor:
	case PinValueKind::None:
		break;
	}

	if (namesFile)
	{
		field(filePath
			, [ppin](const std::wstring& val)
				{
					const auto full_path = ppin->UG()->Application()->ResolveFilename(val, ppin->getFileExt());
					return WStringToUtf8(full_path);
				}
			, [ppin](const std::string& fullPath)
				{
					const auto currentDefault = ppin->GetDefault();
					const auto current_full_path = WStringToUtf8(ppin->UG()->Application()->ResolveFilename(currentDefault, ppin->getFileExt()));

					if (fullPath == current_full_path) // paths are logically equivalent, even if textually different. e.g. "arrow_small" == "arrow_small.bmp"
						return; // no change.

					const auto shortpath = ppin->UG()->Application()->ShortenFilename(fullPath, WStringToUtf8(ppin->getFileExt()));
					editDefault(ppin, Utf8ToWstring(shortpath));
				});
	}
}

PinListViewModel& PropertiesBrowserViewModel::pinsOf(CUG* module)
{
	const auto [found, isNew] = pins.try_emplace(module);
	auto& listed = found->second;
	if (!isNew)
		return listed;

	// a Style, or a module styling the current one, is listed as a drawing program shows it.
	const bool styled = module != currentModule || module->getType()->UniqueId() == kStyleModuleId;

	int rows = 0;
	bool lineDue = false;
	bool inGlow = false;
	bool glowOn = true;
	bool strokeOn = true;

	for (auto pin : module->Plugs)
	{
		if (!hasRow(pin))
			continue;

		auto row = PinRowKind::Value;
		CUG* brush{};

		if (styled)
		{
			if (takesObject(pin, "gradientstop"))
				continue; // listed after the pins

			// a line between a Style's groups: the fill, the stroke, the glow.
			const bool glow = isGlowSetting(pin);
			if (rows++ > 0 && (takesObject(pin, "brush") || (glow && !inGlow)))
				lineDue = true;
			inGlow = glow;

			// without a glow its settings are not listed, nor a stroke's without a stroke.
			if (isGlowRadius(pin))
			{
				glowOn = hasGlow(pin->GetDefault());
				row = glowOn ? PinRowKind::Glow : PinRowKind::NoGlow;
			}
			else if (!glowOn && glow)
			{
				continue;
			}

			if (isStroke(pin))
				strokeOn = pin->HasActiveConnections();
			else if (!strokeOn && isStrokeSetting(pin))
				continue;

			brush = wiredSource(pin, "brush");
			if (brush)
				row = PinRowKind::Paint;
			else if (takesObject(pin, "brush") && !pin->HasActiveConnections() && moduleInstalled(kSolidBrushModuleId))
				row = PinRowKind::NoPaint;
		}

		auto& shown = listed.pins.emplace_back(*this, module, pin);
		shown.row = row;
		shown.startsGroup = std::exchange(lineDue, false);

		switch (row)
		{
		case PinRowKind::Glow:
		case PinRowKind::NoGlow:
			if (glowOn)
				shown.remove = [this, module, pin] { if (shows(module)) removeGlow(pin); };
			else
				shown.add = [this, module, pin] { if (shows(module)) addGlow(pin); };

			// the rows change when the radius crosses zero, whoever sets it.
			shown.radius.addObserver([this, &shown, glowOn]
				{
					if (hasGlow(shown.radius.get()) != glowOn && invalidateViewLater)
						invalidateViewLater(); // not at once: the editor that set it may be mid-entry
				});
			shown.radius.setSource(&pin->m_default);
			break;

		case PinRowKind::Paint:
			linkedModules.push_back(brush);
			shown.brush = &pinsOf(brush);
			shown.remove = [this, module, pin] { if (shows(module)) removeWired(pin, "brush"); };

			if (const auto kind = paintKindOf(brush))
			{
				shown.paints.set(paintKinds());
				shown.paint.set(*kind);
				shown.paint.onEntry(*this, module, [this, pin](const int32_t& chosen) { setPaint(pin, chosen); });
			}
			else
			{
				shown.otherBrush = WStringToUtf8(std::wstring(GetName(brush->getType())));
			}
			break;

		case PinRowKind::NoPaint:
			shown.add = [this, module, pin] { if (shows(module)) addBrushModule(module, pin, currentModule); };
			break;

		case PinRowKind::Value:
			break;
		}
	}

	if (!styled)
		return listed;

	// a gradient's stops: the module wired to each of its stop pins, and room for one more.
	const auto stops = wiredStops(module);
	const bool canAdd = moduleInstalled(kGradientStopModuleId) && spareStopPin(module);
	listed.listsStops = !stops.empty() || canAdd;
	if (canAdd)
		listed.addStop = [this, module] { if (shows(module)) addStopModule(module, currentModule); };

	for (const auto& wired : stops)
	{
		auto stopPin = wired.first;
		auto stop = wired.second;
		linkedModules.push_back(stop);

		auto& row = listed.stops.emplace_back();
		if (auto position = pinNamed(stop, L"Position"); position && PinValueKind::Text == position->valueKind)
			row.position = position;
		if (auto color = pinNamed(stop, L"Color"); color && PinValueKind::Color == color->valueKind)
			row.color = color;
		row.remove = [this, module, stopPin] { if (shows(module)) removeWired(stopPin, "gradientstop"); };
	}

	return listed;
}

void PropertiesBrowserViewModel::listPins()
{
	linkedModules.clear();
	ownPins = {};
	pins.clear();
	sections.clear();

	auto module = dynamic_cast<CUG*>(currentModule);
	if (!module)
		return;

	ownPins = &pinsOf(module);

	for (const char* objectClass : { "font", "style" })
	{
		const bool isStyle = std::string_view(objectClass) == "style";
		const bool canAdd = moduleInstalled(isStyle ? kStyleModuleId : kFontModuleId);

		for (auto pin : module->Plugs)
		{
			if (pin->DisableIfNotConnected() || !takesObject(pin, objectClass))
				continue;

			auto source = wiredSource(pin, objectClass);
			if (!source && (pin->HasActiveConnections() || !canAdd))
				continue;

			auto& section = sections.emplace_back();
			section.name = WStringToUtf8(pin->getName());

			if (source)
			{
				linkedModules.push_back(source);
				section.pins = &pinsOf(source);
				section.remove = [this, module, pin, objectClass] { if (shows(module)) removeWired(pin, objectClass); };
			}
			else if (isStyle)
			{
				section.add = [this, module, pin] { if (shows(module)) addStyleModule(module, pin); }; // it comes stroked
			}
			else
			{
				section.add = [this, module, pin] { if (shows(module)) addFontModule(module, pin); };
			}

			if (isStyle)
				listPublishedStyles(section, module, pin, source);
		}
	}
}

void PropertiesBrowserViewModel::listPublishedStyles(SectionViewModel& section, CUG* module, IPlug* pin, CUG* source)
{
	if (!moduleInstalled(kUseStyleModuleId))
		return;

	section.listsStyles = true;

	std::wstring applied;
	if (usesPublishedStyle(source))
	{
		if (auto name = plugNamed(source, L"Name"))
			applied = name->GetDefault();
		section.applied = WStringToUtf8(applied);
	}

	const auto names = publishedStyleNames(module);
	std::string list;
	int32_t chosen = -1;
	for (int32_t id = 0; id < static_cast<int32_t>(names.size()); ++id)
	{
		const auto name = WStringToUtf8(names[id]);
		if (name.find_first_of(",=") != std::string::npos)
			continue; // an enum list can't hold it

		list += std::format("{}{}={}", list.empty() ? "" : ",", name, id);
		if (names[id] == applied)
			chosen = id;
	}

	section.styles.set(list);
	section.style.set(chosen);
	section.style.onEntry(*this, module, [this, pin, names](const int32_t& id)
		{
			if (id >= 0 && id < static_cast<int32_t>(names.size()))
				keepShowing([pin, name = names[id]](CDocOb* shown) { return applyPublishedStyle(pin, name, shown); });
		});
}

void PropertiesBrowserViewModel::listPageStyles()
{
	if (!page)
		return;

	auto shownPage = currentPage;
	if (moduleInstalled(kPublishStyleModuleId))
		page->addStyle = [this, shownPage] { if (shows(shownPage)) keepShowing([shownPage](CDocOb*) { addPublishedStyle(shownPage); return true; }); };

	for (auto publisher : publishersOf(shownPage))
	{
		linkedModules.push_back(publisher);
		auto& listed = page->styles.emplace_back();
		if (auto pin = plugNamed(publisher, L"Name"))
		{
			if (auto& name = listed.nameRow.emplace(*this, publisher, pin); PinValueKind::Text == name.valueKind)
				listed.name = &name.value;
		}
		listed.remove = [this, publisher] { if (shows(publisher)) keepShowing([publisher](CDocOb*) { return removePublishedStyle(publisher); }); };

		for (auto pin : publisher->Plugs)
		{
			if (auto style = wiredSource(pin, "style"))
			{
				linkedModules.push_back(style);
				listed.pins = &pinsOf(style);
			}
		}
	}
}

PinViewModel* PropertiesBrowserViewModel::pinNamed(CUG* module, const wchar_t* name)
{
	for (auto& shown : pinsOf(module).pins)
	{
		if (shown.pin->getName() == name)
			return &shown;
	}
	return {};
}

// An edit that deletes modules empties the browser: show its module, or its page, again. A page that wasn't emptied is listed again.
void PropertiesBrowserViewModel::keepShowing(const std::function<bool(CDocOb* shown)>& edit)
{
	auto shown = currentModule;
	auto shownPage = currentPage;
	if (!shown && !shownPage)
		return;

	reshowing = true;
	if (edit(shown))
	{
		if (shown)
			shown->OnProperty();
		else if (currentPage != shownPage)
			shownPage->OnPageProperty();
		else
			invalidateView();
	}
	reshowing = false;
}

void PropertiesBrowserViewModel::removeWired(IPlug* pin, const char* objectClass)
{
	keepShowing([&](CDocOb*) { return removeWiredSource(pin, objectClass); });
}

void PropertiesBrowserViewModel::setPaint(IPlug* pin, int32_t kind)
{
	if (auto type = paintModuleId(kind))
		keepShowing([&](CDocOb* shown) { return changePaint(pin, type, shown); });
}

std::multimap<std::wstring, PatchParameter_base*> parametersOf(CUG* module)
{
	std::multimap<std::wstring, PatchParameter_base*> sortedParameters;

	IGuiHostParameterIterator* it{};
	module->get_patch_manager()->GetParameterIterator(module->Handle(), &it);
	bool is_done{};
	it->First();
	it->IsDone(&is_done);
	while (!is_done)
	{
		auto p = it->Current();
		assert(p);

		/* TODO
		bool isHostControlled = GetFieldBool(FT_HOST_PARAMETER);
		bool isPrivate = GetFieldBool(FT_PRIVATE);
		if(isHostControlled && isPrivate) // ignore private host controls, but not public ones.
			continue;
		*/

		const auto path = (std::wstring)p->GetValue();
		sortedParameters.insert({ path, p });

		it->Next();
		it->IsDone(&is_done);
	}
	it->Release();

	return sortedParameters;
}

int editorDatatype(PatchParameter_base* p, ParameterFieldType field)
{
	int datatype{};
	p->GetDatatype(field, &datatype);

	// ENUM parameters are DT_INT with FT_ENUM_LIST metadata.
	if (FT_VALUE == field && DT_INT == datatype)
	{
		int metadatatype{};
		p->GetDatatype(FT_ENUM_LIST, &metadatatype);

		if (metadatatype == DT_TEXT)
			return DT_ENUM;
	}
	return datatype;
}

bool namesFile(PatchParameter_base* p)
{
	return DT_TEXT == editorDatatype(p, FT_VALUE) && !((std::wstring)p->GetValue(FT_FILE_EXTENSION)).empty();
}

