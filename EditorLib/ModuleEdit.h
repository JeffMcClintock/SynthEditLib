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
void addStyleModule(CUG* module, IPlug* pin);
void addFontModule(CUG* module, IPlug* pin);
void addBrushModule(CUG* style, IPlug* pin, CDocOb* shown);
void addStopModule(CUG* brush, CDocOb* shown);

// These delete modules, so they are undone from a full snapshot. False when there was nothing to do.
bool removeWiredSource(IPlug* pin, const char* objectClass);
bool changePaint(IPlug* pin, const wchar_t* typeId, CDocOb* shown);

// The modules a Style is built from, and what is wired to what.
inline constexpr const wchar_t* kStyleModuleId = L"SE: Style";
inline constexpr const wchar_t* kSolidBrushModuleId = L"SE: SolidBrush";
inline constexpr const wchar_t* kLinearGradientModuleId = L"SE: LinearGradient";
inline constexpr const wchar_t* kRadialGradientModuleId = L"SE: RadialGradient";
inline constexpr const wchar_t* kGradientStopModuleId = L"SE: GradientStop";
inline constexpr const wchar_t* kFontModuleId = L"SE: Font";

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
