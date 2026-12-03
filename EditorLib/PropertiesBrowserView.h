#pragma once
#include <algorithm>
#include <vector>
#include "experimental/forms.h"
#include "experimental/primatives.h"
#include "experimental/theme.h"
#include "PropertiesBrowserViewModel.h"

// The properties browser's layout. What each widget shows, and what an entry in it does, is PropertiesBrowserViewModel's.

class PropertiesBrowserView : public gmpi::ui::Form, public gmpi_forms::IObserver
{
	PropertiesBrowserViewModel viewModel;

	// Tracks which module was last rendered, so OnModelWillChange can reset
	// the scroll position only when the displayed module actually changes
	// (not on resize, theme change, or parameter updates).
	CDocOb* lastRenderedModule = {};

	CSynthEditAppBase* app = {};

	// Label-column width as a fraction (0..1) of the text area, shared by every row so
	// the value editors line up. Persisted in app->settings; adjusted by dragging the
	// column divider. Survives the frequent Body() rebuilds (it's a plain member).
	float columnFraction = 0.4f;

	// Divider drag/hover state. The divider is a full-height line drawn in render() and
	// driven by the pointer overrides below (not a competing mouse target). A press near the
	// line gives the content first refusal, so a click on a widget the line crosses still
	// reaches that widget; the drag only starts when nothing under the point handled it.
	bool draggingDivider = false;
	bool dividerHovered = false;
	float dividerDragStartFraction = 0.4f;

	// Window x of the divider line, derived from columnFraction + bounds (matches Body()).
	float dividerLineX() const;

	// Row-hover highlight. A subtle band is drawn behind the row under the mouse — but only
	// over "content" rows (label/value pairs, the name field, toggles), never over inert rows
	// (headings, spacers/dividers). Rects are the laid-out row bounds in unscrolled content
	// coords, gathered from the view tree after each rebuild; the scroll offset is applied at
	// draw/hit time. Pure drawing (no mouse targets), so it doesn't disturb the divider.
	std::vector<gmpi::drawing::Rect> contentRowRects;
	bool rowHighlightActive = false;
	gmpi::drawing::Rect hoveredRowRect = {};

	float currentScrollOffset();
	void collectContentRowRects();
	void collectRows(gmpi::ui::builder::ViewParent* container);
	void updateRowHighlight(gmpi::drawing::Point point);

	const std::vector<std::string>& installedFonts();
	std::vector<std::string> fonts_; // see installedFonts()
	bool fontsListed_ = false;

public:
	 PropertiesBrowserView(CSynthEditAppBase* p_app);
	~PropertiesBrowserView();

	void Init();
	void Body() override;

	// IObserver
	void OnModelWillChange() override;

	// Column-divider drag: the divider's (lower-priority) mouse target starts a captured
	// drag; its release surfaces here so the new width can be persisted. Hover and hit
	// priority are handled entirely by that target, so only pointer-up needs overriding.
	gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override;

	// Track the mouse to move the row-hover highlight, and clear it when the mouse leaves.
	gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override;
	gmpi::ReturnCode setHover(bool isMouseOverMe) override;

	void renderVisuals() override;
	void renderBackground(gmpi::drawing::Graphics& g) override;
	gmpi::ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override;
};
