#pragma once
#include <string>
#include <utility>
#include <vector>
#include "GmpiApiDrawing.h"

class CDocOb;
class CContainer;
enum class PanelBackground : int32_t;
class CUG;
class CPlug4;
class IPlug;

// A user's edits of a module and its pins, each made an undo step. Views call these instead of setting the module.

void renameModule(CUG* module, const std::string& name);
void renamePin(CUG* module, IPlug* pin, const std::wstring& name);
void editDefault(IPlug* pin, const std::wstring& value);
void setPanelRect(CUG* module, gmpi::drawing::RectL rect);

// what a container's panel shows behind its modules.
void setPageBackground(CContainer* page, PanelBackground background);
void setPageBackgroundColor(CContainer* page, const std::string& hex);

// a Style's glow, by its Glow Radius pin.
void addGlow(IPlug* radius);
void removeGlow(IPlug* radius);

// a module wired to a pin, left of it on the structure view. 'shown' is the module the user is working on: it stays selected.
// None: a page is shown, where nothing is.
void addStyleModule(CUG* module, IPlug* pin);
void addFontModule(CUG* module, IPlug* pin);
void addBrushModule(CUG* style, IPlug* pin, CDocOb* shown);
void addStopModule(CUG* brush, CDocOb* shown);

// These delete modules, so they are undone from a full snapshot. False when there was nothing to do.
bool removeWiredSource(IPlug* pin, const char* objectClass);
bool changePaint(IPlug* pin, const wchar_t* typeId, CDocOb* shown);

// A page's styles: each a Publish Style in its container, with a Style wired to it, for the Use Styles on its panel.
// '+' adds one named "Style N", stroked as addStyleModule's, below the page's others on the structure view, else left of its modules.
void addPublishedStyle(CContainer* page);
// '-' removes the Publish Style, and its Style and brushes where nothing else uses them.
bool removePublishedStyle(CUG* publisher);

// A style pin given the style published under 'name': a Use Style wired to it in place of what was, as a drawing program applies a style.
// One used only there is renamed. What it replaces is deleted where nothing else uses it, and then it is undone from a full snapshot.
bool applyPublishedStyle(IPlug* pin, const std::wstring& name, CDocOb* shown);

// The modules a Style is built from, and what is wired to what.
inline constexpr const wchar_t* kStyleModuleId = L"SE: Style";
inline constexpr const wchar_t* kSolidBrushModuleId = L"SE: SolidBrush";
inline constexpr const wchar_t* kLinearGradientModuleId = L"SE: LinearGradient";
inline constexpr const wchar_t* kRadialGradientModuleId = L"SE: RadialGradient";
inline constexpr const wchar_t* kGradientStopModuleId = L"SE: GradientStop";
inline constexpr const wchar_t* kFontModuleId = L"SE: Font";
inline constexpr const wchar_t* kPublishStyleModuleId = L"SE: PublishStyle";
inline constexpr const wchar_t* kUseStyleModuleId = L"SE: UseStyle";

// a Publish Style.
bool publishesStyle(CDocOb* module);
// a Use Style.
bool usesPublishedStyle(CDocOb* module);

// a page's Publish Styles, top to bottom on the structure view.
std::vector<CUG*> publishersOf(CContainer* page);

// The names a module's Use Style can look up, as the panel wires one: published on its page, else on one enclosing it. Nearest first, each once.
std::vector<std::wstring> publishedStyleNames(CUG* module);

// an input for objects or structs of this class: "style", "brush", "gradientstop".
bool takesObject(IPlug* pin, const char* objectClass);

// The module wired to an input pin that takes objects of this class.
// Not a container or its IO module: there the object comes from somewhere else.
CUG* wiredSource(IPlug* pin, const char* objectClass);

CPlug4* plugNamed(CUG* module, const wchar_t* name);

// the pin a gradient's next stop is wired to.
CPlug4* spareStopPin(CUG* brush);

// a gradient's stops in order: each pin, and the module wired to it.
std::vector<std::pair<CPlug4*, CUG*>> wiredStops(CUG* brush);
