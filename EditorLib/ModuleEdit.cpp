#include "ModuleEdit.h"
#include <algorithm>
#include <optional>
#include <set>
#include "SynthEditAppBase.h"
#include "SynthEditDocBase.h"
#include "CUG.h"
#include "CLine2.h"
#include "CContainer.h"
#include "UgDatabase.h"
#include "commandMgr.h"
#include "SuspendDSP.h"
#include "it_doc_ob.h"
#include "Notify_msg.h"

// The fast undo steps find everything by handle: an undo past a full snapshot replays them on a reloaded document.

namespace
{
	// where a new module goes on the structure view: a Style left of its module, a brush left of its Style beside the pin it feeds.
	constexpr int kStyleLeftBy = 132;
	constexpr int kBrushLeftBy = 96;
	constexpr int kBrushSpacing = 36;
	constexpr int kStopLeftBy = 132;
	constexpr int kStopSpacing = 48;
	constexpr int kPublishSpacing = 120; // between a page's styles

	gmpi::drawing::PointL brushPosition(gmpi::drawing::PointL style, int pinIndex)
	{
		return { (std::max)(0, static_cast<int>(style.x) - kBrushLeftBy), static_cast<int>(style.y) + kBrushSpacing * pinIndex };
	}

	gmpi::drawing::PointL stopPosition(gmpi::drawing::PointL brush, int index)
	{
		return { (std::max)(0, static_cast<int>(brush.x) - kStopLeftBy), static_cast<int>(brush.y) + kStopSpacing * index };
	}

	bool isGradient(CUG* brush)
	{
		const auto type = brush->getType()->UniqueId();
		return type == kLinearGradientModuleId || type == kRadialGradientModuleId;
	}

	// the wires leaving a module's outputs, but for those to 'consumer'.
	size_t usedBesides(CUG* module, CUG* consumer)
	{
		size_t uses = 0;
		for (auto out : module->Plugs)
		{
			if (out->GetDirection() != DR_OUT)
				continue;

			for (auto line : out->Connectors())
			{
				auto other = line->FromPlug == out ? line->ToPlug : line->FromPlug;
				uses += (other && other->UG() == consumer) ? 0 : 1;
			}
		}
		return uses;
	}

	// what only this module uses, and what only those use: a Style's brushes, a gradient's stops.
	void collectOwned(CUG* module, std::vector<CUG*>& owned)
	{
		for (auto in : module->Plugs)
		{
			for (auto objectClass : { "brush", "gradientstop" })
			{
				auto source = wiredSource(in, objectClass);
				if (source && 0 == usedBesides(source, module) && std::find(owned.begin(), owned.end(), source) == owned.end())
				{
					owned.push_back(source);
					collectOwned(source, owned);
				}
			}
		}
	}

	void deleteWithOwned(CUG* module)
	{
		std::vector<CUG*> owned{ module };
		collectOwned(module, owned);

		for (auto m : owned)
			m->OnDelete();
	}

	void deleteWireOf(IPlug* pin)
	{
		for (auto line : pin->Connectors())
		{
			line->OnDelete();
			break;
		}
	}

	// A new module on the structure view, its first output that fits wired to a pin of 'target'.
	// Every handle is given, so that a redo makes the same objects again.
	CUG* addWiredModule(CSynthEditDocBase* document, int32_t targetHandle, int pinIndex, const wchar_t* typeId, int32_t handle, int32_t lineHandle, gmpi::drawing::PointL at)
	{
		auto target = dynamic_cast<CUG*>(document->uniqueIdDatabase.HandleToObjectWithNull(targetHandle));
		auto to = target ? target->GetPlug(pinIndex) : nullptr;
		if (!to || !target->Container() || !ModuleFactory()->GetById(typeId))
			return nullptr;

		auto added = dynamic_cast<CUG*>(target->Container()->OnNewUG(CF_STRUCTURE_VIEW, typeId, handle, at));
		if (!added)
			return nullptr;

		for (auto from : added->Plugs)
		{
			std::wstring error;
			if (from->GetDirection() == DR_OUT && canConnectplugs(from, to, error))
			{
				ConnectPlugs(from, to, lineHandle);
				break;
			}
		}

		return added;
	}

	// a new module arrives selected: the selection stays where the user is working. -1: a page, where nothing is selected.
	void keepSelected(CUG* added, int32_t shownHandle)
	{
		if (shownHandle < 0)
		{
			if (added->Container())
				added->Container()->setAllSelected(false);
			return;
		}

		auto module = dynamic_cast<CUG*>(added->Document()->uniqueIdDatabase.HandleToObjectWithNull(shownHandle));
		if (!module || !module->Container())
			return;

		module->Container()->setAllSelected(false, module);
		module->SetSelected(true);
	}

	// the handles a stroked Style is made with, the same each redo.
	struct StyleHandles
	{
		int32_t style{}, styleLine{}, brush{}, brushLine{};
	};

	StyleHandles newStyleHandles(CSynthEditDocBase* document)
	{
		auto& ids = document->uniqueIdDatabase;
		return { ids.GenerateUniqueHandleValue(), ids.GenerateUniqueHandleValue(), ids.GenerateUniqueHandleValue(), ids.GenerateUniqueHandleValue() };
	}

	// A Style wired to a pin of 'target': stroked with a Solid Brush, not filled.
	CUG* addStrokedStyle(CSynthEditDocBase* document, int32_t targetHandle, int pinIndex, const StyleHandles& handles, gmpi::drawing::PointL at)
	{
		auto added = addWiredModule(document, targetHandle, pinIndex, kStyleModuleId, handles.style, handles.styleLine, at);
		if (!added)
			return nullptr;

		if (const auto stroke = added->getPlugIdx(added->GetPlug(L"Stroke")); stroke >= 0)
			addWiredModule(document, handles.style, stroke, kSolidBrushModuleId, handles.brush, handles.brushLine, brushPosition(at, stroke));

		return added;
	}

	void deleteModule(CSynthEditDocBase* document, int32_t handle)
	{
		if (auto module = dynamic_cast<CDocOb*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle)))
			module->OnDelete();
	}

	// Adds a module wired to 'pin' of 'target'.
	// 'named': its Name pin's value.
	void addSourceModule(CUG* target, IPlug* pin, const wchar_t* typeId, gmpi::drawing::PointL at, CDocOb* shown, const wchar_t* description, std::wstring named = {})
	{
		auto document = target->Document();
		const auto pinIndex = target->getPlugIdx(pin);
		if (!document || pinIndex < 0)
			return;

		const auto targetHandle = target->Handle();
		const auto shownHandle = shown ? shown->Handle() : -1;
		const auto added = document->uniqueIdDatabase.GenerateUniqueHandleValue();
		const auto line = document->uniqueIdDatabase.GenerateUniqueHandleValue();

		auto redo = [targetHandle, shownHandle, pinIndex, typeId, added, line, at, named](CSynthEditDocBase* document)
			{
				if (auto module = addWiredModule(document, targetHandle, pinIndex, typeId, added, line, at))
				{
					if (auto name = named.empty() ? nullptr : plugNamed(module, L"Name"))
						name->SetDefault(named);

					keepSelected(module, shownHandle);
				}
			};

		auto undo = [added](CSynthEditDocBase* document)
			{
				deleteModule(document, added);
			};

		redo(document);
		document->Application()->CommandManager()->DoCheckpoint(description, undo, redo);
	}

	// none for a value it already holds.
	void setDefault(IPlug* pin, const std::wstring& value, const std::wstring& description)
	{
		auto module = pin->UG();
		auto document = module->Document();
		const auto index = module->getPlugIdx(pin);
		if (!document || index < 0)
			return;

		const auto set = [handle = module->Handle(), index](std::wstring v)
			{
				return [handle, index, v](CSynthEditDocBase* document)
					{
						auto module = dynamic_cast<CUG*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle));
						if (auto pin = module ? module->GetPlug(index) : nullptr)
							pin->SetDefault(v);
					};
			};

		const auto before = pin->GetDefault();
		pin->SetDefault(value);
		const auto after = pin->GetDefault();
		if (after != before)
			document->Application()->CommandManager()->DoCheckpoint(description, set(before), set(after));
	}
}

bool takesObject(IPlug* pin, const char* objectClass)
{
	return pin->GetDirection() == DR_IN && (pin->getDatatype() == DT_OBJECT || pin->getDatatype() == DT_STRUCT) && pin->getClassName() == objectClass;
}

CUG* wiredSource(IPlug* pin, const char* objectClass)
{
	if (!takesObject(pin, objectClass))
		return nullptr;

	for (auto line : pin->Connectors())
	{
		auto other = line->FromPlug == pin ? line->ToPlug : line->FromPlug;
		auto source = other ? other->UG() : nullptr;
		if (source && !dynamic_cast<CContainer*>(source) && 0 == (source->getType()->GetFlags() & CF_IO_MOD))
			return source;
	}

	return nullptr;
}

CPlug4* plugNamed(CUG* module, const wchar_t* name)
{
	for (auto p : module->Plugs)
	{
		if (p->getName() == name)
			return p;
	}
	return nullptr;
}

CPlug4* spareStopPin(CUG* brush)
{
	for (auto p : brush->Plugs)
	{
		if (takesObject(p, "gradientstop") && p->isUnusedSpare())
			return p;
	}
	return nullptr;
}

std::vector<std::pair<CPlug4*, CUG*>> wiredStops(CUG* brush)
{
	std::vector<std::pair<CPlug4*, CUG*>> stops;
	for (auto p : brush->Plugs)
	{
		if (auto stop = wiredSource(p, "gradientstop"))
			stops.push_back({ p, stop });
	}
	return stops;
}

void renameModule(CUG* module, const std::string& name)
{
	auto document = module->Document();
	if (!document)
		return;

	const auto set = [handle = module->Handle()](std::string v)
		{
			return [handle, v](CSynthEditDocBase* document)
				{
					if (auto module = dynamic_cast<CUG*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle)))
						module->name.set(v);
				};
		};

	const auto before = module->name.get();
	module->name.set(name);
	const auto after = module->name.get();
	if (after != before)
		document->Application()->CommandManager()->DoCheckpoint(L"Rename", set(before), set(after));
}

void renamePin(CUG* module, IPlug* pin, const std::wstring& name)
{
	auto document = module->Document();
	const auto index = module->getPlugIdx(pin);
	if (!document || index < 0)
		return;

	const auto set = [handle = module->Handle(), index](std::wstring v)
		{
			return [handle, index, v](CSynthEditDocBase* document)
				{
					auto module = dynamic_cast<CUG*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle));
					if (auto pin = module ? module->GetPlug(index) : nullptr)
						pin->setName(v);
				};
		};

	const auto before = pin->getName();
	pin->setName(name);
	const auto after = pin->getName();
	if (after != before)
		document->Application()->CommandManager()->DoCheckpoint(L"Rename Pin", set(before), set(after));
}

void editDefault(IPlug* pin, const std::wstring& value)
{
	setDefault(pin, value, L"Edit " + pin->getName());
}

void setPanelRect(CUG* module, gmpi::drawing::RectL rect)
{
	auto document = module->Document();
	if (!document)
		return;

	const auto set = [handle = module->Handle()](gmpi::drawing::RectL r)
		{
			return [handle, r](CSynthEditDocBase* document)
				{
					auto rect = r;
					if (auto module = dynamic_cast<CUG*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle)))
						module->setViewObRect(CF_PANEL_VIEW, rect);
				};
		};

	const auto before = module->getViewObRect(CF_PANEL_VIEW);

	// a new size: the presenter showing the module resizes it, so one that designs itself stretches to fit.
	const bool resized = rect.right - rect.left != before.right - before.left || rect.bottom - rect.top != before.bottom - before.top;
	if (auto container = module->Container(); container && resized)
	{
		UserResize resize{ module->Handle(), rect.left, rect.top, rect.right, rect.bottom, false };
		container->VO_Notify(OM_USER_RESIZE_MODULE, &resize);
		if (resize.done)
			return;
	}

	module->setViewObRect(CF_PANEL_VIEW, rect);
	const auto after = module->getViewObRect(CF_PANEL_VIEW);
	if (after != before)
		document->Application()->CommandManager()->DoCheckpoint(L"Layout", set(before), set(after));
}

namespace
{
	// a field of a container's page, an undo step.
	template <typename T>
	void editPage(CContainer* page, gmpi_forms::State<T> CContainer::* field, const T& value, const wchar_t* description)
	{
		auto document = page->Document();
		if (!document || (page->*field).get() == value)
			return;

		const auto set = [handle = page->Handle(), field](T v)
			{
				return [handle, field, v](CSynthEditDocBase* document)
					{
						if (auto page = dynamic_cast<CContainer*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle)))
							(page->*field).set(v);
					};
			};

		const auto before = (page->*field).get();
		(page->*field).set(value);
		document->Application()->CommandManager()->DoCheckpoint(description, set(before), set(value));
	}
}

void setPageBackground(CContainer* page, PanelBackground background)
{
	editPage(page, &CContainer::background, background, L"Background");
}

void setPageBackgroundColor(CContainer* page, const std::string& hex)
{
	editPage(page, &CContainer::backgroundColor, hex, L"Background Color");
}

// a radius of zero is no glow.
void addGlow(IPlug* radius)
{
	setDefault(radius, L"4", L"Add Glow");
}

void removeGlow(IPlug* radius)
{
	setDefault(radius, L"0", L"Remove Glow");
}

// with a Solid Brush for its stroke.
void addStyleModule(CUG* mod, IPlug* pin)
{
	auto document = mod->Document();
	const auto pinIndex = mod->getPlugIdx(pin);
	if (!document || pinIndex < 0)
		return;

	const auto r = mod->getViewObRect(CF_STRUCTURE_VIEW);
	const gmpi::drawing::PointL at{ (std::max)(0, static_cast<int>(r.left) - kStyleLeftBy), r.top };

	const auto moduleHandle = mod->Handle();
	const auto handles = newStyleHandles(document);

	auto redo = [moduleHandle, pinIndex, handles, at](CSynthEditDocBase* document)
		{
			if (auto added = addStrokedStyle(document, moduleHandle, pinIndex, handles, at))
				keepSelected(added, moduleHandle);
		};

	auto undo = [handles](CSynthEditDocBase* document)
		{
			deleteModule(document, handles.brush);
			deleteModule(document, handles.style);
		};

	redo(document);
	document->Application()->CommandManager()->DoCheckpoint(L"Add Style", undo, redo);
}

void addFontModule(CUG* mod, IPlug* pin)
{
	auto document = mod->Document();
	const auto pinIndex = mod->getPlugIdx(pin);
	if (!document || pinIndex < 0)
		return;

	const auto r = mod->getViewObRect(CF_STRUCTURE_VIEW);
	const gmpi::drawing::PointL at{ (std::max)(0, static_cast<int>(r.left) - kStyleLeftBy), r.top + kBrushSpacing * pinIndex };

	const auto moduleHandle = mod->Handle();
	const auto font = document->uniqueIdDatabase.GenerateUniqueHandleValue();
	const auto fontLine = document->uniqueIdDatabase.GenerateUniqueHandleValue();

	auto redo = [moduleHandle, pinIndex, font, fontLine, at](CSynthEditDocBase* document)
		{
			if (auto added = addWiredModule(document, moduleHandle, pinIndex, kFontModuleId, font, fontLine, at))
				keepSelected(added, moduleHandle);
		};

	auto undo = [font](CSynthEditDocBase* document)
		{
			deleteModule(document, font);
		};

	redo(document);
	document->Application()->CommandManager()->DoCheckpoint(L"Add Font", undo, redo);
}

// for a Style's Fill or Stroke 'pin'.
void addBrushModule(CUG* style, IPlug* pin, CDocOb* shown)
{
	const auto r = style->getViewObRect(CF_STRUCTURE_VIEW);
	addSourceModule(style, pin, kSolidBrushModuleId, brushPosition({ r.left, r.top }, style->getPlugIdx(pin)), shown, L"Add Brush");
}

// one more stop for a gradient.
void addStopModule(CUG* brush, CDocOb* shown)
{
	auto pin = spareStopPin(brush);
	if (!pin)
		return;

	const auto r = brush->getViewObRect(CF_STRUCTURE_VIEW);
	addSourceModule(brush, pin, kGradientStopModuleId, stopPosition({ r.left, r.top }, static_cast<int>(wiredStops(brush).size())), shown, L"Add Stop");
}

// Removes what is wired to a Style pin, a Style's Fill or Stroke pin, or a gradient's Stop pin: the module, or only the wire
// when something else uses it. With it goes what only it used. Undone as any delete is, from the document's checkpoint.
bool removeWiredSource(IPlug* pin, const char* objectClass)
{
	auto source = wiredSource(pin, objectClass);
	auto document = source ? source->Document() : nullptr;
	if (!document)
		return false;

	const auto description = L"Remove " + pin->getName();
	{
		SuspendDSP suspend(document->Application());

		if (usedBesides(source, nullptr) > 1)
			deleteWireOf(pin);
		else
			deleteWithOwned(source);
	}
	document->Application()->CommandManager()->DoCheckpoint(description);
	return true;
}

// Swaps the brush wired to a Style's Fill or Stroke pin for one of another kind, put where the old one was.
// Colours carry over: a solid's starts a gradient, a gradient's first stop becomes the solid, and one gradient's stops
// move to another. Undone from the document's checkpoint.
bool changePaint(IPlug* pin, const wchar_t* typeId, CDocOb* shown)
{
	auto old = wiredSource(pin, "brush");
	if (!old)
		return false;

	const std::wstring type = typeId;
	if (old->getType()->UniqueId() == type || !ModuleFactory()->GetById(type))
		return false;

	auto style = pin->UG();
	auto document = style->Document();
	const bool toGradient = type != kSolidBrushModuleId;
	const bool shared = usedBesides(old, nullptr) > 1;

	struct StopValue { std::wstring color, position; };
	std::vector<StopValue> values; // colours to copy
	std::vector<CUG*> kept;        // one gradient to another: its stop modules, as they are

	if (isGradient(old))
	{
		for (auto& stop : wiredStops(old))
		{
			auto color = plugNamed(stop.second, L"Color");
			auto position = plugNamed(stop.second, L"Position");

			if (toGradient && !shared)
				kept.push_back(stop.second);
			else if (color)
				values.push_back({ color->GetDefault(), position ? position->GetDefault() : L"-1" });
		}
	}
	else if (auto color = plugNamed(old, L"Color"))
	{
		values.push_back({ color->GetDefault(), L"0" });
	}

	// a gradient needs two stops: a lone colour fades out.
	if (toGradient && kept.empty() && values.size() < 2)
	{
		if (values.empty())
			values.push_back({ L"FFFFFFFF", L"0" });

		const auto from = values.front().color;
		values.push_back({ L"00" + (from.size() >= 6 ? from.substr(from.size() - 6) : std::wstring(L"FFFFFF")), L"100" });
	}

	const auto description = L"Change " + pin->getName();
	const auto shownHandle = shown ? shown->Handle() : -1;
	const auto styleHandle = style->Handle();
	const auto pinIndex = style->getPlugIdx(pin);
	auto& ids = document->uniqueIdDatabase;

	auto r = old->getViewObRect(CF_STRUCTURE_VIEW);
	gmpi::drawing::PointL at{ r.left, shared ? r.top + kBrushSpacing : r.top }; // beside a brush that stays
	{
		SuspendDSP suspend(document->Application());

		if (shared)
			deleteWireOf(pin);
		else if (isGradient(old) && toGradient)
			old->OnDelete(); // its stops stay, for the new gradient
		else
			deleteWithOwned(old);

		const auto brushHandle = ids.GenerateUniqueHandleValue();
		auto brush = addWiredModule(document, styleHandle, pinIndex, type.c_str(), brushHandle, ids.GenerateUniqueHandleValue(), at);
		if (brush)
		{
			if (!toGradient)
			{
				if (auto color = plugNamed(brush, L"Color"); color && !values.empty())
					color->SetDefault(values.front().color);
			}

			for (auto stop : kept)
			{
				auto to = spareStopPin(brush);
				for (auto from : stop->Plugs)
				{
					std::wstring error;
					if (to && from->GetDirection() == DR_OUT && canConnectplugs(from, to, error))
					{
						ConnectPlugs(from, to, ids.GenerateUniqueHandleValue());
						break;
					}
				}
			}

			int index = 0;
			for (auto& value : values)
			{
				if (!toGradient)
					break;

				auto spare = spareStopPin(brush);
				if (!spare)
					break;

				const auto stopHandle = ids.GenerateUniqueHandleValue();
				auto stop = addWiredModule(document, brushHandle, brush->getPlugIdx(spare), kGradientStopModuleId, stopHandle, ids.GenerateUniqueHandleValue(), stopPosition(at, index++));
				if (!stop)
					break;

				if (auto color = plugNamed(stop, L"Color"))
					color->SetDefault(value.color);
				if (auto position = plugNamed(stop, L"Position"))
					position->SetDefault(value.position);
			}
		}

		if (brush)
			keepSelected(brush, shownHandle);
	}
	document->Application()->CommandManager()->DoCheckpoint(description);
	return true;
}

bool publishesStyle(CDocOb* module)
{
	return module && module->getType() && module->getType()->UniqueId() == kPublishStyleModuleId; // a wire has no type
}

bool usesPublishedStyle(CDocOb* module)
{
	return module && module->getType() && module->getType()->UniqueId() == kUseStyleModuleId;
}

std::vector<CUG*> publishersOf(CContainer* page)
{
	std::vector<CUG*> publishers;
	it_doc_ob it(page);
	for (it.First(); !it.IsDone(); it.Next())
	{
		if (auto publisher = dynamic_cast<CUG*>(it.CurrentItem()); publishesStyle(publisher))
			publishers.push_back(publisher);
	}

	std::stable_sort(publishers.begin(), publishers.end(), [](CUG* a, CUG* b)
		{
			const auto ra = a->getViewObRect(CF_STRUCTURE_VIEW);
			const auto rb = b->getViewObRect(CF_STRUCTURE_VIEW);
			return ra.top != rb.top ? ra.top < rb.top : ra.left < rb.left;
		});
	return publishers;
}

std::vector<std::wstring> publishedStyleNames(CUG* module)
{
	std::vector<std::wstring> names;
	for (auto page = module->Container(); page; page = page->Container())
	{
		for (auto publisher : publishersOf(page))
		{
			const auto pin = plugNamed(publisher, L"Name");
			const auto name = pin ? pin->GetDefault() : std::wstring{};
			if (!name.empty() && std::find(names.begin(), names.end(), name) == names.end())
				names.push_back(name);
		}
	}
	return names;
}

void addPublishedStyle(CContainer* page)
{
	auto document = page->Document();
	if (!document || !ModuleFactory()->GetById(kPublishStyleModuleId))
		return;

	// the first name unused, and its place: under the page's other styles, else left of its modules.
	std::set<std::wstring> names;
	std::optional<gmpi::drawing::RectL> lowest;
	std::optional<gmpi::drawing::PointL> topLeft;
	it_doc_ob it(page);
	for (it.First(); !it.IsDone(); it.Next())
	{
		auto module = dynamic_cast<CUG*>(it.CurrentItem());
		if (!module)
			continue;

		const auto r = module->getViewObRect(CF_STRUCTURE_VIEW);
		if (publishesStyle(module))
		{
			if (auto name = plugNamed(module, L"Name"))
				names.insert(name->GetDefault());
			if (!lowest || r.top > lowest->top)
				lowest = r;
		}

		topLeft = topLeft ? gmpi::drawing::PointL{ (std::min)(topLeft->x, r.left), (std::min)(topLeft->y, r.top) } : gmpi::drawing::PointL{ r.left, r.top };
	}

	std::wstring name;
	for (int n = 1; name.empty(); ++n)
	{
		if (const auto candidate = L"Style " + std::to_wstring(n); !names.count(candidate))
			name = candidate;
	}

	gmpi::drawing::PointL at{};
	if (lowest)
	{
		at = { lowest->left, lowest->top + kPublishSpacing };
	}
	else if (topLeft)
	{
		at = { (std::max)(0, static_cast<int>(topLeft->x) - kStyleLeftBy), topLeft->y };
	}
	else
	{
		const auto center = page->GetViewCenter(CF_STRUCTURE_VIEW);
		at = { static_cast<int32_t>(center.x), static_cast<int32_t>(center.y) };
	}

	const auto pageHandle = page->Handle();
	const auto publisher = document->uniqueIdDatabase.GenerateUniqueHandleValue();
	const auto handles = newStyleHandles(document);

	auto redo = [pageHandle, publisher, handles, name, at](CSynthEditDocBase* document)
		{
			auto page = dynamic_cast<CContainer*>(document->uniqueIdDatabase.HandleToObjectWithNull(pageHandle));
			auto added = page ? dynamic_cast<CUG*>(page->OnNewUG(CF_STRUCTURE_VIEW, kPublishStyleModuleId, publisher, at)) : nullptr;
			if (!added)
				return;

			if (auto pin = plugNamed(added, L"Name"))
				pin->SetDefault(name);

			for (auto pin : added->Plugs)
			{
				if (takesObject(pin, "style"))
				{
					addStrokedStyle(document, publisher, added->getPlugIdx(pin), handles, { (std::max)(0, static_cast<int>(at.x) - kStyleLeftBy), at.y });
					break;
				}
			}

			page->setAllSelected(false); // a page has nothing selected
		};

	auto undo = [publisher, handles](CSynthEditDocBase* document)
		{
			deleteModule(document, handles.brush);
			deleteModule(document, handles.style);
			deleteModule(document, publisher);
		};

	redo(document);
	document->Application()->CommandManager()->DoCheckpoint(L"Add Style", undo, redo);
}

bool removePublishedStyle(CUG* publisher)
{
	auto document = publisher->Document();
	if (!document || !publishesStyle(publisher))
		return false;

	{
		SuspendDSP suspend(document->Application());

		CUG* style{};
		for (auto pin : publisher->Plugs)
		{
			if (auto source = wiredSource(pin, "style"))
				style = source;
		}
		const bool owned = style && 0 == usedBesides(style, publisher);

		publisher->OnDelete();
		if (owned)
			deleteWithOwned(style);
	}
	document->Application()->CommandManager()->DoCheckpoint(L"Remove Style");
	return true;
}

bool applyPublishedStyle(IPlug* pin, const std::wstring& name, CDocOb* shown)
{
	auto module = pin->UG();
	auto document = module->Document();
	const auto pinIndex = module->getPlugIdx(pin);
	if (!document || pinIndex < 0 || name.empty() || !takesObject(pin, "style") || !ModuleFactory()->GetById(kUseStyleModuleId))
		return false;

	auto old = wiredSource(pin, "style");
	if (!old && pin->HasActiveConnections())
		return false; // a container's input drives it

	if (usesPublishedStyle(old) && 0 == usedBesides(old, module))
	{
		auto oldName = plugNamed(old, L"Name");
		if (!oldName || oldName->GetDefault() == name)
			return false;

		setDefault(oldName, name, L"Apply Style");
		return true;
	}

	// where what it replaces was, else where a Style would go.
	const auto r = (old ? old : module)->getViewObRect(CF_STRUCTURE_VIEW);
	const auto at = old ? gmpi::drawing::PointL{ r.left, r.top } : gmpi::drawing::PointL{ (std::max)(0, static_cast<int>(r.left) - kStyleLeftBy), r.top };

	if (!old)
	{
		addSourceModule(module, pin, kUseStyleModuleId, at, shown, L"Apply Style", name);
		return true;
	}

	{
		SuspendDSP suspend(document->Application());

		if (usedBesides(old, nullptr) > 1)
			deleteWireOf(pin);
		else
			deleteWithOwned(old);

		auto& ids = document->uniqueIdDatabase;
		if (auto added = addWiredModule(document, module->Handle(), pinIndex, kUseStyleModuleId, ids.GenerateUniqueHandleValue(), ids.GenerateUniqueHandleValue(), at))
		{
			if (auto addedName = plugNamed(added, L"Name"))
				addedName->SetDefault(name);

			keepSelected(added, shown ? shown->Handle() : -1);
		}
	}
	document->Application()->CommandManager()->DoCheckpoint(L"Apply Style");
	return true;
}
