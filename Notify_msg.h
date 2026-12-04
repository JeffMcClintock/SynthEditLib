#pragma once

#include <memory>

// Posible notification messages for communicating between objects
#define OM_RECENT_FILES_CHANGED 5
#define OM_REFRESH_PRESENTERS 6
#define OM_DRAG_NEW_MODULE    7
#define OM_DELETE			 8
#define OM_UPDATE_BROWSER_FILTER 9
#define OM_NAME_CHANGE		10
#define OM_SHOW_PROPERTIES  11
#define OM_ENUM_LIST_CHANGE	12
#define OM_DOC_TITLE_CHANGED 13
#define OM_OPEN_DOC			14
#define OM_DELETE_DOC		15
#define OM_ADD_CHILD		17

#define OM_REMOVE_CHILD		18

#define OM_MUTE_CHANGE		19
#define OM_SCREENSHOT		21
#define OM_NOTIFY_PROPERTY_CHANGED 22
#define OM_REFRESH_PARAMETERS	24
#define OM_LAYOUT_CHANGE2	25

// child plug has received a message thru it's wires from annother ug
#define OM_DOWNSTREAM_PLUG_ENUM_CHANGE	27
#define OM_PLUGS_CHANGE			29
#define OM_ONCHANGE_CHILD_SELECTED	 30
#define OM_ONCHANGE_CHILD_POSITION_STRUCT	32
#define OM_ONCHANGE_CHILD_COLOUR	33
#define OM_ONCHANGE_CHILD_POSITION_PANEL	34
#define OM_PATCH_AUTOMATOR_CHANGE	39
#define OM_LOCKED_CHANGE		44

// Messages sent not to GUI, but to other CUG objects.
// force list entry to change (used by soundfont player)
#define OM_DOWNSTREAM_PLUG_DEFAULT_CHANGE	47
#define OM_UPSTREAM_PLUG_CONNECT		48
#define OM_UPSTREAM_PLUG_DISCONNECT		49

#define OM_CHILD_TO_FRONT				54
#define OM_CHILD_TO_BACK				55

#define OM_DISCONNECT_IN_GUI_CONNECTIONS 56
#define OM_GUI_PLUG_DEFAULT_CHANGE		57
#define OM_CLOSE_REOPEN_VIEWS_ASYNC		58
#define OM_RELOAD_VIEWS					59
#define OM_ON_DSP_MESSAGE				60

// child plug has solid first-time connection
#define OM_DOWNSTREAM_PLUG_CONNECT2		61
#define OM_CPU_UPDATE					62

// Update presets. Arg is handle of container.
#define OM_WPF_UPDATE_PRESET_BROWSER	63
#define OM_WPF_REPLACE_DIALOG			64
#define OM_WPF_UPDATE_EDIT_MENU			65
#define OM_UPDATE_MODULE_BROWSER		66
#define OM_UPDATE_PRESET_BROWSER_PATCH	67
#define OM_SHOW_CODE_SKELETON_DIALOG    68
#define OM_SHOW_PARAMETERS_DIALOG		69
#define OM_HOVER_SCOPE_VALUE		    70
#define OM_HOVER_SCOPE_WAVEFORM		    71
#define OM_UPDATE_MRU_FILES				72
#define OM_SHOW_MIDI_AUTOMATION_DIALOG  73
#define OM_VIEW_PANORZOOM_CHANGED      74
#define OM_INSERT_MODULE_AT_VIEW_CENTER 75 // pHint = module id (const char*); insert at active view's centre
#define OM_OBJECT_NAME_CHANGED          76 // sent by CUG when its name changes (sender is the CUG)
#define OM_BROWSER_FONT_SIZE_CHANGED    77 // the Browser Font Size preference changed; the two browser panes rebuild
#define OM_ONCHANGE_CHILD_EMPHASIS      78 // as OM_ONCHANGE_CHILD_COLOUR, but only the pin-trace highlight changed (transient, not content)
#define OM_SELECTED_VIEW_CHANGED        79 // the document's selected view changed: another container, or structure <-> panel (setSelectedView)
#define OM_SHOW_PAGE_PROPERTIES         80 // the properties browser shows a container's page: its panel, clicked where nothing is (pHint: the CContainer)
#define OM_USER_RESIZE_MODULE           81 // the user typed a module's panel size: the presenter showing it resizes it, as a drag would (pHint: a UserResize)

#define OM_USER_1						2000 // thru 3000. UG CAN USE THIS FOR ANYTHING IT WANTS

// OM_HOVER_SCOPE_VALUE
struct handleAndString
{
	int handle;
	const char* text;
};
// OM_USER_RESIZE_MODULE
struct UserResize
{
	int handle;
	int left, top, right, bottom; // the new panel rect
	bool done;                    // set by the presenter that resized it
};
// OM_HOVER_SCOPE_WAVEFORM
struct handleAndWaveform
{
	int handle;
	std::unique_ptr< std::vector<float> > data;
};
