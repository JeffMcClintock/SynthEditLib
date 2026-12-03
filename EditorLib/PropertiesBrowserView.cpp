// Compiled into EditorLib so both SynthEdit2 (GUI) and SynthEditCL (headless)
// link it. EditorLib doesn't use precompiled headers, so we don't include
// pch.h here — none of the code below needs WinRT/UWP types. The vcxproj
// entry for this file is removed; SynthEdit2 picks up the symbols through
// the EditorLib link.
#include "SynthEditAppBase.h"
#include "PropertiesBrowserView.h"
#include <cwctype>
#include <functional>
#include "experimental/builders.h"
#include "experimental/theme.h"
#include "BrowserFontSize.h"
#include <algorithm>

using namespace gmpi;
using namespace gmpi::ui;
using namespace gmpi::drawing;

namespace
{
	// Shared layout metrics.
	// The two text metrics follow the Browser Font Size preference, so they are read
	// through functions rather than being constants: every use is inside Body(), which
	// re-runs when the preference changes. The scrollbar and the panel's outer margin
	// are chrome, not text, and stay put.
	inline float rowHeight()   { return SynthEdit::browserRowHeight(); }
	inline float lineSpacing() { return 3.0f * SynthEdit::browserFontScale(); }
	constexpr float scrollBarWidth{ 12 };
	constexpr float outerMargin{ 8 };

	// Clamp for the draggable label-column fraction, so neither column can collapse.
	constexpr float kMinColumnFraction{ 0.15f };
	constexpr float kMaxColumnFraction{ 0.85f };

	// Width (px) of the text area for a given panel bounds — mirrors the inset applied
	// in Body(). Used both to lay out columns and to convert a drag delta into a fraction.
	// a list of styles, as Figma marks one: four circles, two by two.
	struct StylesButtonView : public gmpi::ui::builder::MenuButtonView
	{
		StylesButtonView() : MenuButtonView(std::string_view{}) {}

	protected:
		void drawCaption(gmpi::forms::primitive::Canvas& canvas, gmpi::drawing::Color color) const override
		{
			auto outline = new gmpi::forms::primitive::ShapeStyle();
			outline->strokeColor = color;
			outline->fillColor = gmpi::drawing::Colors::TransparentBlack;
			canvas.add(outline);

			const auto center = getCenter(getBounds());
			const float radius = 2.0f * SynthEdit::browserFontScale();
			const float apart = 3.25f * SynthEdit::browserFontScale(); // from the centre: a pixel and a half between them
			for (const float dx : { -apart, apart })
			{
				for (const float dy : { -apart, apart })
				{
					const gmpi::drawing::Point c{ center.x + dx, center.y + dy };
					canvas.add(new gmpi::forms::primitive::RoundedRectangle(outline, { c.x - radius, c.y - radius, c.x + radius, c.y + radius }, radius, radius));
				}
			}
		}
	};

	inline float propertiesTextAreaWidth(const gmpi::drawing::Rect& panelBounds)
	{
		return (panelBounds.right - panelBounds.left) - scrollBarWidth - 2.0f * outerMargin;
	}

	// Half-width (px) of the divider's grab zone near its line.
	constexpr float kDividerGrabHalfWidth{ 4.0f };

	// Invisible mouse target for the column divider. Emits only a RectangleMouseTarget (the
	// visible line is drawn separately in PropertiesBrowserView::render). Added to the Form BEFORE
	// the ScrollPortal so it sits first in the mouse list and is hit-tested LAST — the scrolling
	// content gets first refusal, so the divider only claims presses in the empty column gap.
	struct ColumnDividerHitView : public gmpi::ui::builder::View
	{
		gmpi::drawing::Rect bounds;
		std::function<void(const gmpi::forms::primitive::PointerEvent*)> onGrab;
		std::function<void(bool)> onHoverChange;

		explicit ColumnDividerHitView(gmpi::drawing::Rect pbounds) : bounds(pbounds) {}

		gmpi::drawing::Rect getBounds() const override { return bounds; }
		void setBounds(gmpi::drawing::Rect b) override { bounds = b; }

		void Render(gmpi_forms::Environment* /*env*/, gmpi::forms::primitive::Canvas& canvas) const override
		{
			auto* hit = new gmpi::forms::primitive::RectangleMouseTarget(bounds);
			canvas.add(hit);
			// onPointerDown_callback also makes wantsClicks() true, which is required for the
			// hover scan to route setHover() here.
			hit->onPointerDown_callback = onGrab;
			hit->onHover_callback = onHoverChange;
		}
	};
}

PropertiesBrowserView::PropertiesBrowserView(CSynthEditAppBase* p_app)
{
	app = p_app;
	columnFraction = std::clamp(app->settings.PropertiesLabelColumnFraction, kMinColumnFraction, kMaxColumnFraction);
	viewModel.installedFonts = [this]() -> const std::vector<std::string>& { return installedFonts(); };
	viewModel.invalidateViewLater = [this] { invalidateView(); };
}

PropertiesBrowserView::~PropertiesBrowserView()
{
	clear();

	app->UnRegisterObserver(&viewModel);
}

void PropertiesBrowserView::Init()
{
	app->RegisterObserver(&viewModel);

	renderVisuals();
	viewModel.observers2.push_back(this);
}

void PropertiesBrowserView::OnModelWillChange()
{
	clear();

	// When the displayed module changes, reset scroll to the top — otherwise a
	// smaller next-module's content can start scrolled off-screen. Skipped for
	// other refresh reasons (resize, theme change, parameter update) so the
	// user's scroll position is preserved. And for an edit that shows its module again.
	if (viewModel.currentModule != lastRenderedModule && !viewModel.reshowing)
	{
		if (auto* scroll = dynamic_cast<gmpi_forms::State<float>*>(env.findState("ScrollPortal.scroll")))
			scroll->set(0.0f);
		lastRenderedModule = viewModel.currentModule;
	}

	invalidateView();
}

// The font families the drawing system lists, in order. None where it can't list them.
const std::vector<std::string>& PropertiesBrowserView::installedFonts()
{
	if (fontsListed_ || !host)
		return fonts_;

	fontsListed_ = true;

	gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
	host->getDrawingFactory(unknown.put());
	gmpi::shared_ptr<gmpi::drawing::api::IFactory> factory;
	if (unknown)
		unknown->queryInterface(&gmpi::drawing::api::IFactory::guid, factory.put_void());

	for (int32_t i = 0; factory; ++i)
	{
		gmpi::ReturnString name;
		if (gmpi::ReturnCode::Ok != factory->getFontFamilyName(i, &name))
			break;

		// a combo's list is "name=id,...": a name with either can't go in one.
		if (!name.cppString.empty() && name.cppString.find_first_of(",=") == std::string::npos)
			fonts_.push_back(name.cppString);
	}

	const auto lower = [](std::string text) { for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return text; };
	std::sort(fonts_.begin(), fonts_.end(), [&lower](const std::string& a, const std::string& b) { return lower(a) < lower(b); });
	fonts_.erase(std::unique(fonts_.begin(), fonts_.end()), fonts_.end());
	return fonts_;
}

// create the builders (that create the drawable primatives)
void PropertiesBrowserView::Body()
{
	viewModel.list();

	if (!viewModel.current && !viewModel.page)
		return;

	// Column-divider hit target — added to the Form (as its first child, before the
	// ScrollPortal) so it is hit-tested LAST: the scrolling content gets first refusal, and
	// the divider only grabs presses that land in the empty column gap. It draws nothing (the
	// visible line is painted in render()); it just provides the drag + hover behaviour.
	{
		const float dividerX = dividerLineX();
		auto hit = std::make_unique<ColumnDividerHitView>(
			gmpi::drawing::Rect{ dividerX - kDividerGrabHalfWidth, bounds.top, dividerX + kDividerGrabHalfWidth, bounds.bottom });

		hit->onHoverChange = [this](bool over)
		{
			if (over != dividerHovered) { dividerHovered = over; redraw(); } // grey<->white line
		};
		hit->onGrab = [this](const gmpi::forms::primitive::PointerEvent* e)
		{
			draggingDivider = true;
			dividerDragStartFraction = columnFraction;
			e->boss->captureMouse([this](gmpi::drawing::Size delta)
			{
				const float w = propertiesTextAreaWidth(bounds);
				if (w > 1.0f)
				{
					columnFraction = std::clamp(columnFraction + delta.width / w, kMinColumnFraction, kMaxColumnFraction);
					viewModel.invalidateView(); // rebuild Body() with the new fraction (live feedback)
				}
			});
		};
		this->push_back(std::move(hit));
	}

	// must be before accessing ThreadLocalCurrentBuilder, since
	// it substitutes itself
	gmpi::ui::ScrollPortal _(bounds);

	using gmpi::ui::builder::fr;
	using gmpi::ui::builder::auto_size;
	using eAutoFlow = gmpi::ui::builder::ViewParent::eAutoFlow;

	// Section headings ("LAYOUT", "PINS", ...) track the preference alongside the rows.
	const float headingHeight = 14.f * SynthEdit::browserFontScale();

	gmpi::drawing::Rect textArea = bounds;
	textArea.right -= scrollBarWidth;
	textArea.left += outerMargin;
	textArea.right -= outerMargin;
	textArea.top += outerMargin;
	textArea.bottom -= outerMargin;

	// Fixed-pixel width of the label column, shared by every row grid so their value
	// editors line up and a single vertical divider marks the boundary for all of them.
	// (A fixed px — rather than an fr fraction — keeps the boundary identical across rows
	// that have different trailing columns, e.g. the file-browse button.)
	const float labelColumnWidth = std::clamp(columnFraction, kMinColumnFraction, kMaxColumnFraction) * (textArea.right - textArea.left);

	// outer vertical Grid: each row's height comes from its child via auto_size.
	gmpi::ui::Grid outer(
		  { .gap = lineSpacing(), .auto_flow = eAutoFlow::rows, .default_track_size = auto_size() }
		, textArea
	);

	// a heading is in capitals.
	const auto capitals = [](std::wstring text)
	{
		for (auto& ch : text)
			ch = static_cast<wchar_t>(std::towupper(ch));
		return WStringToUtf8(text);
	};

	// Pin rows

	// a small button that ends a row. Its action comes LAST in the click: the view is rebuilt, the button with it.
	const auto rowButton = [](const char* caption, std::function<void()> onClick)
	{
		auto button = std::make_unique<gmpi::ui::builder::ButtonView>(caption);
		button->onClick = std::move(onClick);
		gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::move(button));
	};

	// a row that is a name and such a button: '+' adds what is named, '-' removes it. With nothing to do, the name alone.
	const auto buttonRow = [&](const std::string& name, const char* caption, std::function<void()> onClick)
	{
		gmpi::ui::Grid row(
			  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { fr(1.0f), rowHeight() } }
			, {}
		);
		gmpi::ui::Label label(name);
		if (onClick)
			rowButton(caption, std::move(onClick));
	};

	// a colour's two cells: its hex, and a swatch that opens the picker.
	const auto colorCells = [](PinViewModel& pin)
	{
		gmpi::ui::TextEdit hex(pin.value);
		gmpi::ui::ColorSwatch swatch(pin.color);
	};

	// A gradient's stops: each a row of position, colour and '-', under a heading with a '+' for one more.
	const auto stopRows = [&](PinListViewModel& listed)
	{
		if (!listed.listsStops)
			return;

		buttonRow("Stops", "+", listed.addStop);

		for (auto& stop : listed.stops)
		{
			gmpi::ui::Grid row(
				  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f), rowHeight(), rowHeight() } }
				, {}
			);

			// a cell for each, even one a wire drives, to keep the columns.
			if (stop.position)
			{
				gmpi::ui::TextEdit value(stop.position->value);
			}
			else
			{
				gmpi::ui::Label filler("");
			}

			if (stop.color)
			{
				colorCells(*stop.color);
			}
			else
			{
				gmpi::ui::Label filler("");
				gmpi::ui::Label filler2("");
			}

			rowButton("-", stop.remove);
		}
	};

	// A row for each pin listed. A Style's are in groups, a line between them: its fill, its stroke, its glow.
	std::function<void(PinListViewModel&)> pinRows;
	pinRows = [&](PinListViewModel& listed)
	{
		for (auto& shown : listed.pins)
		{
			if (shown.startsGroup)
			{
				gmpi::ui::Spacer line({ 0, 0, 0, 0.5f * headingHeight });
			}

			switch (shown.row)
			{
			case PinRowKind::NoPaint:
				buttonRow(shown.name.get(), "+", shown.add);
				continue;

			case PinRowKind::NoGlow:
				buttonRow("Glow", "+", shown.add);
				continue;

			case PinRowKind::Glow:
				buttonRow("Glow", "-", shown.remove);
				break; // then the radius, as any pin

			case PinRowKind::Paint:
			{
				{
					gmpi::ui::Grid row(
						  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f), rowHeight() } }
						, {}
					);
					gmpi::ui::Label name(shown.name.get());

					// the kind of paint. A brush of some other kind is only named.
					if (shown.otherBrush.empty())
					{
						gmpi::ui::ComboBox paint(shown.paints, shown.paint);
					}
					else
					{
						gmpi::ui::Label other(shown.otherBrush);
					}

					rowButton("-", shown.remove);
				}

				pinRows(*shown.brush);
			}
			continue;

			case PinRowKind::Value:
				break;
			}

			// the pin's row: its name, then its value. With no value to set here, the name has the row.
			constexpr float buttonWidth{ 20 };
			std::vector<float> columns{ fr(1.0f) };
			if (PinValueKind::None != shown.valueKind)
				columns = { labelColumnWidth, fr(1.0f) };
			if (shown.namesFile)
				columns.push_back(buttonWidth);
			if (PinValueKind::Color == shown.valueKind)
				columns.push_back(rowHeight()); // its swatch

			gmpi::ui::Grid grid(
				  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = std::move(columns) }
				, {}
			);

			if (shown.canRename)
			{
				gmpi::ui::TextEdit name(shown.name);
			}
			else
			{
				gmpi::ui::Label label(shown.name.get());
			}

			switch (shown.valueKind)
			{
			case PinValueKind::Text:
			{
				gmpi::ui::TextEdit value(shown.value);
				value.view->multiLine = shown.valueMultiLine;
			}
			break;

			case PinValueKind::Choice:
			{
				gmpi::ui::ComboBox value(shown.choices, shown.choice);
			}
			break;

			case PinValueKind::Tick:
			{
				// a square at the left of the value column
				gmpi::ui::Grid boolCell({ .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { rowHeight() } }, {});
				gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::make_unique<gmpi::ui::builder::TickBox>(shown.tick));
			}
			break;

			case PinValueKind::Color:
				colorCells(shown);
				break;

			case PinValueKind::NoEditor:
			case PinValueKind::None:
				break;
			}

			if (shown.namesFile)
			{
				auto browseButton = std::make_unique<gmpi::ui::builder::FileBrowseButtonView>(gmpi::drawing::Rect{});

				// A pin the module writes (e.g. Wave Recorder's output file) browses with a Save
				// dialog, so a not-yet-existing name can be typed. One it only reads gets an Open
				// dialog, which neither insists on a new name nor warns about overwriting.
				browseButton->saveMode = shown.writesFile;
				browseButton->value.setSource(&shown.filePath);

				gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::move(browseButton));
			}
		}

		stopRows(listed);
	};

	// A page: what its panel shows behind its modules, and the styles it publishes for them.
	if (viewModel.page)
	{
		auto& page = *viewModel.page;
		gmpi::ui::Label heading("PAGE", { 0, 0, 0, headingHeight });

		{
			gmpi::ui::Grid row(
				  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f) } }
				, {}
			);
			gmpi::ui::Label label("Background");
			gmpi::ui::ComboBox kind(page.backgrounds, page.background);
		}

		if (page.hasBrush)
		{
			gmpi::ui::Grid row(
				  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f), rowHeight() } }
				, {}
			);
			gmpi::ui::Label label("Color");
			gmpi::ui::TextEdit hex(page.color);
			gmpi::ui::ColorSwatch swatch(page.swatch);
		}

		// each under its name, which a Use Style looks it up by: '-' removes it, '+' adds one.
		if (page.addStyle || !page.styles.empty())
		{
			gmpi::ui::Spacer spacer({ 0, 0, 0, headingHeight });
			buttonRow("STYLES", "+", page.addStyle);

			for (auto& style : page.styles)
			{
				gmpi::ui::Spacer line({ 0, 0, 0, 0.5f * headingHeight });
				{
					gmpi::ui::Grid row(
						  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { fr(1.0f), rowHeight() } }
						, {}
					);

					if (style.name)
					{
						gmpi::ui::TextEdit name(*style.name);
					}
					else
					{
						gmpi::ui::Label name("");
					}

					rowButton("-", style.remove);
				}

				if (style.pins)
					pinRows(*style.pins);
			}
		}

		return;
	}

	auto& module = *viewModel.current;

	// Module type heading
	{
		gmpi::ui::Label heading(capitals(Utf8ToWstring(module.type)), { 0, 0, 0, headingHeight });
	}

	// Module name field
	{
		gmpi::ui::TextEdit name(module.name);
		name.view->bounds = { 0, 0, 0, rowHeight() }; // height is what the outer Grid reads via auto_size
	}

	// Layout section (panel view only): Figma-style X/Y/W/H editors for the object's panel layout rectangle.
	if (module.hasLayout)
	{
		gmpi::ui::Spacer spacer({ 0, 0, 0, headingHeight });
		gmpi::ui::Label heading("LAYOUT", { 0, 0, 0, headingHeight });

		const auto layoutRow = [&](const char* name, gmpi_forms::State<std::string>& number)
		{
			gmpi::ui::Grid row(
				  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f) } }
				, {}
			);
			gmpi::ui::Label label(name);
			gmpi::ui::TextEdit edit(number);
		};

		layoutRow("X", module.layoutX);
		layoutRow("Y", module.layoutY);
		layoutRow("W", module.layoutW);
		layoutRow("H", module.layoutH);
	}

	if (auto& own = *viewModel.ownPins; !own.pins.empty())
	{
		gmpi::ui::Spacer spacer({ 0, 0, 0, headingHeight });
		gmpi::ui::Label heading("PINS", { 0, 0, 0, headingHeight });

		pinRows(own);
	}

	// Font and Style: the module wired to each such pin, under the pin's name. '-' removes it, '+' adds one, the four circles list the published styles.
	for (auto& section : viewModel.sections)
	{
		gmpi::ui::Spacer spacer({ 0, 0, 0, headingHeight });

		const auto title = capitals(Utf8ToWstring(section.name));
		if (!section.listsStyles)
		{
			if (section.remove)
				buttonRow(title, "-", section.remove);
			else
				buttonRow(title, "+", section.add);
		}
		else
		{
			gmpi::ui::Grid row(
				  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { fr(1.0f), rowHeight(), rowHeight() } }
				, {}
			);
			gmpi::ui::Label label(title);

			auto styles = std::make_unique<StylesButtonView>();
			styles->enum_list.setSource(&section.styles);
			styles->enum_value.setSource(&section.style);
			styles->enabled = !section.styles.get().empty();
			styles->toolTip = styles->enabled ? "Apply a published style" : "No published styles";
			gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::move(styles));

			if (section.remove)
				rowButton("-", section.remove);
			else
				rowButton("+", section.add);
		}

		// a published style: its name, in place of its rows.
		if (section.applied)
		{
			gmpi::ui::Label name(*section.applied, { 0, 0, 0, rowHeight() });
		}
		else if (section.pins)
		{
			pinRows(*section.pins);
		}
	}

	if (!viewModel.parameters.empty())
	{
		gmpi::ui::Spacer spacer({ 0, 0, 0, headingHeight });
		gmpi::ui::Label heading("PARAMETERS", { 0, 0, 0, headingHeight });

		for (auto& param : viewModel.parameters)
		{
			// Each parameter is a vertical sub-Grid wrapping all of its rows.
			gmpi::ui::Grid paramGroup(
				  { .gap = lineSpacing(), .auto_flow = eAutoFlow::rows, .default_track_size = auto_size() }
				, {}
			);

			// Name row (full-width single cell)
			// TODO !!! Placeholder Text - faint, italicized text inside the field (e.g., "e.g., john@example.com") that disappears upon clicking or typing.
			if (param.canRename)
			{
				gmpi::ui::TextEdit name(param.name);
				name.view->bounds = { 0, 0, 0, rowHeight() };
				name.view->multiLine = true;
			}
			else
			{
				gmpi::ui::Label label(param.name.get(), { 0, 0, 0, rowHeight() });
			}

			// Hint row
			{
				gmpi::ui::Grid hintRow(
					  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f) } }
					, {}
				);
				gmpi::ui::Label label("Hint");
				gmpi::ui::TextEdit hint(param.hint);
				hint.view->multiLine = true;
			}

			// Value row
			{
				constexpr float buttonWidth{ 20 };

				gmpi::ui::Grid valueRow(
					  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = param.namesFile ? std::vector<float>{ labelColumnWidth, fr(1.0f), buttonWidth } : std::vector<float>{ labelColumnWidth, fr(1.0f) } }
					, {}
				);

				gmpi::ui::Label label("Value");

				switch (param.valueKind)
				{
				case ValueKind::Text:
				{
					gmpi::ui::TextEdit value(param.value);
					value.view->multiLine = param.valueMultiLine;
				}
				break;

				case ValueKind::Choice:
				{
					gmpi::ui::ComboBox value(param.choices, param.choice);
				}
				break;

				case ValueKind::Tick:
				{
					// a square at the left of the value column
					gmpi::ui::Grid boolCell({ .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { rowHeight() } }, {});
					gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::make_unique<gmpi::ui::builder::TickBox>(param.tick));
				}
				break;

				case ValueKind::None:
					break;
				}

				if (param.namesFile)
				{
					auto browseButton = std::make_unique<gmpi::ui::builder::FileBrowseButtonView>(gmpi::drawing::Rect{});
					browseButton->saveMode = param.writesFile; // see the pin browse button above
					browseButton->value.setSource(&param.filePath);

					gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::move(browseButton));
				}
			}

			if (param.hasRange)
			{
				for (int i = 0; i < 2; ++i)
				{
					gmpi::ui::Grid lowHighRow(
						  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f) } }
						, {}
					);
					gmpi::ui::Label label(i ? "High" : "Low");
					gmpi::ui::TextEdit limit(i ? param.high : param.low);
				}
			}

			// Toggle group (vertical Grid with 3 fixed-height rows)
			{
				gmpi::ui::Grid toggleGroup({ .gap = lineSpacing(), .auto_rows = rowHeight() }, {});
				gmpi::ui::ToggleSwitch t1("Ignore Program Change", param.ignoreProgramChange);
				gmpi::ui::ToggleSwitch t2("Private"              , param.isPrivate);
				gmpi::ui::ToggleSwitch t3("Stateful"             , param.stateful);
			}

			// It shows the parameter's MIDI automation, however it is set (Learn/Unlearn, the MIDI dialog, a controller the DSP learns).
			if (param.hasMidi)
			{
				gmpi::ui::Grid midiRow(
					  { .gap = lineSpacing(), .auto_rows = rowHeight(), .auto_flow = eAutoFlow::columns, .column_widths = { labelColumnWidth, fr(1.0f) } }
					, {}
				);
				gmpi::ui::Label label("MIDI");

				auto popupMenuView = std::make_unique<gmpi::ui::builder::PopupMenuView>();
				popupMenuView->text2.setSource(&param.midi);
				popupMenuView->menuItems.setSource(&param.midi.menu);
				popupMenuView->onItemSelected = [&midi = param.midi](int32_t item) { midi.choose(item); };

				gmpi::ui::builder::ThreadLocalCurrentBuilder->push_back(std::move(popupMenuView));
			}

			// Trailing spacer separating this parameter from the next.
			gmpi::ui::Spacer trailing({ 0, 0, 0, headingHeight });
		}
	}
}

float PropertiesBrowserView::dividerLineX() const
{
	// Must match Body(): textArea.left = bounds.left + outerMargin; the label column is a
	// fixed px = fraction * textArea width; the line sits in the centre of the column gap.
	const float textAreaLeft = bounds.left + outerMargin;
	const float labelColumnWidth = std::clamp(columnFraction, kMinColumnFraction, kMaxColumnFraction) * propertiesTextAreaWidth(bounds);
	return textAreaLeft + labelColumnWidth + lineSpacing() * 0.5f;
}

gmpi::ReturnCode PropertiesBrowserView::onPointerUp(gmpi::drawing::Point point, int32_t flags)
{
	if (draggingDivider)
	{
		draggingDivider = false;

		// End the capture. Form::onPointerUp clears its onMouseMove delta-callback but does
		// not release the host-level pointer capture, so do that here (else HostedView keeps
		// its isCaptured poll armed after the drag).
		const auto rc = Form::onPointerUp(point, flags);
		if (inputhost)
			inputhost->releaseCapture();

		// Persist the new width once, on release — but only if it actually changed (a press
		// in the gap that didn't move shouldn't rewrite the settings file).
		if (app && columnFraction != dividerDragStartFraction)
		{
			app->settings.PropertiesLabelColumnFraction = columnFraction;
			app->SaveSettings();
		}
		return rc;
	}

	return Form::onPointerUp(point, flags);
}

float PropertiesBrowserView::currentScrollOffset()
{
	// The ScrollPortal registers its vertical scroll (<= 0, 0 = top) under this key.
	if (auto* s = dynamic_cast<gmpi_forms::State<float>*>(env.findState("ScrollPortal.scroll")))
		return s->get();
	return 0.0f;
}

void PropertiesBrowserView::collectRows(gmpi::ui::builder::ViewParent* container)
{
	namespace b = gmpi::ui::builder;
	for (auto& child : container->childViews)
	{
		b::View* v = child.get();

		// Inert rows never highlight: section headings are TextLabelViews, spacers/dividers
		// are Seperators.
		if (dynamic_cast<b::TextLabelView*>(v) || dynamic_cast<b::Seperator*>(v))
			continue;

		// A vertical sub-grid (e.g. the toggle group) is a container of rows, not a row —
		// recurse so each toggle highlights individually. A horizontal grid IS one row.
		if (auto* g = dynamic_cast<b::Grid*>(v); g && g->spec.auto_flow == b::ViewParent::eAutoFlow::rows)
		{
			collectRows(g);
			continue;
		}

		contentRowRects.push_back(v->getBounds());
	}
}

void PropertiesBrowserView::collectContentRowRects()
{
	namespace b = gmpi::ui::builder;
	contentRowRects.clear();
	rowHighlightActive = false; // the rows just changed; re-established on the next mouse move

	// Form children are [divider hit target, ScrollPortal]; the rows live under the ScrollPortal.
	for (auto& child : childViews)
	{
		if (auto* sp = dynamic_cast<b::ScrollPortal*>(child.get()))
		{
			collectRows(sp);
			break;
		}
	}
}

void PropertiesBrowserView::updateRowHighlight(gmpi::drawing::Point point)
{
	const float scroll = currentScrollOffset();
	const float contentRight = bounds.right - scrollBarWidth; // exclude the scrollbar strip

	bool found = false;
	gmpi::drawing::Rect newRect{};

	if (point.x >= bounds.left && point.x < contentRight)
	{
		// Rows are stored unscrolled; the portal draws them moved by the scroll, so undo that.
		const float unscrolledY = point.y - scroll;
		for (const auto& r : contentRowRects)
		{
			if (unscrolledY >= r.top && unscrolledY < r.bottom)
			{
				newRect = r;
				found = true;
				break;
			}
		}
	}

	if (found != rowHighlightActive || (found && newRect != hoveredRowRect))
	{
		rowHighlightActive = found;
		hoveredRowRect = newRect;
		redraw();
	}
}

gmpi::ReturnCode PropertiesBrowserView::onPointerMove(gmpi::drawing::Point point, int32_t flags)
{
	if (!draggingDivider) // don't chase the highlight while resizing the column
		updateRowHighlight(point);

	return Form::onPointerMove(point, flags);
}

gmpi::ReturnCode PropertiesBrowserView::setHover(bool isMouseOverMe)
{
	if (!isMouseOverMe && rowHighlightActive)
	{
		rowHighlightActive = false;
		redraw();
	}
	return Form::setHover(isMouseOverMe);
}

void PropertiesBrowserView::renderVisuals()
{
	Form::renderVisuals();
	collectContentRowRects(); // the tree was rebuilt — recapture row bounds for the hover highlight
}

void PropertiesBrowserView::renderBackground(gmpi::drawing::Graphics& g)
{
	Form::renderBackground(g);

	// Row-hover highlight, drawn behind the content: a subtle translucent band over the row
	// under the mouse (content rows only).
	if (rowHighlightActive)
	{
		const float scroll = currentScrollOffset();
		// moved by the scroll, as the portal moves the rows
		gmpi::drawing::Rect hr{
			hoveredRowRect.left,
			hoveredRowRect.top + scroll,
			hoveredRowRect.right,
			hoveredRowRect.bottom + scroll
		};

		// keep it inside the visible content area (not over the top/bottom margins or scrollbar)
		hr.top = std::max(hr.top, bounds.top);
		hr.bottom = std::min(hr.bottom, bounds.bottom);
		hr.right = std::min(hr.right, bounds.right - scrollBarWidth);

		if (hr.bottom > hr.top)
		{
			const auto tint = (gmpi::ui::themeModeStorage() == gmpi::ui::ThemeMode::Dark)
				? gmpi::drawing::colorFromHex(0xFFFFFFu, 0.06f)   // lighten on dark
				: gmpi::drawing::colorFromHex(0x000000u, 0.05f);  // darken on light
			auto brush = g.createSolidColorBrush(tint);
			g.fillRectangle(hr, brush);
		}
	}
}

gmpi::ReturnCode PropertiesBrowserView::render(gmpi::drawing::api::IDeviceContext* drawingContext)
{
	Form::render(drawingContext);

	gmpi::drawing::Graphics g(drawingContext);

	// Column divider: a fixed full-height line over the content, marking the shared
	// label|value boundary. Invisible when idle, a light grey while the mouse is over it
	// (matching the scrollbar thumb — the panel's other grabbable chrome). Only a module or a page has the columns.
	if (viewModel.current || viewModel.page)
	{
		const float x = dividerLineX();
		auto brush = g.createSolidColorBrush(dividerHovered ? currentTheme().scrollbarThumb : gmpi::drawing::Colors::TransparentBlack);
		g.fillRectangle(gmpi::drawing::Rect{ x - 0.5f, bounds.top, x + 0.5f, bounds.bottom }, brush);
	}

	return gmpi::ReturnCode::Ok;
}
