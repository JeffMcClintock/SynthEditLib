#pragma once
#include "helpers/Timer.h"
#include "../shared/unicode_conversion2.h"

struct NumberEditClient
{
    virtual void repaintText() = 0;
    virtual void setEditValue(std::string value) = 0;
    virtual void endEditValue() = 0;
};

std::string toUtf8(const std::u32string& utf32)
{
	return FastUnicode::Utf32ToUtf8(utf32);
}

class GlyphArrangement
{
public:
	struct Glyph
	{
        char32_t c;
        float left{};
        float right{};
	};
    float height{};

    std::u32string text_utf32;
	std::string text_utf8;
    std::vector<Glyph> glyphs;

    // the glyphs were measured in the old font; re-measure them all at the next render.
    void clearLayout()
    {
        glyphs.clear();
        height = 0.0f;
    }

#if 0
    void init(std::string_view s, gmpi::drawing::TextFormat& textFormat)
    {
        glyphs.clear();

        const auto overallSize = textFormat.getTextExtentU(s);
		height = overallSize.height;

        // calculate the glyfs top-left aligned, then adjust later.
        for (int i = 0; i < s.size(); ++i)
        {
			auto& c = s[i];
            auto boundsIndividual = textFormat.getTextExtentU({ &c, 1 });
            auto sizeCumulative   = textFormat.getTextExtentU({s.begin(), s.begin() + i + 1});

            glyphs.push_back({ (char32_t) c, sizeCumulative.width - boundsIndividual.width, sizeCumulative.width });
        }
    }
#endif

    bool setText(std::u32string newText)
    {
		const bool changed = text_utf32 != newText;

        if (changed)
        {
            text_utf32 = newText;
			text_utf8 = toUtf8(newText);

            // glyphs are expensive to measure, so only do it if text has changed.
            // calc number of characters in common from start of string.
            int common = 0;
            for (; common < glyphs.size() && common < text_utf32.size(); ++common)
            {
                if (glyphs[common].c != newText[common])
                    break;
            }
            // erase any no longer wanted extra glyfs
            if (common < glyphs.size())
            {
                glyphs.erase(glyphs.begin() + common, glyphs.end());
            }
        }

        return changed;
	}

    bool setText(std::string_view newText)
    {
        // convert string to UTF-32 on the assumption that most glyfs will resolve to one utf32 char (not always true)
        return setText(FastUnicode::Utf8ToUtf32(newText));
    }

    void update(gmpi::drawing::TextFormat& textFormat)
    {
        // calculate the glyfs top-left aligned, then adjust later.
        if (glyphs.size() < text_utf32.size())
        {
            std::string allChars = text_utf8.substr(0, glyphs.size());

            gmpi::drawing::Size sizeCumulative{};
            for (auto i = glyphs.size(); i < text_utf32.size(); ++i)
            {
                std::string charUtf8 = FastUnicode::Utf32ToUtf8(std::u32string_view(&text_utf32[i], 1));

                allChars += charUtf8;
                auto boundsIndividual = textFormat.getTextExtentU({ charUtf8.data(), charUtf8.size() });
                sizeCumulative = textFormat.getTextExtentU({ allChars.begin(), allChars.end() });

                glyphs.push_back({ text_utf32[i], sizeCumulative.width - boundsIndividual.width, sizeCumulative.width });
            }

            height = sizeCumulative.height;
        }

        // no text yet: the height of a line, for the cursor.
        if (height <= 0.0f)
            height = textFormat.getTextExtentU("X").height;
    }

	gmpi::drawing::Rect getGlyfBounds(int i) const
	{
        if (glyphs.empty())
            return {};

		return { glyphs[i].left, 0.0f, glyphs[i].right, height};
	}
};

class NumberEdit : public gmpi::TimerClient, public gmpi::api::IKeyListenerCallback
{
    NumberEditClient& client;
    int timerCounter = 0;

    int selectedFrom = -1;
    int selectedTo = -1;
	int cursorPos = -1;     // 0 - left off all chars, through to text.length() - right of all chars.
    float renderedTextLeft{}; // text origin x from the last render(), for click-to-position the caret
    GlyphArrangement numberEditGlyfs;
    gmpi::shared_ptr<gmpi::api::IKeyListener> listener;

public:
    bool anyText = false; // takes every character typed, not only those of a number
    bool escaped = false; // the edit ended with <ESC>. For endEditValue().
    gmpi::drawing::Color selectionColor = gmpi::drawing::Colors::Green; // behind the selected text
    gmpi::drawing::Color selectedTextColor = gmpi::drawing::Colors::Red;

    NumberEdit(NumberEditClient& pclient) : client(pclient)
    {
    }

    // call when the font changes (e.g. it's sized to the control and the control was resized).
    void clearLayout()
    {
        numberEditGlyfs.clearLayout();
    }

    std::string unsavedText() const
    {
        return toUtf8(numberEditGlyfs.text_utf32);
    }

	void setText(std::string newText)
	{
		if (numberEditGlyfs.setText(newText))
		{
			client.repaintText();
		}
	}

    void show(gmpi::api::IDialogHost* dialogHost, const gmpi::drawing::Rect* bounds)
    {
        escaped = false;
        selectedFrom = 0;
        selectedTo = cursorPos = static_cast<int32_t>(numberEditGlyfs.text_utf32.length());

        // grab Keyboard Focus
        gmpi::shared_ptr<gmpi::api::IUnknown> ret;
        dialogHost->createKeyListener(bounds, ret.put());
		listener = ret.as<gmpi::api::IKeyListener>();

        if(listener)
            listener->showAsync(static_cast<gmpi::api::IKeyListenerCallback*>(this));

        client.repaintText();

		startTimerHz(10);
    }

    void hide()
    {
        stopTimer();

        listener = {};

        cursorPos = -2;
        selectedFrom = selectedTo = -1;

        client.endEditValue();
        client.repaintText();
    }

    // Move the caret to the glyph boundary nearest local x (same coord space as render()'s bounds),
    // collapsing any selection - i.e. clicking within the text positions the cursor like a normal
    // text editor. No-op when not editing.
    void moveCursorToX(float x)
    {
        if (cursorPos < 0)
            return;

        const float local = x - renderedTextLeft;
        int pos = static_cast<int>(numberEditGlyfs.glyphs.size()); // past the last glyph
        for (size_t i = 0; i < numberEditGlyfs.glyphs.size(); ++i)
        {
            const auto& gl = numberEditGlyfs.glyphs[i];
            if (local < 0.5f * (gl.left + gl.right)) // left of this glyph's midpoint
            {
                pos = static_cast<int>(i);
                break;
            }
        }

        cursorPos = pos;
        selectedFrom = selectedTo = cursorPos; // collapse selection
        timerCounter = 0;                      // show the caret immediately
        client.repaintText();
    }

    /* todo
    void visibilityChanged() // override
    {
        if (isVisible())
        {
            startTimer()
            startTimerHz(10);
            timerCounter = 0;
            client.repaintText();
        }
        else
        {
            stopTimer();
            timerCounter = 100;
        }
    }
    */

    bool cursorBlinkState(int glyfCount)
    {
        return timerCounter < 6 && cursorPos >= 0 && cursorPos <= glyfCount;
    }

    bool onTimer() override
    {
        if (timerCounter++ > 10)
            timerCounter = 0;

        if (timerCounter == 6 || timerCounter == 0)
            client.repaintText();

        return true;
    }

    // IKeyListenerCallback
    void onKeyUp(int32_t key, int32_t flags) override
    {
    }
    void onLostFocus(gmpi::ReturnCode result) override
    {
        hide();
    }

    void onKeyDown(int32_t key, int32_t flags) override
    {
		auto text = numberEditGlyfs.text_utf32;

        switch (key)
        {
        case 0x09: // <TAB>
        case 0x0D: // <ENTER>
		{
			client.setEditValue(toUtf8(text));
			hide();
			return; // client may have updated text_utf32, don't overwrite that
		}
		break;

		case 0x1B: // <ESC>
		{
			escaped = true;
			hide();
			return;
		}
		break;

        case 0x08: // <BACKSPACE>
        case 0x7F: // ASCII DEL: the macOS backspace key, Windows Ctrl+Backspace
        case gmpi::api::keys::Delete:
        {
            if (selectedFrom == selectedTo)
            {
                if (key != gmpi::api::keys::Delete)
                {
                    // remove prev character
                    if (cursorPos > 0)
                    {
                        text = text.substr(0, cursorPos - 1) + text.substr(cursorPos);
                        cursorPos--;
                    }
                }
                else // <DEL>
                {
                    // remove next character
                    if (cursorPos < text.length())
                    {
                        text = text.substr(0, cursorPos) + text.substr(cursorPos + 1);
                    }
                }
            }
            else
            {
                // remove highlighted text
                text = text.substr(0, selectedFrom) + text.substr(selectedTo);
                cursorPos = selectedTo = selectedFrom;
            }
        }
        break;

        case gmpi::api::keys::Left:
        {
			const auto prevCursor = cursorPos;
            cursorPos = (std::max)(cursorPos - 1, 0);

            if (flags & static_cast<int32_t>(gmpi::api::PointerFlags::KeyShift))
            {
				if (prevCursor == selectedFrom)
					selectedFrom = cursorPos;
				else
					selectedTo = cursorPos;
            }
            else
            {
                selectedFrom = cursorPos;
                selectedTo = cursorPos;
            }
        }
        break;

        case gmpi::api::keys::Right:
        {
            const auto prevCursor = cursorPos;
            cursorPos = (std::min)(cursorPos + 1, (int) text.size());

            if (flags & static_cast<int32_t>(gmpi::api::PointerFlags::KeyShift))
            {
                if (prevCursor == selectedTo)
                    selectedTo = cursorPos;
                else
                    selectedFrom = cursorPos;
            }
            else
            {
                selectedFrom = cursorPos;
                selectedTo = cursorPos;
            }
        }
        break;

        default:
        {
            if (flags & static_cast<int32_t>(gmpi::api::PointerFlags::KeyControl)) // <ctrl> key
            {
                switch (key)
                {
                case 'a':
                case 'A':
                {
                    // <ctrl> + A : Select All
                    selectedFrom = 0;
                    selectedTo = static_cast<int32_t>(text.length());
                    cursorPos = static_cast<int32_t>(text.length());
                }
                break;
/*
                case 'v':
                case 'V':
                {
                    // <ctrl> + V : Paste
                    int test = 9;
                }
                break;
*/

				};
            }
            else
            {
                switch (key)
                {
                default:
                    if (!anyText || key < 0x20 || (key >= 0xE000 && key <= 0xF8FF)) // not controls, nor the private-use keys (arrows)
                        break;
                    [[fallthrough]];

                case '0': case '1': case '2': case '3': case '4': case '5': case '6': case '7': case '8': case '9': case '.': case '+': case '-':
                {
                    if (selectedFrom != selectedTo)
                    {
                        text = text.substr(0, selectedFrom) + (char32_t)key + text.substr(selectedTo);
                        cursorPos = selectedFrom + 1;
                    }
                    else
                    {
                        text = text.substr(0, cursorPos) + (char32_t)key + text.substr(cursorPos);
                        cursorPos++;
                    }
                    selectedFrom = selectedTo = cursorPos;
                }
                break;
                };
            }
        }
        break;
        };

        timerCounter = 0; // show cursor
        client.repaintText();

		if(numberEditGlyfs.setText(text))
		{
			client.repaintText();
		}

        /*
		if (textBefore != text)
		{
            if (textBefore.size() > 0 && text == textBefore.substr(0, textBefore.size() - 1))
            {
                // removing from back of string can be quicker than recalculating entire layout by just removing last glyf
				numberEditGlyfs.glyphs.pop_back();
            }
            else
            {
                numberEditGlyfs.glyphs.clear();
            }
		}
        */
    }
    void cut(gmpi::api::IString* returnString) override
    {
        if (selectedFrom >= numberEditGlyfs.text_utf8.size())
            returnString->setData("", 0);
        else
            returnString->setData(numberEditGlyfs.text_utf8.data() + selectedFrom, selectedTo - selectedFrom);

        if (selectedFrom != selectedTo)
        {
            auto text = numberEditGlyfs.text_utf32;
            text = text.substr(0, selectedFrom) + text.substr(selectedTo);
            cursorPos = selectedTo = selectedFrom;

            if (numberEditGlyfs.setText(text))
            {
                client.repaintText();
            }
        }
    }
    void copy(gmpi::api::IString* returnString) override
    {
		if (selectedFrom >= numberEditGlyfs.text_utf8.size())
			returnString->setData("", 0);
		else
    		returnString->setData(numberEditGlyfs.text_utf8.data() + selectedFrom, selectedTo - selectedFrom);
    }

    void paste(const char* ptext, size_t psize) override
    {
        auto text = numberEditGlyfs.text_utf32;

        // remove highlighted text
        if (selectedFrom != selectedTo)
        {
            text = text.substr(0, selectedFrom) + text.substr(selectedTo);
            cursorPos = selectedTo = selectedFrom;
        }

        // convert to glyfs
		const std::string_view utf8(ptext, psize);
		const std::u32string utf32 = FastUnicode::Utf8ToUtf32(utf8);

        // paste into string
        text = text.substr(0, cursorPos) + utf32 + text.substr(cursorPos);
        cursorPos += utf32.size();

        if (numberEditGlyfs.setText(text))
        {
            client.repaintText();
        }
    }

    // textFormat must be created with default alightment (top-left)
    void render(
          gmpi::drawing::Graphics& g
        , gmpi::drawing::TextFormat& textFormat
        , gmpi::drawing::Rect bounds
        , gmpi::drawing::Color textColor = gmpi::drawing::Colors::White
        , gmpi::drawing::TextAlignment textAlignment = gmpi::drawing::TextAlignment::Center
        , gmpi::drawing::ParagraphAlignment paragraphAlignment = gmpi::drawing::ParagraphAlignment::Center
    )
    {
		numberEditGlyfs.update(textFormat);

        const float textWidth = numberEditGlyfs.glyphs.empty() ? 0.0f : numberEditGlyfs.glyphs.back().right;
        const auto& textHeight = numberEditGlyfs.height;

        switch (textAlignment)
        {
        case gmpi::drawing::TextAlignment::Leading:
            break;
        case gmpi::drawing::TextAlignment::Trailing:
            bounds.left = bounds.right - textWidth;
            break;
        case gmpi::drawing::TextAlignment::Center:
            bounds.left = 0.5f * (bounds.left + bounds.right - textWidth);
            break;
        }

        switch (paragraphAlignment)
        {
        case gmpi::drawing::ParagraphAlignment::Near:
            break;
        case gmpi::drawing::ParagraphAlignment::Far:
            bounds.top = bounds.bottom - textHeight;
            break;
        case gmpi::drawing::ParagraphAlignment::Center:
            bounds.top = 0.5f * (bounds.top + bounds.bottom - textHeight);
            break;
        }

        renderedTextLeft = bounds.left; // remember where the text was drawn, for click-to-position

        auto brush = g.createSolidColorBrush(textColor);
        g.drawTextU(numberEditGlyfs.text_utf8, textFormat, bounds, brush);

        // Highlight selection
        if (selectedFrom != selectedTo)
        {
            gmpi::drawing::Rect highlightRect = unionRect(numberEditGlyfs.getGlyfBounds(selectedFrom), numberEditGlyfs.getGlyfBounds(selectedTo - 1));
            
			highlightRect.left += bounds.left;
			highlightRect.right += bounds.left;
			highlightRect.top += bounds.top;
			highlightRect.bottom += bounds.top;

            {
                gmpi::drawing::ClipDrawingToBounds _(g, highlightRect);

                // highlight background
                g.clear(selectionColor);

                // highlight foreground
                brush.setColor(selectedTextColor);

                g.drawTextU(numberEditGlyfs.text_utf8, textFormat, bounds, brush);
            }
        }

        // draw a cursor
        if (cursorBlinkState(static_cast<int32_t>(numberEditGlyfs.glyphs.size())))
        {
            float cursorX{ bounds.left};
			const auto glyfCount = numberEditGlyfs.glyphs.size();
            if (glyfCount > 0 && cursorPos > 0)
            {
                if (cursorPos >= glyfCount)
                {
                    cursorX += numberEditGlyfs.glyphs.back().right;
                }
                else
                {
                    cursorX += 0.5f * (numberEditGlyfs.glyphs[cursorPos - 1].right + numberEditGlyfs.glyphs[cursorPos].left);
                }
            }
            float top = bounds.top;
            float bottom = top + numberEditGlyfs.height;

            brush.setColor(textColor);
            g.drawLine({ cursorX, top - 2 }, { cursorX, bottom + 2 }, brush, 2.0f);
        }

#if 0 // debug glyf bounds

        brush.setColor(gmpi::drawing::Colors::Gray);
        for (int i = 0 ; i < numberEditGlyfs.glyphs.size() ; ++i)
        {
			gmpi::drawing::Rect r = numberEditGlyfs.getGlyfBounds(i);
            //			r.offset(bounds.left, bounds.top);
            g.drawRectangle(r, brush, 0.5f);
        }
#endif

    }

#if 0 // todo
    void mouseDown(const juce::MouseEvent& event) override
    {
        if (isVisible() && !getBounds().contains(event.getPosition()))
            hide();
    }

    void drawEditorText(juce::Graphics& g, juce::GlyphArrangement* editableGlyphs, juce::Path allTextPath)
    {
        g.fillPath(allTextPath);

        if (editableGlyphs == nullptr || !isVisible())
            return;

        // Highlight selection
        if (selectedFrom != selectedTo)
        {
            //_RPTN(0, "SELECTION FROM %d To %d\n", numberEdit.selectedFrom, numberEdit.selectedTo);
            const auto numbersRect = editableGlyphs->getBoundingBox(selectedFrom, selectedTo - selectedFrom, true);
            g.setColour(juce::Colour(0xff9FB0B3));
            g.fillRect(numbersRect);

            g.saveState();
            g.reduceClipRegion(numbersRect.toNearestInt());

            g.setColour(juce::Colours::black);
            g.fillPath(allTextPath);

            g.restoreState();
        }

        drawCursor(g, *editableGlyphs);
    }

    void drawCursor(juce::Graphics& g, juce::GlyphArrangement& editableGlyphs)
    {
        if (!cursorBlinkState(editableGlyphs.getNumGlyphs()))
            return;

        const auto boundingBox = editableGlyphs.getBoundingBox(0, editableGlyphs.getNumGlyphs(), true);

        float cursorX = boundingBox.getRight();
        if (cursorPos < editableGlyphs.getNumGlyphs())
        {
            auto& glyph = editableGlyphs.getGlyph(cursorPos);
            cursorX = glyph.getLeft() + 1;
        }

        g.setColour(juce::Colour(0xffE4F9FE));
        g.drawLine(cursorX, boundingBox.getY(), cursorX, boundingBox.getBottom(), 2.0f);
    }
#endif

    GMPI_QUERYINTERFACE_METHOD(gmpi::api::IKeyListenerCallback);
	GMPI_REFCOUNT
}; 
