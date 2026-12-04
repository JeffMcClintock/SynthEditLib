#if defined(__has_include)
#if __has_include(<version>)
#include <version>
#endif
#endif

#include <optional>
#include <algorithm>
#include <format>
#include "se_filesystem.h"
#include <charconv>
#include <fstream>
#include <iterator>
#define _USE_MATH_DEFINES
#include <math.h>
#include "helpers/GmpiPluginEditor.h"
#include "helpers/GmpiPluginEditor2.h"
#include "../shared/MonoDirectionalPins.h" // In<T> / Out<T> / ObjectIn<T> / ObjectOut<T>
#include "helpers/CachedBlur.h"
#include "helpers/BitmapMask.h"
#include "helpers/AnimatedBitmap.h"
#include "helpers/SvgParser.h"
#include "helpers/ContextMenuHelper.h"
#include "backends/Gfx_base.h" // a geometry sink that turns arcs and quadratics into cubics
#include "NumberEditClient.h"
#include "Extensions/EmbeddedFile.h"
#include "Extensions/PinCount.h"
#include "Extensions/ParentSize.h"
#include "Extensions/DrawsInParent.h"
#include "Extensions/Designer.h"
#include "../shared/unicode_conversion.h"
#include "mfc_emulation.h"

using namespace gmpi;
using namespace gmpi::editor2;
using namespace gmpi::drawing;

SE_DECLARE_INIT_STATIC_FILE(GmpiUiTest)

class GmpiUiTest : public gmpi::editor::PluginEditor, public NumberEditClient
{
    cachedBlur blur;
    NumberEdit numberEdit;
    float value{23.5f};
	bool isHovered{};

	void updateTextFromValue()
	{
        // snprintf, not std::format: floating-point std::format needs macOS 13.3 and
        // plugins deploy to 10.15.
        char s[64];
        snprintf(s, sizeof(s), "%.2f", value);
        numberEdit.setText(s);
	}

public:
	GmpiUiTest() : numberEdit(*this)
	{
    }

	ReturnCode setHost(gmpi::api::IUnknown* host) override
	{
		const auto result = PluginEditor::setHost(host);
		updateTextFromValue();
		return result;
	}

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        g.clear(Colors::Black);

        if (isHovered)
        {
            // draw the object blurred
            blur.draw(
                g
                , bounds
                , [this](Graphics& g)
                {
                    auto brush = g.createSolidColorBrush(Colors::White); // always draw the mask in white. Change the final color via blur.tint
                    g.drawCircle({ 50, 50 }, 40, brush, 5.0f);

                    auto textFormat = g.getFactory().createTextFormat(22);
                    numberEdit.render(g, textFormat, bounds);
                }
            );

        }

        auto brush = g.createSolidColorBrush(Colors::White);

        // draw the same object sharp, over the top of the blur.
        g.drawCircle({ 50, 50 }, 40, brush, 5.0f);

        // draw the value as text
        auto textFormat = g.getFactory().createTextFormat(22);
        numberEdit.render(g, textFormat, bounds);

        // draw some perfectly snapped pixels.
        {
            // this will transform logical to physical pixels.
            auto toPixels = makeScale(drawingHost->getRasterizationScale());
            auto dipToPixel = g.getTransform() * toPixels;

            // calc my top-left in pixels, snapped to exact pixel boundary.
            Point topLeftDip{ 0, 0 };
            auto pixelTopLeft = transformPoint(dipToPixel, topLeftDip);
            pixelTopLeft.x = std::round(pixelTopLeft.x);
            pixelTopLeft.y = std::round(pixelTopLeft.y);

            // this will transform physical pixels to logical pixels. Relative to swapchain top left.
            auto pixelToDip = invert(dipToPixel);

            auto brush = g.createSolidColorBrush(Colors::White); // always draw the mask in white. Change the final color via blur.tint

            Rect r;
            for (float y = 0; y < 60; ++y)
            {
                r.top = pixelTopLeft.y + y;
                r.bottom = r.top + 1.f;
                for (float x = 0; x < 60; ++x)
                {
                    r.left = pixelTopLeft.x + x;
                    r.right = r.left + 1.f;

                    if ((int)(x + y) % 2 == 0)
                    {
                        auto pixelRect = transformRect(pixelToDip, r);
                        g.fillRectangle(pixelRect, brush);
                    }
                }
            }
        }

		return ReturnCode::Ok;
	}

    // IInputClient
    gmpi::ReturnCode setHover(bool isMouseOverMe) override
    {
		isHovered = isMouseOverMe;
		drawingHost->invalidateRect({});
        return ReturnCode::Ok;
    }
    gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override
    {
		if (0 == (flags & static_cast<int32_t>(gmpi::api::PointerFlags::FirstButton))) // left button
            return ReturnCode::Unhandled;

        return inputHost->setCapture();
    }
    gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override
    {
        return ReturnCode::Unhandled;
    }
    gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override
    {
//		inputHost->getFocus();

        numberEdit.show(dialogHost, &bounds);

        return inputHost->releaseCapture();
    }
    gmpi::ReturnCode onKeyPress(wchar_t c) override
    {
        return ReturnCode::Handled;
    }

    // SsgNumberEditClient
    void repaintText() override
    {
		blur.invalidate();
        drawingHost->invalidateRect({});
    }
    void setEditValue(std::string s) override
    {
		// value = std::stof(svalue); // throws.
        value = 0.0f;
// not on apple yet        std::from_chars<float>(s.begin(), s.end(), value);
        value = atof(s.c_str());
        
        updateTextFromValue();
    }
    void endEditValue() override {}
};

// Describe the plugin and register it with the framework.
namespace
{
auto r = gmpi::Register<GmpiUiTest>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: GmpiUiTest" name="GMPI-UI Test" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI graphicsApi="GmpiGui"/>
  </Plugin>
</PluginList>
)XML");
}

// TODO create an interface to make these truely functional
// no state, just a function to transform input values to output values.
class ReallyFunctional
{
    struct myInputs
    {
        float* value1;
		float* value2;
    };
    struct myoutput
    {
		float* outputvalue1;
    };

	void process(void* inputs, void* outputs)
	{
		auto& in = *static_cast<myInputs*>(inputs);
		auto& out = *static_cast<myoutput*>(outputs);

		*out.outputvalue1 = *in.value1 + *in.value2;
	}
};

struct PatchMemSet final : public PluginEditorNoGui
{
    In<int32_t> pinId;
    In<float> pinNormalized;
    In<bool> pinMouseDown;

	gmpi::shared_ptr <gmpi::api::IParameterSetter> paramHost;

	// -1 until PatchMemGet supplies the handle. 0 is a real handle (Time/BPM), so writing before then clobbers the tempo.
	PatchMemSet() { pinId.value = -1; }

    ReturnCode initialize() override
    {
        paramHost = editorHost.as<gmpi::api::IParameterSetter>();

        if(paramHost)
        {
			pinMouseDown.onUpdate = [this](PinBase* pin)
				{
					if (pinId.value < 0)
						return;
					paramHost->setParameter(pinId.value, gmpi::Field::Grab, 0, sizeof(bool), (const uint8_t*)&pinMouseDown.value);
				};
			pinNormalized.onUpdate = [this](PinBase* pin)
				{
					if (pinId.value < 0)
						return;
					const float safeValue = std::clamp(pinNormalized.value, 0.0f, 1.0f);
					paramHost->setParameter(pinId.value, gmpi::Field::Normalized, 0, sizeof(float), (const uint8_t*)&safeValue);
				};
        }


		return PluginEditorBase::initialize();
    }

    ReturnCode process() override
    {
        //if(!paramHost)
        //    return;

        //if(pinMouseDown.is)
        //{
        //    // Only push Normalized while grabbed (dragging). Writing it every block would clobber
        //    // other writers (a Number Entry editing the Value field, host automation) the instant
        //    // they change the parameter - then nothing typed would ever stick.
        //    if (pinMouseDown.value)
        //    {
        //        const float safeValue = std::clamp(pinNormalized.value, 0.0f, 1.0f);
        //        paramHost->setParameter(pinId.value, gmpi::Field::Normalized, 0, sizeof(float), (const uint8_t*) &safeValue);
        //    }
        //    paramHost->setParameter(pinId.value, gmpi::Field::Grab, 0, sizeof(bool), (const uint8_t*) &pinMouseDown.value);
        //}

        return ReturnCode::Ok;
    }
};

namespace
{
auto r2 = gmpi::Register<PatchMemSet>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PatchMemSet" name="Value Set" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="ID" datatype="int" default="-1"/>
      <Pin name="Normalized" datatype="float"/>
      <Pin name="MouseDown" datatype="bool"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct PatchMemSetFloat final : public PluginEditorNoGui
{
    In<int32_t> pinId;
    In<float> pinValue;

    gmpi::shared_ptr <gmpi::api::IParameterSetter> paramHost;

	PatchMemSetFloat() { pinId.value = -1; } // see PatchMemSet

    ReturnCode initialize() override
    {
        paramHost = editorHost.as<gmpi::api::IParameterSetter>();
        return PluginEditorBase::initialize();
    }

    ReturnCode process() override
    {
        if (paramHost && pinId.value >= 0)
            paramHost->setParameter(pinId.value, gmpi::Field::Value, 0, sizeof(float), (const uint8_t*) &pinValue.value);

        return ReturnCode::Ok;
    }
};

namespace
{
auto r6 = gmpi::Register<PatchMemSetFloat>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PatchMemSetFloat" name="Value Set- Float" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="ID" datatype="int" default="-1"/>
      <Pin name="Value" datatype="float"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct PatchMemGet final : public PluginEditorNoGui
{
    In<float> pinNormalized_in;
    In<bool> pinMouseDown_in;
    In<float> pinValue_in;

    Out<int32_t> pinId;
    Out<float> pinNormalized;
    Out<bool> pinMouseDown;
    Out<float> pinValue;

	PatchMemGet() { pinId.value = -1; } // so a failed lookup never publishes handle 0

    ReturnCode initialize() override
    {
        if (auto paramHost = editorHost.as<gmpi::api::IParameterSetter>(); paramHost)
        {
            int32_t paramHandle = -1;
            paramHost->getParameterHandle(0, paramHandle);
            pinId = paramHandle;
        }

        return PluginEditorBase::initialize();
    }

    ReturnCode process() override
    {
        pinValue = pinValue_in.value;
        pinMouseDown = pinMouseDown_in.value;
        pinNormalized = pinNormalized_in.value;

        return ReturnCode::Ok;
    }
};

namespace
{
auto r3 = gmpi::Register<PatchMemGet>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PatchMemGet" name="Value" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <Parameters>
      <Parameter id="0" datatype="float" />
    </Parameters>
    <Audio>
      <Pin name="Value-in" datatype="float" private="true" parameterId="0"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </Audio>
    <GUI>
      <Pin name="Normalized-in" datatype="float" parameterId="0" parameterField="Normalized"/>
      <Pin name="MouseDown-in" datatype="bool" parameterId="0" parameterField="Grab"/>
      <Pin name="Value-in" datatype="float" parameterId="0" parameterField="Value"/>
      <Pin name="ID" datatype="int" direction="out"/>
      <Pin name="Normalized" datatype="float" direction="out"/>
      <Pin name="MouseDown" datatype="bool" direction="out"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// A value the DSP drives, for meters. The parameter is neither saved nor changed by presets.
struct PatchMemMeter final : public PluginEditorNoGui
{
    In<float> pinNormalized_in;
    In<float> pinValue_in;

    Out<float> pinNormalized;
    Out<float> pinValue;

    ReturnCode process() override
    {
        pinNormalized = pinNormalized_in.value;
        pinValue = pinValue_in.value;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r44 = gmpi::Register<PatchMemMeter>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PatchMemMeter" name="Meter Value" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <Parameters>
      <Parameter id="0" datatype="float" persistant="false" ignorePatchChange="true"/>
    </Parameters>
    <Audio>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value-out" datatype="float" direction="out" private="true" parameterId="0"/>
    </Audio>
    <GUI>
      <Pin name="Normalized-in" datatype="float" parameterId="0" parameterField="Normalized"/>
      <Pin name="Value-in" datatype="float" parameterId="0" parameterField="Value"/>
      <Pin name="Normalized" datatype="float" direction="out"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}


struct PatchMemUpdateFloatText final : public PluginEditorNoGui
{
    In<std::string> text_orig;
    In<std::string> text_mod;
    In<float> pinValue_in;
    Out<float> pinValue;

    ReturnCode process() override
	{
        if (text_mod.value != text_orig.value)
        {
            // Format using C++20 std::format.
            int decimals = 2; // default decimals if needed

            // Attempt to find decimals from pinValue_in or fallback
            // but no decimals input here, so fallback to 2
            pinValue = static_cast<float>(strtod(text_mod.value.c_str(), nullptr));
        }
        else
        {
            pinValue = pinValue_in.value;
        }

		return ReturnCode::Ok;
    }
};

namespace
{
auto r4 = gmpi::Register<PatchMemUpdateFloatText>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PatchMemUpdateFloatText" name="PatchMemUpdateFloatText" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Original Text" datatype="string"/>
      <Pin name="Modified Text" datatype="string"/>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

#if 0
// just to help with simulating mono-directional system
struct OneWayFloat final : public PluginEditorNoGui
{
    In<float> pinValue_in;
    Out<float> pinValue;

    ReturnCode process() override
    {
        pinValue = pinValue_in.value;

        return ReturnCode::Ok;
    }
};

namespace
{
auto r5 = gmpi::Register<OneWayFloat>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: OneWayFloat" name="OneWayFloat" category="Debug/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct OneWayText final : public PluginEditorNoGui
{
    In<std::string> pinValue_in;
    Out<std::string> pinValue;

    ReturnCode process() override
    {
        pinValue = pinValue_in.value;

        return ReturnCode::Ok;
    }
};

namespace
{
auto r7 = gmpi::Register<OneWayText>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: OneWayText" name="OneWayText" category="Debug/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="string"/>
      <Pin name="Value" datatype="string" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}
#endif

struct Image4Gui : public PluginEditor
{
    In<std::string> pinFilename;
    In<float> pinAnimationPosition;
    In<int32_t> pinFrame;
    In<bool> pinHdMode;

    gmpi_helper::AnimatedBitmap image;

    Image4Gui()
    {
        pinFilename.onUpdate = [this](PinBase*) { onSetFilename(); };
		pinAnimationPosition.onUpdate = [this](PinBase*) { calcDrawAt(); };
		pinFrame.onUpdate = [this](PinBase*) { calcDrawAt(); };
    }

    void onSetFilename()
    {
        // ensure that the filename has an extension that indicates that it is an image (SynthEdit has special rules for locating images).
		se_fs::path uri(pinFilename.value);
		if (!uri.has_extension())
		{
			uri.replace_extension(".png");
		}

        // get drawingFactory
        gmpi::shared_ptr<gmpi::api::IUnknown> ret;
        drawingHost->getDrawingFactory(ret.put());
        auto drawingFactory = ret.as<drawing::api::IFactory>();

        auto synthEdit = drawingHost.as<synthedit::IEmbeddedFileSupport>();
        
        ReturnString fullUri;
        synthEdit->findResourceUri(uri.generic_string().c_str(), &fullUri);
		synthEdit->registerResourceUri(fullUri.c_str());

        // images have a coresponding text file that provides information about how they should be animated.
        se_fs::path textfileUri(fullUri.str());
		textfileUri.replace_extension("txt");
        synthEdit->registerResourceUri(textfileUri.generic_string().c_str());

        if (MP_OK == image.load(drawingFactory.get(), fullUri.c_str(), textfileUri.generic_string().c_str()))
        {
            onLoaded();

            const auto currrentSize = getSize(bounds);
            if (currrentSize.width) // already sized?
            {
                gmpi::drawing::Size avail{10000,10000};
                gmpi::drawing::Size desired{};
                measure(&avail, &desired);

                if(currrentSize != desired)
                    drawingHost->invalidateMeasure();
            }

            calcDrawAt();
        }
    }

    void onLoaded()
    {
        //if (image.metadata())
        //{
        //    int fc = image.metadata()->getFrameCount();
        //    pinFrameCount = fc;
        //}
    }

    void calcDrawAt()
    {
        if (pinFrame.value >= 0)
        {
            if (image.calcFrame(pinFrame.value))
                drawingHost->invalidateRect({});
        }
        else
        {
            if (image.calcDrawAt(pinAnimationPosition.value))
                drawingHost->invalidateRect({});
        }
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        Graphics g(drawingContext);

        if (pinHdMode.value)
        {
            const auto originalTransform = g.getTransform();
            const auto adjustedTransform = makeScale(0.5f) * originalTransform;
            g.setTransform(adjustedTransform);

            image.renderBitmap(g, { 0, 0 });

            g.setTransform(originalTransform);
        }
        else
        {
            image.renderBitmap(g, { 0, 0 });
        }

        return ReturnCode::Ok;
    }

    ReturnCode measure(const gmpi::drawing::Size* availableSize, gmpi::drawing::Size* returnDesiredSize) override
    {
        if (image.metadata())
        {
            *returnDesiredSize = image.metadata()->getPaddedFrameSize();

            if (pinHdMode.value)
            {
                returnDesiredSize->width /= 2;
                returnDesiredSize->height /= 2;
            }
        }
        else
        {
            returnDesiredSize->width = 10;
            returnDesiredSize->height = 10;
        }

        return ReturnCode::Ok;
    }

    ReturnCode hitTest(gmpi::drawing::Point point, int32_t flags) override
    {
        return ReturnCode::Ok; // TODO image.bitmapHitTestLocal(point) ? ReturnCode::Ok : ReturnCode::Fail;
    }
};

// Register the GUI
namespace
{
auto r8 = gmpi::Register<Image4Gui>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Image4" name="Image4" category="Experimental/Cadmium" vendor="Jeff McClintock">
	<GUI graphicsApi="GmpiGui">
		<Pin name="Filename" datatype="string_utf8" default="knob_sm" isFilename="true" metadata="bmp" />
		<Pin name="Animation Position" datatype="float" default="-1" />
		<Pin name="Frame" datatype="int" default="-1" />
		<Pin name="HD" datatype="bool" isMinimised="true"/>
	</GUI>
  </Plugin>
</PluginList>
)XML");
}

// A paint for a fill or a stroke: a solid colour, a gradient... The wire carries the recipe; the device brush is made when a shape is drawn.
struct DECLSPEC_NOVTABLE IBrushSource : gmpi::api::IUnknown
{
    // the brush for painting 'area': the bounds of the fill, of the stroke at its width, or of the text.
    virtual gmpi::ReturnCode createBrush(drawing::api::IDeviceContext* context, const gmpi::drawing::Rect* area, drawing::api::IBrush** returnBrush) = 0;
    virtual bool usesArea() = 0; // false = one brush suits every area (a solid colour)
    // one colour to stand in for it where a brush can't go (a glow's tint, a text editor). Alpha 0 = it paints nothing.
    virtual gmpi::ReturnCode getColor(gmpi::drawing::Color* returnColor) = 0;

    // {757E93E2-BE43-4801-BAE5-64EEAD749240}
    inline static const gmpi::api::Guid guid =
    { 0x757e93e2, 0xbe43, 0x4801, { 0xba, 0xe5, 0x64, 0xee, 0xad, 0x74, 0x92, 0x40 } };
};

static gmpi::ReturnCode giveBrush(const Brush& brush, drawing::api::IBrush** returnBrush)
{
    *returnBrush = brush.get();
    if (!*returnBrush)
        return gmpi::ReturnCode::Fail;

    (*returnBrush)->addRef();
    return gmpi::ReturnCode::Ok;
}

struct SolidBrushObject final : public IBrushSource
{
    gmpi::drawing::Color color{};

    explicit SolidBrushObject(gmpi::drawing::Color c) : color(c) {}

    gmpi::ReturnCode createBrush(drawing::api::IDeviceContext* context, const gmpi::drawing::Rect*, drawing::api::IBrush** returnBrush) override
    {
        Graphics g(context);
        Brush brush;
        brush = g.createSolidColorBrush(color);
        return giveBrush(brush, returnBrush);
    }
    bool usesArea() override { return false; }
    gmpi::ReturnCode getColor(gmpi::drawing::Color* c) override { *c = color; return gmpi::ReturnCode::Ok; }

    GMPI_QUERYINTERFACE_METHOD(IBrushSource);
    GMPI_REFCOUNT
};

// A solid brush, or none for a fully transparent colour.
static gmpi::shared_ptr<IBrushSource> solidBrush(gmpi::drawing::Color color)
{
    gmpi::shared_ptr<IBrushSource> brush;
    if (color.a > 0.0f)
        brush.attach(new SolidBrushObject(color));
    return brush;
}

static gmpi::drawing::Color colorOf(IBrushSource* brush)
{
    gmpi::drawing::Color color{};
    if (brush)
        brush->getColor(&color);
    return color;
}

// What's painted when there is no Style.
static IBrushSource* whiteBrush()
{
    static auto white = solidBrush(Colors::White);
    return white.get();
}

// A bundle of drawing-style properties (fill, stroke, stroke width) passed as a single
// reference-counted object - the CSS idea of a 'class' applied to many elements with one wire.
// It's an interface (not a value struct) so it can grow new properties (dashes, joins, ...)
// via an IStyle2 without breaking existing modules or saved patches.
struct DECLSPEC_NOVTABLE IStyle : gmpi::api::IUnknown
{
    virtual IBrushSource* getFill() = 0;   // null = not filled
    virtual IBrushSource* getStroke() = 0; // null = not stroked
    virtual gmpi::ReturnCode getStrokeWidth(float* returnWidth) = 0;
    virtual int32_t getStrokeCap() = 0; // gmpi::drawing::CapStyle as int (Flat / Square / Round)
    virtual gmpi::ReturnCode getGlowRadius(float* returnRadius) = 0; // DIPs, 0 = no glow
    virtual gmpi::ReturnCode getGlowColor(gmpi::drawing::Color* returnColor) = 0; // alpha 0 = the shape's own colour

    // {A11C2CB4-1F2B-4392-940B-AC67E0484929}
    inline static const gmpi::api::Guid guid =
    { 0xa11c2cb4, 0x1f2b, 0x4392, { 0x94, 0x0b, 0xac, 0x67, 0xe0, 0x48, 0x49, 0x29 } };
};

// What a Style paints a shape with. With no Style: a white 1px stroke, no fill.
struct StylePaint
{
    IBrushSource* fill{};
    IBrushSource* stroke = whiteBrush();
    gmpi::drawing::Color fillColor{};   // each brush as one colour. Alpha 0 = that part isn't painted.
    gmpi::drawing::Color strokeColor{};
    float strokeWidth = 1.0f;
    int32_t cap = 0;

    explicit StylePaint(IStyle* style)
    {
        if (style)
        {
            fill = style->getFill();
            stroke = style->getStroke();
            style->getStrokeWidth(&strokeWidth);
            cap = style->getStrokeCap();
        }

        fillColor = colorOf(fill);
        strokeColor = colorOf(stroke);
    }

    bool fills() const { return fillColor.a > 0.0f; }
    bool strokes() const { return strokeWidth > 0.0f && strokeColor.a > 0.0f; }
};

// What a Style paints text with: its fill. With no Style: white.
static IBrushSource* textPaint(IStyle* style)
{
    return style ? style->getFill() : whiteBrush();
}

// A device brush made from a Style's paint.
struct PaintBrush : IHasBrush
{
    gmpi::shared_ptr<drawing::api::IBrush> native;

    PaintBrush() = default;
    PaintBrush(Graphics& g, IBrushSource* source, const Rect& area) { make(g, source, area); }

    void make(Graphics& g, IBrushSource* source, const Rect& area)
    {
        native = {};
        if (source)
            source->createBrush(AccessPtr::get(g), &area, native.put());
    }

    drawing::api::IBrush* getBrush() const override { return native.get(); }
    explicit operator bool() const { return native != nullptr; }
};

// The brush for a path's fill (strokeWidth 0) or its stroke. One that suits every area is made once and kept.
static void makePathBrush(PaintBrush& brush, Graphics& g, IBrushSource* source, PathGeometry& geometry, float strokeWidth, StrokeStyle strokeStyle)
{
    const bool sized = source->usesArea();
    if (sized || !brush)
        brush.make(g, source, sized ? geometry.getWidenedBounds(strokeWidth, strokeStyle) : Rect{});
}

// A soft glow, drawn behind whatever it was made from.
struct GlowImage
{
    Bitmap bitmap;
    Rect dest;   // DIPs, in the coordinates it was made in
    Rect source; // pixels

    void draw(Graphics& g)
    {
        if (bitmap)
            g.drawBitmap(bitmap, dest, source);
    }
};

// A glow: whatever drawShape paints (in white, over 'area' in DIPs) blurred by radius and tinted.
static GlowImage makeGlowImage(Factory factory, Rect area, float radius, gmpi::drawing::Color tint, float scale, const std::function<void(Graphics&, const IHasBrush&)>& drawShape)
{
    // room for the blur to fade out.
    const Rect padded{ area.left - radius - 1.0f, area.top - radius - 1.0f, area.right + radius + 1.0f, area.bottom + radius + 1.0f };
    const int w = (std::max)(1, static_cast<int>(getWidth(padded) * scale + 0.5f));
    const int h = (std::max)(1, static_cast<int>(getHeight(padded) * scale + 0.5f));

    std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
    {
        auto rt = factory.createCpuRenderTarget(SizeU{ static_cast<uint32_t>(w), static_cast<uint32_t>(h) },
            (int32_t)BitmapRenderTargetFlags::Mask | (int32_t)BitmapRenderTargetFlags::CpuReadable);
        rt.beginDraw();
        rt.setTransform(makeTranslation(-padded.left, -padded.top) * makeScale(scale));
        auto brush = rt.createSolidColorBrush(Colors::White);
        drawShape(rt, brush);
        rt.endDraw();

        auto maskBitmap = rt.getBitmap();
        auto pixels = maskBitmap.lockPixels();
        const auto stride = pixels.getBytesPerRow();
        for (int y = 0; y < h; ++y)
            std::memcpy(&mask[static_cast<size_t>(y) * w], pixels.getAddress() + static_cast<size_t>(y) * stride, w);
    }

    ginSingleChannel(mask.data(), w, h, static_cast<unsigned>(std::clamp(radius * scale + 0.5f, 1.0f, 254.0f)));

    GlowImage glow;
    glow.bitmap = factory.createImage(w, h, (int32_t)BitmapRenderTargetFlags::SRGBPixels | (int32_t)BitmapRenderTargetFlags::CpuReadable);
    {
        auto pixels = glow.bitmap.lockPixels(BitmapLockFlags::Write);
        if (pixels.getBytesPerPixel() != 4)
            return {};

        const auto stride = pixels.getBytesPerRow();
        constexpr float inv255 = 1.0f / 255.0f;
        for (int y = 0; y < h; ++y)
        {
            uint8_t* row = pixels.getAddress() + static_cast<size_t>(y) * stride;
            for (int x = 0; x < w; ++x)
            {
                const float alpha = mask[static_cast<size_t>(y) * w + x] * inv255 * tint.a;

                // pre-multiplied in linear space, then to sRGB, in the bitmap's own channel order.
                const uint32_t pixel = pixels.rgBytesToPixel(
                    drawing::linearPixelToSRGB(tint.r * alpha),
                    drawing::linearPixelToSRGB(tint.g * alpha),
                    drawing::linearPixelToSRGB(tint.b * alpha),
                    static_cast<uint8_t>(255.0f * alpha + 0.5f));
                std::memcpy(row + x * 4, &pixel, sizeof(pixel));
            }
        }
    }

    glow.dest = padded;
    glow.source = Rect{ 0, 0, static_cast<float>(w), static_cast<float>(h) };
    return glow;
}

// The Style's Glow Color, or 'shapeColor' when it has none.
static gmpi::drawing::Color glowTint(IStyle* style, gmpi::drawing::Color shapeColor)
{
    gmpi::drawing::Color glowColor{};
    if (style)
        style->getGlowColor(&glowColor);
    return glowColor.a > 0.0f ? glowColor : shapeColor;
}

// The shape a path's glow is made from: what the Style draws, tinted with the Glow Color, else the stroke's (or the
// fill's when there's no stroke). A Style that draws nothing but has a Glow Color glows from the filled shape: a soft shadow.
struct GlowShape
{
    float radius{};
    gmpi::drawing::Color tint{};
    bool doFill{};
    bool doStroke{};
    float strokeWidth{};
    StrokeStyle strokeStyle;
    Rect extent{}; // of the shape, before the blur spreads it

    GlowShape(Factory factory, PathGeometry& geometry, IStyle* style)
    {
        if (!style || ReturnCode::Ok != style->getGlowRadius(&radius) || radius <= 0.0f)
            return;

        const StylePaint paint(style);
        strokeWidth = paint.strokeWidth;
        const bool strokes = paint.strokes();
        tint = glowTint(style, strokes ? paint.strokeColor : paint.fillColor);
        const bool fills = paint.fills() || (!strokes && tint.a > 0.0f);

        strokeStyle = factory.createStrokeStyle(static_cast<CapStyle>(paint.cap));
        extent = geometry.getWidenedBounds(strokes ? strokeWidth : 0.0f, strokeStyle);
        if (!std::isfinite(extent.left) || !std::isfinite(extent.right) || !std::isfinite(extent.top) || !std::isfinite(extent.bottom))
            return;

        doFill = fills;
        doStroke = strokes;
    }

    explicit operator bool() const { return doFill || doStroke; }

    // where the glow reaches, in the path's coordinates.
    Rect reach() const { return inflateRect(extent, radius + 1.0f); }
};

static GlowImage makeGlow(Factory factory, PathGeometry& geometry, IStyle* style, float scale)
{
    const GlowShape shape(factory, geometry, style);
    if (!shape)
        return {};

    return makeGlowImage(factory, shape.extent, shape.radius, shape.tint, scale,
        [&](Graphics& g, const IHasBrush& brush)
        {
            if (shape.doFill)
                g.fillGeometry(geometry, brush);
            if (shape.doStroke)
                g.drawGeometry(geometry, brush, shape.strokeWidth, shape.strokeStyle);
        });
}

class TextEntry4Gui : public PluginEditor
{
protected:
    In<std::string> pinValueIn;
    ObjectIn<IStyle> pinStyle;
    In<bool> pinShow;
    Out<std::string> pinValueOut;

    sdk::TextEditCallback callback;

public:
    TextEntry4Gui()
    {
        callback.onSuccess = [this](const std::string& text)
            {
                pinValueOut = text;
            };

		pinShow.onUpdate = [this](PinBase*) { if(pinShow.value) show(); };
		pinValueIn.onUpdate = [this](PinBase*) { drawingHost->invalidateRect({}); };
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        // text colour from the Style's fill (default white); transparent background so the
        // editable readout sits over the artwork like the rendered text it replaces.
        gmpi::drawing::Color textColor = colorOf(textPaint(pinStyle.value.get()));

        auto textRect = bounds;
        textRect.left += 2;
        textRect.top += 2;
        textRect.right -= 2;
        textRect.bottom -= 2;

        auto textFormat = g.getFactory().createTextFormat(getHeight(textRect));
        textFormat.setTextAlignment(gmpi::drawing::TextAlignment::Center);
        textFormat.setParagraphAlignment(gmpi::drawing::ParagraphAlignment::Center);

        auto textBrush = g.createSolidColorBrush(textColor);
        g.drawTextU(pinValueIn.value, textFormat, textRect, textBrush);
        return ReturnCode::Ok;
    }
    
    ReturnCode process() override
    {
        pinValueOut = pinValueIn.value;
        drawingHost->invalidateRect({});

        return ReturnCode::Ok;
    }

    void show()
    {
        inputHost->releaseCapture();

		gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        dialogHost->createTextEdit(&bounds, unknown.put());

		auto textEdit = unknown.as<gmpi::api::ITextEdit>();

        if (textEdit)
        {
            textEdit->setText(pinValueIn.value.c_str());
            textEdit->showAsync(&callback);
        }
    }
};

// Register the GUI
namespace
{
auto r8B = gmpi::Register<TextEntry4Gui>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TextEntry4Gui" name="Text Entry" category="Experimental/Cadmium" vendor="Jeff McClintock">
	<GUI graphicsApi="GmpiGui">
		<Pin name="Value" datatype="string_utf8" />
		<Pin name="Style" datatype="object:style" />
		<Pin name="Trigger" datatype="bool" />
		<Pin name="Value" datatype="string_utf8" direction="out" />
	</GUI>
  </Plugin>
</PluginList>
)XML");
}

// An invisible platform text-edit over this module's area, opened by a falling edge on Trigger
// (e.g. MouseTarget's Double Click). Value passes through until an edit is committed.
class TextEdit final : public PluginEditor, public gmpi::api::IDrawingLayer
{
    In<std::string>  pinValueIn;
    In<bool>         pinTrigger;
    Out<std::string> pinValueOut;

    sdk::TextEditCallback callback;
    bool editing = false;
    bool prevTrigger = false;

public:
    TextEdit()
    {
        callback.onSuccess = [this](const std::string& text) { editing = false; pinValueOut = text; };
        callback.onCancel = [this]() { editing = false; };

        pinValueIn.onUpdate = [this](PinBase*) { pinValueOut = pinValueIn.value; };
        // Open on the falling edge (mouse-up): grabbing focus mid-click loses it to the release.
        pinTrigger.onUpdate = [this](PinBase*)
        {
            if (prevTrigger && !pinTrigger.value)
                show();
            prevTrigger = pinTrigger.value;
        };
    }

    void show()
    {
        if (editing || !dialogHost)
            return;

        gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        dialogHost->createTextEdit(&bounds, unknown.put());

        if (auto textEdit = unknown.as<gmpi::api::ITextEdit>(); textEdit)
        {
            editing = true;
            textEdit->setText(pinValueIn.value.c_str());
            textEdit->showAsync(&callback);
        }
    }

    // Layer 4 = editor guide: a dotted outline shows where this invisible box is, in the editor only.
    ReturnCode renderLayer(gmpi::drawing::api::IDeviceContext* drawingContext, int32_t layer) override
    {
        if (layer != 4)
            return ReturnCode::NoSupport;

        Graphics g(drawingContext);

        StrokeStyleProperties strokeStyleProperties{};
        strokeStyleProperties.lineCap = CapStyle::Round; // Flat caps don't draw dots on Windows.
        strokeStyleProperties.dashStyle = DashStyle::Dot;
        auto dottedStroke = g.getFactory().createStrokeStyle(strokeStyleProperties);

        const Rect outline{ bounds.left + 0.5f, bounds.top + 0.5f, bounds.right - 0.5f, bounds.bottom - 0.5f };
        g.drawRectangle(outline, g.createSolidColorBrush(Colors::Orange), 1.0f, dottedStroke);

        return ReturnCode::Ok;
    }

    int32_t addRef() override
    {
        return PluginEditor::addRef();
    }

    int32_t release() override
    {
        return PluginEditor::release();
    }

    ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
    {
        *returnInterface = {};

        if ((*iid) == gmpi::api::IDrawingLayer::guid)
        {
            *returnInterface = static_cast<gmpi::api::IDrawingLayer*>(this);
            PluginEditor::addRef();
            return ReturnCode::Ok;
        }

        return PluginEditor::queryInterface(iid, returnInterface);
    }
};

namespace
{
auto r50 = gmpi::Register<TextEdit>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TextEdit" name="Text Edit" category="Experimental/Cadmium" vendor="Jeff McClintock">
	<GUI graphicsApi="GmpiGui">
		<Pin name="Value" datatype="string_utf8" />
		<Pin name="Trigger" datatype="bool" />
		<Pin name="Value" datatype="string_utf8" direction="out" />
	</GUI>
  </Plugin>
</PluginList>
)XML");
}

// Draws Text centred in this module, sized to its height, in the Style's fill colour (default white),
// with the Style's glow in the same colour.
class TextRender final : public PluginEditor
{
    In<std::string>  pinText;
    ObjectIn<IStyle> pinStyle;

    GlowImage glow;
    bool glowDirty = true;

public:
    TextRender()
    {
        auto invalidate = [this](PinBase*) { glowDirty = true; if (drawingHost) drawingHost->invalidateRect({}); };
        pinText.onUpdate = invalidate;
        pinStyle.onUpdate = invalidate;
    }

    ReturnCode arrange(const gmpi::drawing::Rect* finalRect) override
    {
        glowDirty = true; // the text is sized to the module
        return PluginEditor::arrange(finalRect);
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        gmpi::drawing::Color textColor = colorOf(textPaint(pinStyle.value.get()));

        auto textRect = bounds;
        textRect.left += 2;
        textRect.top += 2;
        textRect.right -= 2;
        textRect.bottom -= 2;

        auto textFormat = g.getFactory().createTextFormat(getHeight(textRect));
        textFormat.setTextAlignment(gmpi::drawing::TextAlignment::Center);
        textFormat.setParagraphAlignment(gmpi::drawing::ParagraphAlignment::Center);

        if (glowDirty)
        {
            glow = {};
            float radius{};
            if (auto* style = pinStyle.value.get(); style && ReturnCode::Ok == style->getGlowRadius(&radius) && radius > 0.0f && textColor.a > 0.0f)
            {
                glow = makeGlowImage(g.getFactory(), textRect, radius, glowTint(style, textColor), drawingHost ? drawingHost->getRasterizationScale() : 1.0f,
                    [&](Graphics& mask, const IHasBrush& brush) { mask.drawTextU(pinText.value, textFormat, textRect, brush); });
            }
            glowDirty = false;
        }
        glow.draw(g); // behind the text

        if (PaintBrush brush(g, textPaint(pinStyle.value.get()), textRect); brush)
            g.drawTextU(pinText.value, textFormat, textRect, brush);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r51 = gmpi::Register<TextRender>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TextRender" name="Text Render" category="Experimental/Cadmium" vendor="Jeff McClintock">
	<GUI graphicsApi="GmpiGui">
		<Pin name="Text" datatype="string_utf8" />
		<Pin name="Style" datatype="object:style" />
	</GUI>
  </Plugin>
</PluginList>
)XML");
}

// A click-to-edit numeric readout. Folds the format + edit + parse into one module (no
// Float2Text / PatchMemUpdateFloatText plumbing): it shows the Value pin formatted to Decimal
// Places, with an optional non-editable Units suffix ("dB" -> "6.00 dB"). On commit it parses the
// text out the Value (out) pin; the value round-trips back through Value (in) - so feed Value (out)
// to a Value-Set and Value (in) from a Value (PatchMemGet).
//
// Editing is IN-PLACE via NumberEdit: the number is drawn with THIS control's own font + Style
// colour (no platform edit-box with a foreign font), and only the number is editable - the Units
// stay on screen, read-only, drawn just to the right so the two centre as one block.
class NumberEntry : public PluginEditor, public NumberEditClient
{
protected:
    In<float>        pinValueIn;
    In<std::string>  pinUnits;
    In<int32_t>      pinDecimalPlaces;
    ObjectIn<IStyle> pinStyle;
	ObjectIn<IStyle> pinEditStyle; // the number while it's being edited (default: Style)
	ObjectIn<IStyle> pinUnitStyle;
    Out<float>       pinValueOut;
    In<bool>         pinTrigger; // falling edge starts keyboard entry (e.g. wired to MouseTarget's Double Click)

    NumberEdit numberEdit;
    bool editing = false;
    bool prevTrigger = false;

    GlowImage numberGlow;
    GlowImage unitGlow;
    bool glowDirty = true;
    std::string glowText;  // what the glows were made from
    std::string glowUnits;
    Rect glowBounds;
    bool glowEditing = false;

public:
    NumberEntry() : numberEdit(*this)
    {
        pinDecimalPlaces.value = 2;

        auto styleChanged = [this](PinBase*) { glowDirty = true; if (drawingHost) drawingHost->invalidateRect({}); };
        pinStyle.onUpdate = styleChanged;
        pinUnitStyle.onUpdate = styleChanged;
        pinEditStyle.onUpdate = styleChanged;
        // Open on the falling edge (mouse-up): grabbing focus mid-click loses it to the release.
        pinTrigger.onUpdate = [this](PinBase*)
        {
            if (prevTrigger && !pinTrigger.value)
                startEditing();
            prevTrigger = pinTrigger.value;
        };
    }

    ReturnCode arrange(const gmpi::drawing::Rect* finalRect) override
    {
        if (getHeight(*finalRect) != getHeight(bounds))
            numberEdit.clearLayout(); // the font is sized to our height

        return PluginEditor::arrange(finalRect);
    }

    void startEditing()
    {
        if (editing)
            return;

        // edit the NUMBER only (Units stay read-only on screen).
        numberEdit.setText(formatNumber(pinValueIn.value));
        editing = true;
        numberEdit.show(dialogHost, &bounds);
    }

    std::string formatNumber(float v) const
    {
        int dp = pinDecimalPlaces.value;
        if (dp < 0)
        {
            // "auto": fewer decimals as the magnitude grows, for a sensible readout (cf. displaydBD2
            // in SE2JUCE_parameterToString.h). -1 is the base: >=10 -> 0 dp, [0.1,10) -> 1 dp,
            // <0.1 -> 2 dp (one more, so small values keep precision). Each further -N adds one digit
            // per tier (so -2 gives 123 -> "123.0", 6.0 -> "6.00", 0.05 -> "0.050").
            const float a = std::fabs(v);
            const int extra = -dp - 1; // -1 -> +0, -2 -> +1, ...
            const int base = (a >= 10.0f) ? 0 : (a > 0.0f && a < 0.1f) ? 2 : 1;
            dp = base + extra;
        }
        char buf[64];
        snprintf(buf, sizeof(buf), "%.*f", dp, v);
        return buf;
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        // while not editing, the readout mirrors the parameter value (the editor owns the text
        // during a session). Cheap no-op when unchanged.
        if (!editing)
            numberEdit.setText(formatNumber(pinValueIn.value));

        // number colour from the Style's fill (default white); transparent background.
        gmpi::drawing::Color textColor = colorOf(textPaint(pinStyle.value.get()));

        // units get their own (optional) Style; default to matching the number.
        gmpi::drawing::Color unitColor = textColor;
        if (auto* us = pinUnitStyle.value.get())
            unitColor = colorOf(us->getFill());

        // while editing, the number takes the Edit Style (if any).
        IStyle* numberStyle = pinStyle.value.get();
        if (editing && pinEditStyle.value)
        {
            numberStyle = pinEditStyle.value.get();
            textColor = colorOf(numberStyle->getFill());
        }

        // top-left text formats - NumberEdit does its own centring (and draws the cursor/selection).
        // The units are drawn ~2/3 the number's height (like the JUCE readout).
        const float numberHeight = getHeight(bounds);
        auto numberFormat = g.getFactory().createTextFormat(numberHeight);
        auto unitFormat   = g.getFactory().createTextFormat(numberHeight * (2.0f / 3.0f));

        // Reserve room for the read-only Units so the number + units centre together as one block.
        const std::string units = pinUnits.value.empty() ? std::string() : (" " + pinUnits.value);
        const float unitW = units.empty() ? 0.0f : unitFormat.getTextExtentU(units).width;

        Rect numberBounds = bounds;
        numberBounds.right -= unitW;

        // where NumberEdit will centre the number.
        const std::string text = numberEdit.unsavedText();
        const auto numSize = numberFormat.getTextExtentU(text);
        const float numLeft = 0.5f * (numberBounds.left + numberBounds.right - numSize.width);
        const float numTop  = 0.5f * (bounds.top + bounds.bottom - numSize.height);

        // Align the (smaller) units' baseline with the number's baseline.
        const float numBaseline = numTop + numberFormat.getFontMetrics().ascent;
        const float unitTop     = numBaseline - unitFormat.getFontMetrics().ascent;
        const Rect unitRect{ numLeft + numSize.width, unitTop, bounds.right, bounds.bottom };

        // glows, behind the text: the units' from their own Style, else the number's.
        if (glowDirty || text != glowText || units != glowUnits || bounds != glowBounds || editing != glowEditing)
        {
            const float scale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
            auto glowOf = [&](IStyle* style, gmpi::drawing::Color color, auto drawText) -> GlowImage
            {
                float radius{};
                if (!style || ReturnCode::Ok != style->getGlowRadius(&radius) || radius <= 0.0f || color.a <= 0.0f)
                    return {};
                return makeGlowImage(g.getFactory(), bounds, radius, glowTint(style, color), scale, drawText);
            };

            numberGlow = glowOf(numberStyle, textColor,
                [&](Graphics& mask, const IHasBrush& brush) { mask.drawTextU(text, numberFormat, Rect{ numLeft, numTop, numberBounds.right, bounds.bottom }, brush); });

            unitGlow = {};
            if (!units.empty())
            {
                auto* unitGlowStyle = pinUnitStyle.value ? pinUnitStyle.value.get() : pinStyle.value.get();
                unitGlow = glowOf(unitGlowStyle, unitColor,
                    [&](Graphics& mask, const IHasBrush& brush) { mask.drawTextU(units, unitFormat, unitRect, brush); });
            }

            glowText = text;
            glowUnits = units;
            glowBounds = bounds;
            glowEditing = editing;
            glowDirty = false;
        }
        numberGlow.draw(g);
        unitGlow.draw(g);

        numberEdit.render(g, numberFormat, numberBounds, textColor); // the editable number, in our style

        if (!units.empty())
        {
            auto brush = g.createSolidColorBrush(unitColor);
            g.drawTextU(units, unitFormat, unitRect, brush);
        }

        return ReturnCode::Ok;
    }

    ReturnCode process() override
    {
        pinValueOut = pinValueIn.value;            // echo; the round-trip keeps the readout fresh

        if (!editing)
            numberEdit.setText(formatNumber(pinValueIn.value));

        if (drawingHost)
            drawingHost->invalidateRect({});

        return ReturnCode::Ok;
    }

    ReturnCode hitTest(gmpi::drawing::Point point, int32_t flags) override
    {
        return editing ? ReturnCode::Ok : ReturnCode::Unhandled;
    }

    gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override
    {
        if(!editing)
            return ReturnCode::Unhandled;

        inputHost->setCapture();

        // a click inside an active edit positions the caret (like a platform text editor).
        numberEdit.moveCursorToX(point.x);
        return ReturnCode::Handled;
    }
    gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override
    {
        if (editing)
            return ReturnCode::Handled; // the press just repositioned the caret; don't restart editing

        inputHost->releaseCapture();
        startEditing();

        return ReturnCode::Unhandled;
    }

    // NumberEditClient - the in-place editor calls back here.
    void repaintText() override
    {
        if (drawingHost)
            drawingHost->invalidateRect({});
    }
    void setEditValue(std::string s) override
    {
        pinValueOut = static_cast<float>(strtod(s.c_str(), nullptr)); // emit; round-trips to Value (in)
    }
    void endEditValue() override
    {
        editing = false;
        if (drawingHost)
            drawingHost->invalidateRect({}); // back to the normal Style
    }
};

namespace
{
auto r8C = gmpi::Register<NumberEntry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: NumberEntry" name="Number Entry" category="Experimental/Cadmium" vendor="Jeff McClintock">
	<GUI graphicsApi="GmpiGui">
		<Pin name="Value" datatype="float" />
		<Pin name="Units" datatype="string_utf8" />
		<Pin name="Decimal Places" datatype="int" default="2" />
		<Pin name="Style" datatype="object:style" />
		<Pin name="Edit Style" datatype="object:style" />
		<Pin name="Units Style" datatype="object:style" />
		<Pin name="Value" datatype="float" direction="out" />
		<Pin name="Trigger" datatype="bool" />
	</GUI>
  </Plugin>
</PluginList>
)XML");
}

// The control a module is part of (the panel sub-view it sits in), for a module that can size itself to it.
struct ControlArea final : public synthedit::IParentSizeClient
{
    gmpi::shared_ptr<synthedit::IDrawsInParent> drawsInParent; // null unless in a panel sub-view
    gmpi::shared_ptr<synthedit::IParentSize> parentSize;
    gmpi::drawing::Size size{};
    bool watching{};
    std::function<void()> onChange;

    void setHost(gmpi::api::IUnknown* host)
    {
        drawsInParent = nullptr;
        parentSize = nullptr;
        watching = false;
        size = {};

        if (host)
        {
            host->queryInterface(&synthedit::IDrawsInParent::guid, drawsInParent.put_void());
            host->queryInterface(&synthedit::IParentSize::guid, parentSize.put_void());
        }
    }

    // Start following the control's size. Asking makes the sub-view resizable, so only once it's wanted.
    void watch()
    {
        if (watching || !drawsInParent || !parentSize)
            return;

        watching = true;
        parentSize->relayParentSize(this);
    }

    explicit operator bool() const { return watching && size.width > 0.0f && size.height > 0.0f; }

    // the whole control, in the module's own coordinates.
    gmpi::drawing::Rect rect()
    {
        float x{}, y{};
        drawsInParent->getPositionInParent(&x, &y);
        return { -x, -y, size.width - x, size.height - y };
    }

    gmpi::ReturnCode onParentSize(float width, float height) override
    {
        size = { width, height };
        if (onChange)
            onChange();
        return gmpi::ReturnCode::Ok;
    }

    GMPI_QUERYINTERFACE_METHOD(synthedit::IParentSizeClient);
    GMPI_REFCOUNT_NO_DELETE
};

class MouseTarget : public PluginEditor, public gmpi::api::IDrawingLayer
{
protected:
    Out<bool>  pinHover;             // 0
    Out<bool>  pinLClick;            // 1  left button
    Out<bool>  pinCClick;            // 2  centre (middle) button
    Out<bool>  pinRClick;            // 3  right button
    Out<bool>  pinDoubleClick;       // 4  true on the 2nd mouse-down, false on the 2nd mouse-up
    Out<float> pinX;                 // 5
    Out<float> pinY;                 // 6
    Out<float> pinDx;                // 7  movement delta since the last move (returns to zero next pass)
    Out<float> pinDy;                // 8
    Out<float> pinWheel;             // 9  wheel movement in notches (returns to zero next pass, like dX)
    In<std::string> pinHint;         // 10 tooltip
    In<bool> pinAutoSize;            // 11 the target is the whole control (panel sub-view only), not our panel rectangle.

    ControlArea control;
    float pendingWheel = 0.0f;        // notches since the last process()

    // Movement deltas. We emit them from process() (not onPointerMove) so they behave exactly like
    // the Delta module: the delta is emitted in one process() pass and zeroed in the NEXT. Emitting
    // in the move handler and zeroing in process() would race - the pump's zeroing pass wipes the
    // delta before the downstream module's process() reads it.
    gmpi::drawing::Point curPoint{};  // latest position from onPointerMove
    gmpi::drawing::Point prevPoint{}; // position at the previous delta emission
    bool primed = false;              // seed prevPoint on the first move (no giant initial delta)

    static constexpr int32_t kFirst  = static_cast<int32_t>(gmpi::api::PointerFlags::FirstButton);
    static constexpr int32_t kSecond = static_cast<int32_t>(gmpi::api::PointerFlags::SecondButton);
    static constexpr int32_t kThird  = static_cast<int32_t>(gmpi::api::PointerFlags::ThirdButton);
    static constexpr int32_t kDouble = static_cast<int32_t>(gmpi::api::PointerFlags::Double);

    // with Auto Size, in a panel sub-view, the whole control stands in for our bounds.
    gmpi::drawing::Rect targetBounds()
    {
        return (pinAutoSize.value && control) ? control.rect() : bounds;
    }

public:
    MouseTarget()
    {
        pinAutoSize.onUpdate = [this](PinBase*) { if (pinAutoSize.value) control.watch(); };
    }

    ReturnCode setHost(gmpi::api::IUnknown* phost) override
    {
        control.setHost(phost);
        return PluginEditor::setHost(phost);
    }

    ReturnCode getClipArea(drawing::Rect* returnRect) override
    {
        *returnRect = targetBounds();
        return ReturnCode::Ok;
    }

    ReturnCode hitTest(gmpi::drawing::Point point, int32_t /*flags*/) override
    {
        return pointInRect(point, targetBounds()) ? ReturnCode::Ok : ReturnCode::Unhandled;
    }

    gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override
    {
        inputHost->setCapture();
        curPoint = prevPoint = point; // deltas are measured from the press
        primed = true;

        // The flag identifies WHICH button; down vs up is the action (this handler = pressed).
        if (flags & kFirst)  pinLClick = true;
        if (flags & kSecond) pinRClick = true;
        if (flags & kThird)  pinCClick = true;

        // The OS sets Double on the second down; held until the 2nd up (consumers act on that falling edge).
        pinDoubleClick = (flags & kDouble) != 0;

        return gmpi::ReturnCode::Ok;
    }

    gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t flags) override
    {
        pinX = point.x;
        pinY = point.y;

        if (!primed) { prevPoint = point; primed = true; }
        curPoint = point;
        editorHost2->setDirty(); // process() emits the delta

        return gmpi::ReturnCode::Ok;
    }

    gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t flags) override
    {
        inputHost->releaseCapture();

        if (flags & (kFirst | kSecond | kThird)) // host says which button released (e.g. Win32)
        {
            if (flags & kFirst)  pinLClick = false;
            if (flags & kSecond) pinRClick = false;
            if (flags & kThird)  pinCClick = false;
        }
        else // host didn't specify (e.g. the headless harness) - release all
        {
            pinLClick = false;
            pinRClick = false;
            pinCClick = false;
        }

        pinDoubleClick = false;

        return gmpi::ReturnCode::Ok;
    }

    gmpi::ReturnCode process() override
    {
        // Emit the movement delta, then advance prevPoint so the NEXT pass emits zero (cf. Delta). The
        // delta must return to zero or a downstream integrator (value += dX) would run away.
        pinDx = curPoint.x - prevPoint.x;
        pinDy = curPoint.y - prevPoint.y;
        prevPoint = curPoint;
        pinWheel = pendingWheel;
        pendingWheel = 0.0f;
        if (pinDx.value != 0.0f || pinDy.value != 0.0f || pinWheel.value != 0.0f)
            editorHost2->setDirty(); // schedule one more pass to emit the zero
        return gmpi::ReturnCode::Ok;
    }

    gmpi::ReturnCode onMouseWheel(gmpi::drawing::Point point, int32_t flags, int32_t delta) override
    {
		_RPTN(0, "MouseTarget::onMouseWheel %d\n", delta);
        pendingWheel = delta / 120.0f; // 120 per notch
        editorHost2->setDirty(); // process() emits it
        return gmpi::ReturnCode::Ok;
    }

    gmpi::ReturnCode setHover(bool isMouseOverMe) override
    {
        pinHover = isMouseOverMe;

        return gmpi::ReturnCode::Unhandled;
    }

    gmpi::ReturnCode getToolTip(gmpi::drawing::Point, gmpi::api::IString* returnString) override
    {
        const auto& hint = pinHint.value;
        if (hint.empty())
            return gmpi::ReturnCode::Unhandled;

        returnString->setData(hint.data(), static_cast<int32_t>(hint.size()));
        return gmpi::ReturnCode::Ok;
    }

    // Layer 4 = editor guide: a dotted outline shows where this invisible target is, in the editor only.
    ReturnCode renderLayer(gmpi::drawing::api::IDeviceContext* drawingContext, int32_t layer) override
    {
        if (layer != 4)
            return ReturnCode::NoSupport;

        Graphics g(drawingContext);

        StrokeStyleProperties strokeStyleProperties{};
        strokeStyleProperties.lineCap = CapStyle::Round; // Flat caps don't draw dots on Windows.
        strokeStyleProperties.dashStyle = DashStyle::Dot;
        auto dottedStroke = g.getFactory().createStrokeStyle(strokeStyleProperties);

        const auto target = targetBounds();
        const Rect outline{ target.left + 0.5f, target.top + 0.5f, target.right - 0.5f, target.bottom - 0.5f };
        g.drawRectangle(outline, g.createSolidColorBrush(Colors::Orange), 1.0f, dottedStroke);

        return ReturnCode::Ok;
    }

    int32_t addRef() override
    {
        return PluginEditor::addRef();
    }

    int32_t release() override
    {
        return PluginEditor::release();
    }

    ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
    {
        *returnInterface = {};

        if ((*iid) == gmpi::api::IDrawingLayer::guid)
        {
            *returnInterface = static_cast<gmpi::api::IDrawingLayer*>(this);
            PluginEditor::addRef();
            return ReturnCode::Ok;
        }

        return PluginEditor::queryInterface(iid, returnInterface);
    }
};

// Register the GUI
//SE_DECLARE_INIT_STATIC_FILE(Image4_Gui);
namespace
{
auto r9 = gmpi::Register<MouseTarget>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: MouseTarget" name="MouseTarget" category="Experimental/Cadmium" vendor="Jeff McClintock">
	<GUI graphicsApi="GmpiGui">
        <Pin name="Hover" datatype="bool" direction="out"/>
        <Pin name="Left Click" datatype="bool" direction="out"/>
        <Pin name="Center Click" datatype="bool" direction="out"/>
        <Pin name="Right Click" datatype="bool" direction="out"/>
        <Pin name="Double Click" datatype="bool" direction="out"/>
        <Pin name="X" datatype="float" direction="out"/>
        <Pin name="Y" datatype="float" direction="out"/>
        <Pin name="dX" datatype="float" direction="out"/>
        <Pin name="dY" datatype="float" direction="out"/>
        <Pin name="Wheel" datatype="float" direction="out"/>
        <Pin name="Hint" datatype="string_utf8"/>
        <Pin name="Auto Size" datatype="bool" isMinimised="true"/>
	</GUI>
  </Plugin>
</PluginList>
)XML");
}

class Delta final : public PluginEditorNoGui
{
    In<float> pinValue_in;
    Out<float> pinValue;

    float prev{};

public:
    ReturnCode process() override
    {
    //    _RPTN(0, "Delta: %f -> %f delta=%f\n", prev, pinValue_in.value, pinValue_in.value - prev);

        pinValue = pinValue_in.value - prev;
		prev = pinValue_in.value;

        if(pinValue.value)
            editorHost2->setDirty(); // return to zero next frame.

        return ReturnCode::Ok;
    }
};

namespace
{
auto r10 = gmpi::Register<Delta>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Delta" name="Delta" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

class Add final : public PluginEditorNoGui
{
    In<float> pinValue_inA;
    In<float> pinValue_inB;
    Out<float> pinValue;

public:
    ReturnCode process() override
    {
        pinValue = pinValue_inA.value + pinValue_inB.value;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r11 = gmpi::Register<Add>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Add" name="Add" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct Multiply final : public PluginEditorNoGui
{
    In<float> pinValue_inA;
    In<float> pinValue_inB;
    Out<float> pinValue;

    ReturnCode process() override
    {
        pinValue = pinValue_inA.value * pinValue_inB.value;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r12 = gmpi::Register<Multiply>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Multiply" name="Multiply" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// The smaller of two values.
struct Min final : public PluginEditorNoGui
{
    In<float> pinValue_inA;
    In<float> pinValue_inB;
    Out<float> pinValue;

    ReturnCode process() override
    {
        pinValue = (std::min)(pinValue_inA.value, pinValue_inB.value);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r69 = gmpi::Register<Min>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Min" name="Min" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct Bool2Float final : public PluginEditorNoGui
{
    In<bool> pinValue_in;
    Out<float> pinValue;

    ReturnCode process() override
    {
        pinValue = pinValue_in.value ? 1.0f : 0.0f;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r13 = gmpi::Register<Bool2Float>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Bool2Float" name="Bool2Float" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="bool"/>
      <Pin name="Value" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct Float2Text final : public PluginEditorNoGui
{
    In<float> pinValue_in;
    In<int> pinDecimals;
    Out<std::string> pinOutput;

    ReturnCode process() override
    {
        int decimals = pinDecimals.value;

        if (decimals < 0) // -1 : automatic decimal places.
        {
            float absolute = fabsf(pinValue_in.value);
            decimals = 2;

            if (absolute < 0.1f)
            {
                if (absolute == 0.0f)
                    decimals = 1;
                else
                    decimals = 4;
            }
            else
                if (absolute > 10.f)
                    decimals = 1;
                else
                    if (absolute > 100.f)
                        decimals = 0;
        }

        // snprintf, not std::format: floating-point std::format needs macOS 13.3 and
        // plugins deploy to 10.15.
        char buf[64];
        snprintf(buf, sizeof(buf), "%.*f", decimals, static_cast<double>(pinValue_in.value));
        std::string output = buf;

        // Replace -0.0 with 0.0 (same for -0.00 and -0.000 etc).
        // deliberate 'feature' of printf/format is to round small negative numbers to -0.0
        if (!output.empty() && output[0] == '-' && (float)pinValue_in.value > -1.0f)
        {
            int i = static_cast<int>(output.size()) - 1;
            while (i > 0)
            {
                if (output[static_cast<size_t>(i)] != '0' && output[static_cast<size_t>(i)] != '.')
                {
                    break;
                }
                --i;
            }
            if (i == 0) // nothing but zeros (or dot). remove leading minus sign.
            {
                output.erase(output.begin());
            }
        }

        pinOutput = output;

        return ReturnCode::Ok;
    }
};

namespace
{
auto r14 = gmpi::Register<Float2Text>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Float2Text" name="Float2Text" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="float"/>
      <Pin name="Decimal Places" datatype="int" default="-1"/>
      <Pin name="Value" datatype="string_utf8" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct GraphicsProcessor : public PluginEditorNoGui
{
    gmpi::shared_ptr<gmpi::api::IDrawingHost> drawingHost;
    Factory drawingFactory;

    ReturnCode setHost(gmpi::api::IUnknown* phost) override
    {
        gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        unknown = phost; // asign assuming ownership is already managed from caller.

        drawingHost = unknown.as<gmpi::api::IDrawingHost>();

        gmpi::shared_ptr<gmpi::api::IUnknown> unknown2;
        drawingHost->getDrawingFactory(unknown2.put());
        unknown2->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(drawingFactory));

        return PluginEditorNoGui::setHost(phost);
    }
};

// a test interface and object to test passing ref-counted objects arround.
struct DECLSPEC_NOVTABLE ITest : gmpi::api::IUnknown
{
    virtual int32_t get() = 0;
    virtual void set(int32_t) = 0;

    // {BAC97FE8-3551-4A93-B362-AC3DBE296017}
    inline static const gmpi::api::Guid guid =
    { 0xbac97fe8, 0x3551, 0x4a93, { 0xb3, 0x62, 0xac, 0x3d, 0xbe, 0x29, 0x60, 0x17 } };
};

// an inplementation of the test interface.
struct TestObject : public ITest
{
    int32_t value{};

    int32_t get() override { return value; }
    void set(int32_t pvalue) override {value = pvalue;}

	TestObject()
	{
		_RPT0(0, "TestObject constructor\n");
	}
    ~TestObject()
	{
		_RPT0(0, "TestObject destructor\n");
	}

    GMPI_REFCOUNT
    GMPI_QUERYINTERFACE_METHOD(ITest)
};

// a test module that takes an input object, and returns a pointer to it's output object with the input incremented by 1.
struct ObjectTester final : public GraphicsProcessor
{
    ObjectIn<ITest> pinInput;
    ObjectOut<ITest> pinOutput;

    ReturnCode process() override
    {
        const bool firstTime = !pinOutput;
        if(firstTime)
            pinOutput.value.attach(new TestObject());

		const auto before = pinOutput.value->get();

        if(pinInput)
        {
            pinOutput.value->set(pinInput.value->get() + 1);

            _RPTN(0, "ObjectTester: %d -> %d\n", pinInput.value->get(), pinOutput.value->get());
        }
        else
        {
            _RPT0(0, "ObjectTester: no input\n");
			pinOutput.value->set(0);
        }

        if(firstTime || before != pinOutput.value->get())
        {
            pinOutput.send();
        }

        return ReturnCode::Ok;
    }
};

// register the test module
namespace
{
auto r17a = gmpi::Register<ObjectTester>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: ObjectTester" name="ObjectTester" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="In" datatype="object:test"/>
      <Pin name="Out" datatype="object:test" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}
struct CircleGeometry final : public GraphicsProcessor
{
    In<float> pinRadius;
    ObjectOut<drawing::api::IPathGeometry> pinOutput;

    gmpi::drawing::PathGeometry geometry;
    float builtRadius = -1.0f; // forces a build on the first process()

    ReturnCode process() override
    {
        // Build the circle at its ACTUAL radius (centred on the origin), so the size lives in the
        // geometry itself rather than in a render-time scale - which keeps stroke width in real
        // pixels. Rebuild only when the radius changes.
        if (!geometry || pinRadius.value != builtRadius)
        {
            geometry = drawingFactory.createPathGeometry();

            auto sink = geometry.open();

            const Point center{ 0.0f, 0.0f };
            const float radius = pinRadius.value;

            constexpr float pi = static_cast<float>(M_PI);
            sink.beginFigure({ center.x, center.y - radius }, drawing::FigureBegin::Filled);
			ArcSegment arc1{ { center.x, center.y + radius}, { radius, radius }, pi, SweepDirection::Clockwise, ArcSize::Small };
            ArcSegment arc2{ { center.x, center.y - radius}, { radius, radius }, pi, SweepDirection::Clockwise, ArcSize::Small };
            sink.addArc(arc1);
            sink.addArc(arc2);

            sink.endFigure(FigureEnd::Closed);
            sink.close();

            builtRadius = pinRadius.value;
            pinOutput = AccessPtr::get(geometry);
        }

        return ReturnCode::Ok;
    }
};

namespace
{
auto r17 = gmpi::Register<CircleGeometry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: CircleGeometry" name="CircleGeometry" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Radius" datatype="float" default="10"/>
      <Pin name="Path" datatype="object:path" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// A pure open-arc primitive (centred on the origin): an arc of the given Radius from Start,
// sweeping Sweep turns. Built at its real radius so stroke width stays in pixels. To make a
// value-arc, drive Sweep from a normalized value scaled by a Multiply - the mapping lives
// OUTSIDE this module. Angles are in TURNS; +ve sweep is clockwise (screen coords, y down).
struct ArcGeometry final : public GraphicsProcessor
{
    In<float> pinRadius;
    In<float> pinStartTurns;
    In<float> pinSweepTurns;
    ObjectOut<drawing::api::IPathGeometry> pinPath;

    gmpi::drawing::PathGeometry geometry;
    float bR = -1e9f, bS = -1e9f, bW = -1e9f;

    ReturnCode process() override
    {
        if (geometry && pinRadius.value == bR && pinStartTurns.value == bS && pinSweepTurns.value == bW)
            return ReturnCode::Ok; // nothing relevant changed

        bR = pinRadius.value; bS = pinStartTurns.value; bW = pinSweepTurns.value;

        geometry = drawingFactory.createPathGeometry();
        auto sink = geometry.open();

        const float tau = 2.0f * static_cast<float>(M_PI);
        const float R = pinRadius.value;
        // clamp away from a full turn to avoid a degenerate start==end arc (ambiguous between
        // zero and a full circle).
        const float sweep = std::clamp(pinSweepTurns.value, -0.999f, 0.999f);
        if (std::fabs(sweep) > 1e-4f)
        {
            const float a0 = pinStartTurns.value * tau;
            const float a1 = (pinStartTurns.value + sweep) * tau;
            sink.beginFigure({ R * cosf(a0), R * sinf(a0) }, drawing::FigureBegin::Hollow);
            ArcSegment arc{ { R * cosf(a1), R * sinf(a1) }, { R, R }, 0.0f,
                sweep >= 0 ? SweepDirection::Clockwise : SweepDirection::CounterClockwise,
                std::fabs(sweep) > 0.5f ? ArcSize::Large : ArcSize::Small };
            sink.addArc(arc);
            sink.endFigure(FigureEnd::Open);
        }

        sink.close();
        pinPath = AccessPtr::get(geometry);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r41 = gmpi::Register<ArcGeometry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: ArcGeometry" name="Arc Geometry" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Radius" datatype="float" default="10"/>
      <Pin name="Start (turns)" datatype="float" default="0.3"/>
      <Pin name="Sweep (turns)" datatype="float" default="0.75"/>
      <Pin name="Path" datatype="object:path" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct PointFromXY final : public PluginEditorNoGui
{
    In<float> pinX;
    In<float> pinY;
    Out<Point> pinPoint;

    ReturnCode process() override
    {
        pinPoint = Point{ pinX.value, pinY.value };
        return ReturnCode::Ok;
    }
};

namespace
{
auto r42 = gmpi::Register<PointFromXY>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Point" name="Point" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="X" datatype="float"/>
      <Pin name="Y" datatype="float"/>
      <Pin name="Point" datatype="struct:point" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct RectFromXYWH final : public PluginEditorNoGui
{
    In<float> pinTop;
    In<float> pinLeft;
    In<float> pinWidth;
    In<float> pinHeight;
    Out<Rect> pinRect;

    ReturnCode process() override
    {
        pinRect = Rect{ pinLeft.value, pinTop.value, pinLeft.value + pinWidth.value, pinTop.value + pinHeight.value };
        return ReturnCode::Ok;
    }
};

namespace
{
auto r55 = gmpi::Register<RectFromXYWH>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Rect" name="Rect" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Top" datatype="float"/>
      <Pin name="Left" datatype="float"/>
      <Pin name="Width" datatype="float"/>
      <Pin name="Height" datatype="float"/>
      <Pin name="Rect" datatype="struct:rect" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// An open path through its points, in pin order. One auto-duplicated input per point.
struct Multiline final : public GraphicsProcessor
{
    ObjectOut<drawing::api::IPathGeometry> pinPath;
    std::vector<std::unique_ptr<In<Point>>> pinPoints;

    gmpi::drawing::PathGeometry geometry;

    ReturnCode initialize() override
    {
        synthedit::PinInformation info(editorHost.get());
        const auto pointCount = static_cast<int>(info.pins.size()) - 1;

        // a normally pin registers with the editor under construction, do so manually instead.
        constructingInstance = this;
        for (int i = 0; i < pointCount; ++i)
            pinPoints.push_back(std::make_unique<In<Point>>());
        constructingInstance = nullptr;

        return GraphicsProcessor::initialize();
    }

    ReturnCode process() override
    {
        geometry = drawingFactory.createPathGeometry();
        auto sink = geometry.open();

        if (pinPoints.size() > 1)
        {
            sink.beginFigure(pinPoints.front()->value, FigureBegin::Hollow);
            for (size_t i = 1; i < pinPoints.size(); ++i)
                sink.addLine(pinPoints[i]->value);
            sink.endFigure(FigureEnd::Open);
        }

        sink.close();
        pinPath = AccessPtr::get(geometry);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r43 = gmpi::Register<Multiline>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Multiline" name="Multiline" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Path" datatype="object:path" direction="out"/>
      <Pin name="Point" datatype="struct:point" autoDuplicate="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// A row of tick marks as one path: Count ticks spread evenly across Width (centred on the origin), each running
// down from Offset; every Major Every'th tick, counting from the first, is Major Length long instead.
struct TicksGeometry final : public GraphicsProcessor
{
    In<int32_t> pinCount;
    In<float>   pinWidth;
    In<float>   pinOffset;
    In<float>   pinLength;
    In<int32_t> pinMajorEvery;
    In<float>   pinMajorLength;
    ObjectOut<drawing::api::IPathGeometry> pinPath;

    gmpi::drawing::PathGeometry geometry;

    ReturnCode process() override
    {
        geometry = drawingFactory.createPathGeometry();
        auto sink = geometry.open();

        const int count = (std::max)(0, pinCount.value);
        const float step = count > 1 ? pinWidth.value / (count - 1) : 0.0f;
        const float left = count > 1 ? -0.5f * pinWidth.value : 0.0f;
        for (int i = 0; i < count; ++i)
        {
            const bool major = pinMajorEvery.value > 0 && i % pinMajorEvery.value == 0;
            const float x = left + step * i;
            sink.beginFigure({ x, pinOffset.value }, FigureBegin::Hollow);
            sink.addLine({ x, pinOffset.value + (major ? pinMajorLength.value : pinLength.value) });
            sink.endFigure(FigureEnd::Open);
        }

        sink.close();
        pinPath = AccessPtr::get(geometry);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r60 = gmpi::Register<TicksGeometry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TicksGeometry" name="Ticks Geometry" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Count" datatype="int" default="11"/>
      <Pin name="Width" datatype="float" default="100"/>
      <Pin name="Offset" datatype="float"/>
      <Pin name="Length" datatype="float" default="4"/>
      <Pin name="Major Every" datatype="int" default="5"/>
      <Pin name="Major Length" datatype="float" default="8"/>
      <Pin name="Path" datatype="object:path" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Bools to an integer, one bit each: the first input is bit 0. Inputs past bit 31 are ignored.
struct BitsToInt final : public PluginEditorNoGui
{
    Out<int32_t> pinValue;
    std::vector<std::unique_ptr<In<bool>>> pinBits;

    ReturnCode initialize() override
    {
        synthedit::PinInformation info(editorHost.get());
        const auto bitCount = static_cast<int>(info.pins.size()) - 1;

        // a pin registers with the editor under construction, which is no longer this one.
        constructingInstance = this;
        for (int i = 0; i < bitCount; ++i)
            pinBits.push_back(std::make_unique<In<bool>>());
        constructingInstance = nullptr;

        return PluginEditorNoGui::initialize();
    }

    ReturnCode process() override
    {
        uint32_t value{};
        for (size_t i = 0; i < (std::min)(pinBits.size(), size_t{ 32 }); ++i)
        {
            if (pinBits[i]->value)
                value |= 1u << i;
        }

        pinValue = static_cast<int32_t>(value);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r48 = gmpi::Register<BitsToInt>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: BitsToInt" name="Bits To Int" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Value" datatype="int" direction="out"/>
      <Pin name="Bit" datatype="bool" autoDuplicate="true" autoRename="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Passes on the Style that Choice selects (0 = the first). Choice is clamped to the inputs there are.
struct StyleSwitch final : public PluginEditorNoGui
{
    In<int32_t> pinChoice;
    ObjectOut<IStyle> pinStyle;
    std::vector<std::unique_ptr<ObjectIn<IStyle>>> pinStyles;

    ReturnCode initialize() override
    {
        synthedit::PinInformation info(editorHost.get());
        const auto styleCount = static_cast<int>(info.pins.size()) - 2;

        // a pin registers with the editor under construction, which is no longer this one.
        constructingInstance = this;
        for (int i = 0; i < styleCount; ++i)
            pinStyles.push_back(std::make_unique<ObjectIn<IStyle>>());
        constructingInstance = nullptr;

        return PluginEditorNoGui::initialize();
    }

    ReturnCode process() override
    {
        // re-send even when unchanged: a Style object can change in place.
        if (pinStyles.empty())
        {
            pinStyle = nullptr;
            return ReturnCode::Ok;
        }

        const auto choice = std::clamp(pinChoice.value, 0, static_cast<int32_t>(pinStyles.size()) - 1);
        pinStyle = pinStyles[choice]->value.get();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r49 = gmpi::Register<StyleSwitch>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: StyleSwitch" name="Style Switch" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Choice" datatype="int"/>
      <Pin name="Style" datatype="object:style" direction="out"/>
      <Pin name="Style" datatype="object:style" autoDuplicate="true" autoRename="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Shares a Style by name. Every Use Style of that Name in this container, or in any container nested within it, is
// wired to the (private) Style output behind the scenes (ViewBase::ConnectModules).
// Names are private: they are read once when the view is built, so they're set in the editor, never wired.
struct PublishStyle final : public PluginEditorNoGui
{
    In<std::string>   pinName;
    ObjectIn<IStyle>  pinStyleIn;
    ObjectOut<IStyle> pinStyle;

    ReturnCode process() override
    {
        // re-send even when unchanged: a Style object can change in place.
        pinStyle = pinStyleIn.value.get();
        return ReturnCode::Ok;
    }
};

// The Style published under Name by the nearest Publish Style in this container or one enclosing it, within the same
// view. Its Published input is wired behind the scenes; with no match the output stays empty.
struct UseStyle final : public PluginEditorNoGui
{
    In<std::string>   pinName;
    ObjectOut<IStyle> pinStyle;
    ObjectIn<IStyle>  pinPublished;

    ReturnCode process() override
    {
        pinStyle = pinPublished.value.get();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r61 = gmpi::Register<PublishStyle>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PublishStyle" name="Publish Style" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Name" datatype="string_utf8" private="true"/>
      <Pin name="Style" datatype="object:style"/>
      <Pin name="Style" datatype="object:style" direction="out" private="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");

auto r62 = gmpi::Register<UseStyle>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: UseStyle" name="Use Style" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Name" datatype="string_utf8" private="true"/>
      <Pin name="Style" datatype="object:style" direction="out"/>
      <Pin name="Published" datatype="object:style" private="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct SvgGeometry final : public GraphicsProcessor
{
    In<std::string> pinFilename;
    ObjectOut<drawing::api::IPathGeometry> pinOutput;

    gmpi::drawing::PathGeometry geometry;
    std::string builtFilename;

    ReturnCode process() override
    {
        // Rebuild whenever the filename changes, like CircleGeometry with its radius;
        // building only once ignored any later change to the filename.
        if (!geometry || pinFilename.value != builtFilename)
        {
            builtFilename = pinFilename.value;
            geometry = drawingFactory.createPathGeometry();

            auto sink = geometry.open();

            // Resolve through the host like Image4 does, so a bare name finds the
            // skin folders (and a plugin's own bundle), not just the working directory.
            std::string fullUri = pinFilename.value;
            if (auto synthEdit = drawingHost.as<synthedit::IEmbeddedFileSupport>(); synthEdit && !pinFilename.value.empty())
            {
                ReturnString resolved;
                if (synthEdit->findResourceUri(pinFilename.value.c_str(), &resolved) == ReturnCode::Ok)
                {
                    fullUri = resolved.str();
                    synthEdit->registerResourceUri(fullUri.c_str());
                }
            }
            SvgParser::parseToGeometry(fullUri, AccessPtr::get(sink));

            //// make a circle from two half-circle arcs
            //const Point center{ 20.0f, 20.0f };
            //const float radius{ 10.f };

            //constexpr float pi = static_cast<float>(M_PI);
            //sink.beginFigure({ center.x, center.y - radius }, drawing::FigureBegin::Filled);
            //ArcSegment arc1{ { center.x, center.y + radius}, { radius, radius }, pi, SweepDirection::Clockwise, ArcSize::Small };
            //ArcSegment arc2{ { center.x, center.y - radius}, { radius, radius }, pi, SweepDirection::Clockwise, ArcSize::Small };
            //sink.addArc(arc1);
            //sink.addArc(arc2);

            //sink.endFigure(FigureEnd::Closed);
            sink.close();

            pinOutput = AccessPtr::get(geometry);
        }

        return ReturnCode::Ok;
    }
};

namespace
{
auto r17b = gmpi::Register<SvgGeometry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: SvgGeometry" name="Svg Geometry" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
	  <Pin name="SVG File" datatype="string_utf8" isFilename="true" metadata="svg"/>
      <Pin name="Path" datatype="object:path" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Svg Geometry split in two: File To String reads a file, Svg String Geometry parses the text.
struct SvgStringGeometry final : public GraphicsProcessor
{
    In<std::string> pinSvg;
    ObjectOut<drawing::api::IPathGeometry> pinOutput;

    gmpi::drawing::PathGeometry geometry;
    std::string builtSvg;

    ReturnCode process() override
    {
        if (!geometry || pinSvg.value != builtSvg)
        {
            builtSvg = pinSvg.value;
            geometry = drawingFactory.createPathGeometry();

            auto sink = geometry.open();

            tinyxml2::XMLDocument doc;
            if (doc.Parse(builtSvg.data(), builtSvg.size()) == tinyxml2::XML_SUCCESS)
                SvgParser::parseToGeometry(doc.FirstChildElement("svg"), AccessPtr::get(sink));

            sink.close();

            pinOutput = AccessPtr::get(geometry);
        }

        return ReturnCode::Ok;
    }
};

// Outputs the contents of a file as a string. The name is resolved through the host like Svg Geometry does.
struct FileToString final : public GraphicsProcessor
{
    In<std::string> pinFilename;
    Out<std::string> pinText;

    ReturnCode process() override
    {
        std::string fullUri = pinFilename.value;
        if (auto synthEdit = drawingHost.as<synthedit::IEmbeddedFileSupport>(); synthEdit && !pinFilename.value.empty())
        {
            ReturnString resolved;
            if (synthEdit->findResourceUri(pinFilename.value.c_str(), &resolved) == ReturnCode::Ok)
            {
                fullUri = resolved.str();
                synthEdit->registerResourceUri(fullUri.c_str());
            }
        }

        std::string text;
        if (!fullUri.empty())
        {
            std::ifstream file(se_fs::path(fullUri), std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        pinText = text;

        return ReturnCode::Ok;
    }
};

namespace
{
auto r17c = gmpi::Register<SvgStringGeometry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: SvgStringGeometry" name="Svg String Geometry" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="SVG Text" datatype="string_utf8"/>
      <Pin name="Path" datatype="object:path" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");

auto r17d = gmpi::Register<FileToString>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: FileToString" name="File To String" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="File" datatype="string_utf8" isFilename="true"/>
      <Pin name="Text" datatype="string_utf8" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Build a gmpi::drawing::Color from RGBA floats and pass it out a 'struct:color' pin.
// The colour travels as a plain value (the Color struct itself), not a reference-counted interface.
struct ColorFromRGBA final : public PluginEditorNoGui
{
    In<float> pinRed;
    In<float> pinGreen;
    In<float> pinBlue;
    In<float> pinAlpha;
    Out<gmpi::drawing::Color> pinColor;

    ReturnCode process() override
    {
        pinColor = gmpi::drawing::Color{ pinRed.value, pinGreen.value, pinBlue.value, pinAlpha.value };
        return ReturnCode::Ok;
    }
};

namespace
{
auto r25 = gmpi::Register<ColorFromRGBA>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: ColorFromRGBA" name="Color (RGBA)" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Red" datatype="float"/>
      <Pin name="Green" datatype="float"/>
      <Pin name="Blue" datatype="float"/>
      <Pin name="Alpha" datatype="float" default="1"/>
      <Pin name="Color" datatype="struct:color" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// ---- Transform producers ----------------------------------------------------------------
// A transform is a 'struct:transform' = gmpi::drawing::Matrix3x2 (a 2D affine matrix, plain
// value like a Color). Matrix3x2 defaults to identity, so an unconnected transform pin is a
// harmless no-op. These are atomic (one transform each); chain them with Combine Transforms.

// Rotation by an angle given in TURNS (1 turn = a full circle), not radians.
struct Rotation final : public PluginEditorNoGui
{
    In<float>                    pinTurns;
    Out<gmpi::drawing::Matrix3x2> pinTransform;

    ReturnCode process() override
    {
        const float radians = pinTurns.value * 2.0f * static_cast<float>(M_PI);
        pinTransform = makeRotation(radians);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r27 = gmpi::Register<Rotation>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Rotation" name="Rotation" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Angle (turns)" datatype="float"/>
      <Pin name="Transform" datatype="struct:transform" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Translation by (X, Y).
struct Translation final : public PluginEditorNoGui
{
    In<float>                    pinX;
    In<float>                    pinY;
    Out<gmpi::drawing::Matrix3x2> pinTransform;

    ReturnCode process() override
    {
        pinTransform = makeTranslation(pinX.value, pinY.value);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r28 = gmpi::Register<Translation>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Translation" name="Translation" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="X" datatype="float"/>
      <Pin name="Y" datatype="float"/>
      <Pin name="Transform" datatype="struct:transform" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Scale by (X, Y). Defaults to 1 (identity) so an unconnected scale doesn't collapse geometry.
struct Scale final : public PluginEditorNoGui
{
    In<float>                    pinX;
    In<float>                    pinY;
    Out<gmpi::drawing::Matrix3x2> pinTransform;

    ReturnCode process() override
    {
        pinTransform = makeScale(pinX.value, pinY.value);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r29 = gmpi::Register<Scale>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Scale" name="Scale" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="X" datatype="float" default="1"/>
      <Pin name="Y" datatype="float" default="1"/>
      <Pin name="Transform" datatype="struct:transform" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Combine two transforms into one: Result = A * B (i.e. apply A, then B).
struct CombineTransforms final : public PluginEditorNoGui
{
    In<gmpi::drawing::Matrix3x2> pinA;
    In<gmpi::drawing::Matrix3x2> pinB;
    Out<gmpi::drawing::Matrix3x2> pinResult;

    ReturnCode process() override
    {
        pinResult = pinA.value * pinB.value;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r30 = gmpi::Register<CombineTransforms>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: CombineTransforms" name="Combine Transforms" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="A" datatype="struct:transform"/>
      <Pin name="B" datatype="struct:transform"/>
      <Pin name="A x B" datatype="struct:transform" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Concrete, mutable style. Reference counted; the producing module owns it.
struct StyleObject final : public IStyle
{
    gmpi::shared_ptr<IBrushSource> fill;   // null = not filled
    gmpi::shared_ptr<IBrushSource> stroke; // null = not stroked
    float strokeWidth = 1.0f;
    int32_t strokeCap = 0;                 // CapStyle::Flat
    float glowRadius = 0.0f;               // no glow
    gmpi::drawing::Color glowColor{};      // alpha 0 = the shape's own colour

    IBrushSource* getFill() override { return fill.get(); }
    IBrushSource* getStroke() override { return stroke.get(); }
    gmpi::ReturnCode getStrokeWidth(float* w) override { *w = strokeWidth; return gmpi::ReturnCode::Ok; }
    int32_t getStrokeCap() override { return strokeCap; }
    gmpi::ReturnCode getGlowRadius(float* r) override { *r = glowRadius; return gmpi::ReturnCode::Ok; }
    gmpi::ReturnCode getGlowColor(gmpi::drawing::Color* c) override { *c = glowColor; return gmpi::ReturnCode::Ok; }

    GMPI_QUERYINTERFACE_METHOD(IStyle);
    GMPI_REFCOUNT
};

// Bundles how a shape is painted into a single 'object:style' output.
// Build the style once and fan the one wire out to as many renderers as you like.
// Fill and Stroke each take any brush (Solid Brush, Linear Gradient, Radial Gradient); a part with no brush isn't painted.
struct StyleBuilder final : public PluginEditorNoGui
{
    ObjectIn<IBrushSource>   pinFill;
    ObjectIn<IBrushSource>   pinStroke;
    In<float>                pinStrokeWidth;
    In<int32_t>              pinCap;
    In<float>                pinGlowRadius;
    In<gmpi::drawing::Color> pinGlowColor;
    ObjectOut<IStyle>        pinStyle;

    StyleBuilder()
    {
        pinStrokeWidth.value = 1.0f;
    }

    ReturnCode process() override
    {
        // create the style object once, then keep mutating it in place and re-sending.
        if (!pinStyle)
            pinStyle.value.attach(new StyleObject());

        auto* s = static_cast<StyleObject*>(pinStyle.value.get());
        s->fill        = pinFill.value;
        s->stroke      = pinStroke.value;
        s->strokeWidth = pinStrokeWidth.value;
        s->strokeCap   = pinCap.value;
        s->glowRadius  = (std::max)(0.0f, pinGlowRadius.value);
        s->glowColor   = pinGlowColor.value;

        pinStyle.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r65 = gmpi::Register<StyleBuilder>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Style" name="Style" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Fill" datatype="object:brush"/>
      <Pin name="Stroke" datatype="object:brush"/>
      <Pin name="Stroke Width" datatype="float" default="1"/>
      <Pin name="Cap" datatype="enum" default="0" metadata="Flat,Square,Round"/>
      <Pin name="Glow Radius" datatype="float"/>
      <Pin name="Glow Color" datatype="struct:color"/>
      <Pin name="Style" datatype="object:style" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// The Style that takes colours in place of brushes, kept for the projects saved with it.
struct ColorStyleBuilder final : public PluginEditorNoGui
{
    In<gmpi::drawing::Color> pinFill;
    In<gmpi::drawing::Color> pinStroke;
    In<float>                pinStrokeWidth;
    In<int32_t>              pinCap;
    ObjectOut<IStyle>         pinStyle;
    In<float>                pinGlowRadius; // after the output, so saved wires to Style keep their pin
    In<gmpi::drawing::Color> pinGlowColor;

    ColorStyleBuilder()
    {
        // visible defaults: opaque-black 1px stroke, no fill (fill alpha stays 0).
        pinStroke.value = gmpi::drawing::Color{ 0, 0, 0, 1 };
        pinStrokeWidth.value = 1.0f;
    }

    ReturnCode process() override
    {
        // create the style object once, then keep mutating it in place and re-sending.
        if (!pinStyle)
            pinStyle.value.attach(new StyleObject());

        auto* s = static_cast<StyleObject*>(pinStyle.value.get());
        s->fill        = solidBrush(pinFill.value);
        s->stroke      = solidBrush(pinStroke.value);
        s->strokeWidth = pinStrokeWidth.value;
        s->strokeCap   = pinCap.value;
        s->glowRadius  = (std::max)(0.0f, pinGlowRadius.value);
        s->glowColor   = pinGlowColor.value;

        pinStyle.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r26 = gmpi::Register<ColorStyleBuilder>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: StyleBuilder" name="Style (old)" category="Debug/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Fill" datatype="struct:color"/>
      <Pin name="Stroke" datatype="struct:color"/>
      <Pin name="Stroke Width" datatype="float" default="1"/>
      <Pin name="Cap" datatype="enum" default="0" metadata="Flat,Square,Round"/>
      <Pin name="Style" datatype="object:style" direction="out"/>
      <Pin name="Glow Radius" datatype="float"/>
      <Pin name="Glow Color" datatype="struct:color"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// A brush of one colour, for a Style's Fill or Stroke.
struct SolidBrush final : public PluginEditorNoGui
{
    In<gmpi::drawing::Color> pinColor;
    ObjectOut<IBrushSource>  pinBrush;

    SolidBrush()
    {
        pinColor.value = Colors::White;
    }

    ReturnCode process() override
    {
        // a new object each time, so a Style holding the old one sees a change.
        gmpi::shared_ptr<IBrushSource> brush;
        brush.attach(new SolidBrushObject(pinColor.value));

        pinBrush = brush.get();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r66 = gmpi::Register<SolidBrush>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: SolidBrush" name="Solid Brush" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Color" datatype="struct:color" default="FFFFFFFF"/>
      <Pin name="Brush" datatype="object:brush" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Concrete gradient brush, laid over the painted area by CSS's rules. Reference counted; the producing module owns it.
struct GradientObject final : public IBrushSource
{
    bool radial{};
    float angle = 180.0f;       // linear: CSS degrees, clockwise from straight up
    Point center{ 0.5f, 0.5f }; // radial: both are fractions of the area's width and height
    Point radius{ 0.5f, 0.5f };
    std::vector<Gradientstop> stops;

    gmpi::ReturnCode createBrush(drawing::api::IDeviceContext* context, const gmpi::drawing::Rect* area, drawing::api::IBrush** returnBrush) override
    {
        *returnBrush = {};
        if (stops.empty())
            return gmpi::ReturnCode::Fail;

        Graphics g(context);
        Brush brush;

        const float w = getWidth(*area);
        const float h = getHeight(*area);

        if (radial)
        {
            const Point c{ area->left + center.x * w, area->top + center.y * h };
            brush = g.createRadialGradientBrush({ c, {}, radius.x * w, radius.y * h }, {}, g.createGradientstopCollection(stops));
        }
        else
        {
            // CSS: the line crosses the centre, just long enough that the end colours reach the corners.
            const double radians = angle * (3.14159265358979323846 / 180.0);
            const double dx = std::sin(radians);
            const double dy = -std::cos(radians);
            const double half = 0.5 * (std::fabs(w * dx) + std::fabs(h * dy));
            const double cx = 0.5 * (area->left + area->right);
            const double cy = 0.5 * (area->top + area->bottom);

            brush = g.createLinearGradientBrush(stops,
                { static_cast<float>(cx - dx * half), static_cast<float>(cy - dy * half) },
                { static_cast<float>(cx + dx * half), static_cast<float>(cy + dy * half) });
        }

        return giveBrush(brush, returnBrush);
    }
    bool usesArea() override { return true; }

    // its most opaque stop.
    gmpi::ReturnCode getColor(gmpi::drawing::Color* returnColor) override
    {
        *returnColor = {};
        for (const auto& stop : stops)
        {
            if (stop.color.a > returnColor->a)
                *returnColor = stop.color;
        }
        return gmpi::ReturnCode::Ok;
    }

    GMPI_QUERYINTERFACE_METHOD(IBrushSource);
    GMPI_REFCOUNT
};

// One colour of a gradient and where it sits: what a 'struct:gradientstop' wire carries.
struct ColorStop
{
    float position = -1.0f; // percent along the gradient. Below zero = evenly between its neighbours.
    gmpi::drawing::Color color{};

    bool operator!=(const ColorStop& other) const
    {
        return position != other.position || color.r != other.color.r || color.g != other.color.g || color.b != other.color.b || color.a != other.color.a;
    }
};

// A gradient's stops, placed and blended as CSS does. A stop without a position sits evenly between its neighbours,
// the first at 0% and the last at 100%.
static std::vector<Gradientstop> makeGradientStops(const std::vector<ColorStop>& colorStops)
{
    const auto count = colorStops.size();
    if (count == 0)
        return {};

    std::vector<float> at(count); // 0..1, -1 = not given
    for (size_t i = 0; i < count; ++i)
        at[i] = colorStops[i].position < 0.0f ? -1.0f : (std::min)(colorStops[i].position * 0.01f, 1.0f);

    if (at.front() < 0.0f)
        at.front() = 0.0f;
    if (at.back() < 0.0f)
        at.back() = count > 1 ? 1.0f : at.front();

    // none before the one ahead of it, then the gaps spread evenly.
    float furthest = 0.0f;
    for (auto& position : at)
    {
        if (position >= 0.0f)
            position = furthest = (std::max)(position, furthest);
    }
    for (size_t i = 1; i < count; ++i)
    {
        if (at[i] >= 0.0f)
            continue;

        size_t next = i;
        while (at[next] < 0.0f)
            ++next;

        const float step = (at[next] - at[i - 1]) / static_cast<float>(next - i + 1);
        for (size_t j = i; j < next; ++j)
            at[j] = at[j - 1] + step;
    }

    if (count == 1)
        return { { at[0], colorStops[0].color } };

    // CSS blends two stops as sRGB values weighted by their alpha; a brush blends them in linear light, alpha apart.
    // In-between stops, coloured as CSS would colour them, make up the difference.
    constexpr int steps = 16;

    auto encode = [](const gmpi::drawing::Color& c) { return gmpi::drawing::Color{ linearToSRGB01(c.r), linearToSRGB01(c.g), linearToSRGB01(c.b), c.a }; };
    auto decode = [](float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); };

    std::vector<Gradientstop> stops;
    auto add = [&stops](float position, const gmpi::drawing::Color& c)
    {
        if (!stops.empty())
        {
            const auto& last = stops.back();
            if (last.position == position && last.color.r == c.r && last.color.g == c.g && last.color.b == c.b && last.color.a == c.a)
                return;
        }
        stops.push_back({ position, c });
    };

    for (size_t i = 0; i + 1 < count; ++i)
    {
        const auto& from = colorStops[i].color;
        const auto& to = colorStops[i + 1].color;
        const auto e0 = encode(from);
        const auto e1 = encode(to);

        // one colour all the way (the other end is transparent, or the same colour) needs nothing in between.
        const bool oneColor = from.a <= 0.0f || to.a <= 0.0f || (from.r == to.r && from.g == to.g && from.b == to.b);
        const int n = (oneColor || at[i + 1] <= at[i]) ? 1 : steps;

        for (int k = 0; k <= n; ++k)
        {
            const float f = static_cast<float>(k) / n;
            const float fromWeight = from.a * (1.0f - f);
            const float toWeight = to.a * f;
            const float weight = fromWeight + toWeight;
            const float mix = weight > 0.0f ? toWeight / weight : (from.a > 0.0f ? 0.0f : 1.0f); // nothing shows: the colour of the visible end

            gmpi::drawing::Color c;
            if (mix <= 0.0f)
                c = from;
            else if (mix >= 1.0f)
                c = to;
            else
                c = { decode(e0.r + (e1.r - e0.r) * mix), decode(e0.g + (e1.g - e0.g) * mix), decode(e0.b + (e1.b - e0.b) * mix), 0.0f };

            c.a = from.a + (to.a - from.a) * f;
            add(at[i] + (at[i + 1] - at[i]) * f, c);
        }
    }

    return stops;
}

// One colour of a gradient and where it sits, in percent along it. With Position below zero it sits evenly between
// its neighbours, the first at 0 and the last at 100.
struct GradientStopBuilder final : public PluginEditorNoGui
{
    In<gmpi::drawing::Color> pinColor;
    In<float>                pinPosition;
    Out<ColorStop>           pinStop;

    GradientStopBuilder()
    {
        pinColor.value = Colors::White;
        pinPosition.value = -1.0f;
    }

    ReturnCode process() override
    {
        pinStop = ColorStop{ pinPosition.value, pinColor.value };
        return ReturnCode::Ok;
    }
};

namespace
{
auto r68 = gmpi::Register<GradientStopBuilder>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: GradientStop" name="Gradient Stop" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Color" datatype="struct:color" default="FFFFFFFF"/>
      <Pin name="Position" datatype="float" default="-1"/>
      <Pin name="Stop" datatype="struct:gradientstop" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// What the gradient brushes share: one auto-duplicated Stop per colour, after the module's own pins.
struct GradientBuilder : public PluginEditorNoGui
{
    int ownPinCount{};
    std::vector<std::unique_ptr<In<ColorStop>>> pinStops;

    explicit GradientBuilder(int ownPins) : ownPinCount(ownPins) {}

    ReturnCode initialize() override
    {
        synthedit::PinInformation info(editorHost.get());
        const auto stopCount = static_cast<int>(info.pins.size()) - ownPinCount;

        // a pin registers with the editor under construction, which is no longer this one.
        constructingInstance = this;
        for (int i = 0; i < stopCount; ++i)
            pinStops.push_back(std::make_unique<In<ColorStop>>());
        constructingInstance = nullptr;

        return PluginEditorNoGui::initialize();
    }

    // a new object each time, so a Style holding the old one sees a change.
    gmpi::shared_ptr<GradientObject> makeGradient()
    {
        std::vector<ColorStop> colorStops;
        for (auto& pin : pinStops)
            colorStops.push_back(pin->value);

        gmpi::shared_ptr<GradientObject> gradient;
        gradient.attach(new GradientObject());
        gradient->stops = makeGradientStops(colorStops);
        return gradient;
    }
};

// CSS's linear-gradient(): Angle in degrees (0 = upward, 90 = to the right, 180 = downward), sized to the shape it paints.
struct LinearGradient final : public GradientBuilder
{
    In<float>               pinAngle;
    ObjectOut<IBrushSource> pinBrush;

    LinearGradient() : GradientBuilder(2)
    {
        pinAngle.value = 180.0f;
    }

    ReturnCode process() override
    {
        auto gradient = makeGradient();
        gradient->angle = pinAngle.value;

        pinBrush = gradient.get();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r63 = gmpi::Register<LinearGradient>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: LinearGradient" name="Linear Gradient" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Angle" datatype="float" default="180"/>
      <Pin name="Brush" datatype="object:brush" direction="out"/>
      <Pin name="Stop" datatype="struct:gradientstop" autoDuplicate="true" autoRename="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// CSS's radial-gradient(Radius X% Radius Y% at Center X% Center Y%, ...): all four are percentages of the shape it paints.
struct RadialGradient final : public GradientBuilder
{
    In<float>               pinRadiusX;
    In<float>               pinRadiusY;
    In<float>               pinCenterX;
    In<float>               pinCenterY;
    ObjectOut<IBrushSource> pinBrush;

    RadialGradient() : GradientBuilder(5)
    {
        pinRadiusX.value = pinRadiusY.value = pinCenterX.value = pinCenterY.value = 50.0f;
    }

    ReturnCode process() override
    {
        auto gradient = makeGradient();
        gradient->radial = true;
        gradient->radius = { pinRadiusX.value * 0.01f, pinRadiusY.value * 0.01f };
        gradient->center = { pinCenterX.value * 0.01f, pinCenterY.value * 0.01f };

        pinBrush = gradient.get();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r67 = gmpi::Register<RadialGradient>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RadialGradient" name="Radial Gradient" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Radius X" datatype="float" default="50"/>
      <Pin name="Radius Y" datatype="float" default="50"/>
      <Pin name="Center X" datatype="float" default="50"/>
      <Pin name="Center Y" datatype="float" default="50"/>
      <Pin name="Brush" datatype="object:brush" direction="out"/>
      <Pin name="Stop" datatype="struct:gradientstop" autoDuplicate="true" autoRename="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// The uniform scale that fits a drawing made for Design Width x Design Height into Width x Height (wire those from
// Control Size). Fed to every Render's Transform, it makes a fixed-size drawing resize with its control.
struct FitTransform final : public PluginEditorNoGui
{
    In<float> pinWidth;
    In<float> pinHeight;
    In<float> pinDesignWidth;
    In<float> pinDesignHeight;
    Out<gmpi::drawing::Matrix3x2> pinTransform;
    Out<float> pinScale;

    ReturnCode process() override
    {
        const float scale = (std::max)(0.0f, (std::min)(
            pinWidth.value / (std::max)(pinDesignWidth.value, 0.001f),
            pinHeight.value / (std::max)(pinDesignHeight.value, 0.001f)));

        pinTransform = makeScale(scale, scale);
        pinScale = scale;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r64 = gmpi::Register<FitTransform>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: FitTransform" name="Fit" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Width" datatype="float" default="100"/>
      <Pin name="Height" datatype="float" default="100"/>
      <Pin name="Design Width" datatype="float" default="100"/>
      <Pin name="Design Height" datatype="float" default="100"/>
      <Pin name="Transform" datatype="struct:transform" direction="out"/>
      <Pin name="Scale" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct RenderGeometry final : public PluginEditor
{
    ObjectIn<drawing::api::IPathGeometry> pinInput;
    ObjectIn<IStyle>                      pinStyle;
    In<gmpi::drawing::Rect>               pinPanelRect; // hidden, superseded by Auto Size: where to render on the parent panel. For patches saved with it wired.
    In<gmpi::drawing::Matrix3x2>          pinTransform; // applied to the geometry before it's centred; identity when unconnected.
    ObjectIn<drawing::api::IPathGeometry> pinClip;      // drawing is kept inside this path, which the Transform moves too.
    In<bool>                              pinAutoSize;  // sized and placed by the path and Transform, not by our panel rectangle.

    GlowImage glow;
    bool glowDirty = true;
    gmpi::drawing::Rect glowReach{};  // where the glow reaches, in the path's coordinates. Empty = no glow.
    gmpi::drawing::Rect shapeReach{}; // where the fill and stroke reach, likewise. Empty = nothing drawn.
    ControlArea control;
    gmpi::drawing::Rect drawnRect{};  // last area drawn, so a drawing that moves also erases the old spot.

    RenderGeometry()
    {
        // redraw whenever the geometry or its style changes.
        auto invalidate = [this](PinBase*) { glowDirty = true; updateReach(); invalidateDrawing(); };
        pinInput.onUpdate = invalidate;
        pinStyle.onUpdate = invalidate;
        pinAutoSize.onUpdate = [this](PinBase*) { if (pinAutoSize.value) control.watch(); invalidateDrawing(); };
        pinPanelRect.onUpdate = [this](PinBase*) { invalidateDrawing(); };
        control.onChange = [this] { invalidateDrawing(); };
        pinTransform.onUpdate = [this](PinBase*) { invalidateDrawing(); };
        pinClip.onUpdate = [this](PinBase*) { invalidateDrawing(); };
    }

    // The area whose centre the path is drawn about: our panel rectangle or, with Auto Size in a panel
    // sub-view, the whole control.
    gmpi::drawing::Rect drawingBounds()
    {
        if (pinAutoSize.value && control)
            return control.rect();

        if (!control.drawsInParent || empty(pinPanelRect.value))
            return bounds;

        float x{}, y{};
        control.drawsInParent->getPositionInParent(&x, &y);
        return offsetRect(pinPanelRect.value, { -x, -y });
    }

    // the path's own origin sits at the centre of our area.
    gmpi::drawing::Matrix3x2 pathTransform(const gmpi::drawing::Rect& area)
    {
        return pinTransform.value * makeTranslation((area.left + area.right) * 0.5f, (area.top + area.bottom) * 0.5f);
    }

    // Everywhere we paint. With Auto Size that is the drawing itself, wherever the Transform puts it;
    // without, our panel rectangle plus any glow that spills past it (a shadow, say).
    gmpi::drawing::Rect paintedArea()
    {
        const auto area = drawingBounds();

        if (pinAutoSize.value)
        {
            const auto reach = empty(shapeReach) ? glowReach : (empty(glowReach) ? shapeReach : unionRect(shapeReach, glowReach));
            return empty(reach) ? area : inflateRect(transformBounds(pathTransform(area), reach), 1.0f); // room for the antialiased edge
        }

        if (empty(glowReach))
            return area;

        return unionRect(area, transformBounds(pathTransform(area), glowReach));
    }

    void updateReach()
    {
        glowReach = shapeReach = {};

        PathGeometry geometry;
        if (!drawingHost || !pinInput || ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return;

        gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        drawingHost->getDrawingFactory(unknown.put());
        Factory factory;
        if (!unknown || ReturnCode::Ok != unknown->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory)))
            return;

        if (const GlowShape shape(factory, geometry, pinStyle.value.get()); shape)
            glowReach = shape.reach();

        if (const StylePaint paint(pinStyle.value.get()); paint.fills() || paint.strokes())
        {
            auto strokeStyle = factory.createStrokeStyle(static_cast<CapStyle>(paint.cap));
            const auto extent = geometry.getWidenedBounds(paint.strokes() ? paint.strokeWidth : 0.0f, strokeStyle);
            if (std::isfinite(extent.left) && std::isfinite(extent.right) && std::isfinite(extent.top) && std::isfinite(extent.bottom))
                shapeReach = extent;
        }
    }

    void invalidateDrawing()
    {
        if (!drawingHost)
            return;

        const auto painted = paintedArea();
        const bool moved = painted.left != drawnRect.left || painted.top != drawnRect.top || painted.right != drawnRect.right || painted.bottom != drawnRect.bottom;

        if (!control.drawsInParent)
            drawingHost->invalidateRect({});

        drawingHost->invalidateRect(&drawnRect);
        drawnRect = painted;
        drawingHost->invalidateRect(&drawnRect);

        // painting somewhere new can change our clip area, which the host caches.
        if (moved)
            drawingHost->invalidateMeasure();
    }

    ReturnCode setHost(gmpi::api::IUnknown* phost) override
    {
        control.setHost(phost);
		return PluginEditor::setHost(phost);
    }

    ReturnCode getClipArea(drawing::Rect* returnRect) override
    {
        *returnRect = paintedArea();
        return ReturnCode::Ok;
    }

    // A decoration should not own every click in its rectangle: only the shape itself
    // is a hit. The stroke counts over at least kHitStrokeWidth DIPs so a hairline can
    // still be picked; the interior counts only when it is actually painted (a
    // transparent fill is empty space, and the click falls through to whatever is
    // beneath). Tested under the same transform render() draws with.
    static constexpr float kHitStrokeWidth = 3.0f;

    ReturnCode hitTest(gmpi::drawing::Point point, int32_t /*flags*/) override
    {
        if (!pinInput)
            return ReturnCode::Fail;

        PathGeometry geometry;
        if (ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return ReturnCode::Fail;

        const StylePaint paint(pinStyle.value.get());
        const auto world = pathTransform(drawingBounds());

        bool hit{};
        if (paint.fills())
            AccessPtr::get(geometry)->fillContainsPoint(point, &world, &hit);

        if (!hit && paint.strokes())
            AccessPtr::get(geometry)->strokeContainsPoint(point, (std::max)(paint.strokeWidth, kHitStrokeWidth), nullptr, &world, &hit);

        return hit ? ReturnCode::Ok : ReturnCode::Fail;
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
		if (!pinInput)
			return ReturnCode::Ok;

        const auto area = drawingBounds();
        drawnRect = paintedArea();

        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, drawnRect);

        // wrap the incoming interface so we can draw it.
        PathGeometry geometry;
        if (ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return ReturnCode::Fail;

        const StylePaint paint(pinStyle.value.get());

        if (glowDirty)
        {
            glow = makeGlow(g.getFactory(), geometry, pinStyle.value.get(), drawingHost ? drawingHost->getRasterizationScale() : 1.0f);
            glowDirty = false;
        }

        // origin at the widget centre (geometry is authored centred on origin).
        TempTransform tt(g, pathTransform(area));

        PathGeometry clipGeometry;
        std::optional<ClipDrawingToGeometry> clip;
        if (pinClip && ReturnCode::Ok == pinClip.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(clipGeometry)))
            clip.emplace(g, clipGeometry);

        glow.draw(g); // behind the shape

        StrokeStyle strokeStyle;
        if (paint.strokes() || (paint.fills() && paint.fill->usesArea()))
            strokeStyle = g.getFactory().createStrokeStyle(static_cast<CapStyle>(paint.cap));

        // fill the interior, then stroke the outline.
        PaintBrush brush;
        if (paint.fills())
        {
            makePathBrush(brush, g, paint.fill, geometry, 0.0f, strokeStyle);
            if (brush)
                g.fillGeometry(geometry, brush);
        }
        if (paint.strokes())
        {
            brush = {};
            makePathBrush(brush, g, paint.stroke, geometry, paint.strokeWidth, strokeStyle);
            if (brush)
                g.drawGeometry(geometry, brush, paint.strokeWidth, strokeStyle);
        }

        return ReturnCode::Ok;
    }
};

namespace
{
auto r18 = gmpi::Register<RenderGeometry>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RenderGeometry" name="Render" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Path" datatype="object:path"/>
      <Pin name="Style" datatype="object:style"/>
      <Pin name="Panel Rect" datatype="struct:rect" private="true"/>
      <Pin name="Transform" datatype="struct:transform"/>
      <Pin name="Clip" datatype="object:path"/>
      <Pin name="Auto Size" datatype="bool" isMinimised="true"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// One point of a path being edited.
struct PathNode
{
    Point pos{};
    Point in{};    // control point of the curve arriving here; pos when there is none
    Point out{};   // control point of the curve leaving here; likewise
    bool curve{};  // the segment arriving here is a cubic. On a figure's first point, that is its closing segment.
    bool starts{}; // first point of a figure
    bool closes{}; // last point of a closed figure
};

// Collects a path as PathNodes. The base class turns arcs and quadratics into cubics.
struct PathNodeSink final : public se::generic_graphics::GeometrySink
{
    std::vector<PathNode>& nodes;

    explicit PathNodeSink(std::vector<PathNode>& n) : nodes(n) {}

    void beginFigure(Point p, FigureBegin figureBegin) override
    {
        se::generic_graphics::GeometrySink::beginFigure(p, figureBegin);
        nodes.push_back({ p, p, p, false, true });
    }
    void addLine(Point p) override
    {
        lastPoint = p;
        nodes.push_back({ p, p, p });
    }
    void addBezier(const BezierSegment* bezier) override
    {
        lastPoint = bezier->point3;
        nodes.back().out = bezier->point1;
        nodes.push_back({ bezier->point3, bezier->point2, bezier->point3, true });
    }
    void endFigure(FigureEnd figureEnd) override
    {
        if (figureEnd == FigureEnd::Closed)
            nodes.back().closes = true;
    }
    void setFillMode(FillMode) override {}
};

// Draws Path (SVG path data, origin at our centre). Where the host lets us design (synthedit::IDesigner: the editor, panel
// unlocked) a double-click on the path starts editing its points, and each change is stored as the Path pin's default.
// Until then, and once the module is deselected or double-clicked again, the path is one object: the host selects it and
// drags the module about.
// Editing: click adds a point (drag for a curve, Shift starts a new figure, on the path inserts one); drag points and their
// handles; Alt-click switches a segment between line and curve; clicking the first point closes the figure; right-click for the rest.
// 'Import SVG...' on that menu replaces the path with the shapes of an SVG file.
class PathEditor final : public PluginEditor, public gmpi::api::IDrawingLayer, public synthedit::IDesignerClient
{
    In<std::string> pinPath;
    ObjectIn<IStyle> pinStyle; // none: a white 1px line

    gmpi::shared_ptr<synthedit::IDesigner> designer; // null = display only

    std::vector<PathNode> nodes;
    std::string loaded;            // the Path pin's value, as the document has it
    std::string current;           // 'nodes' as path data
    bool edited{};                 // changed since the mouse gesture began
    bool editing{};                // the points are shown and the mouse works on them. Otherwise the host selects and drags us.
    int clickAdded = -1;           // the point the last click made, in case that click was the first of a double-click
    int selected = -1;
    enum class Drag { None, Point, In, Out, NewPoint } drag = Drag::None;
    Size grabOffset{};             // from the pointer to the thing dragged
    Point downPoint{};
    Point pointer{};               // latest position, for the context menu
    gmpi::shared_ptr<gmpi::api::IFileDialog> fileDialog; // 'Import SVG', while it is open
    GlowImage glow;                // the Style's, in the path's coordinates
    bool glowDirty = true;

    static constexpr float kPointReach = 6.0f; // how near counts as a hit, in DIPs
    static constexpr float kHandleReach = 5.0f;
    static constexpr float kPathReach = 4.0f;

    struct Segment { int from, to; }; // 'to' is the figure's first point for a closing segment

    static Point lerp(Point a, Point b, float t) { return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t }; }
    static bool same(Point a, Point b) { return a.x == b.x && a.y == b.y; }
    static float distance(Point a, Point b) { return std::hypot(a.x - b.x, a.y - b.y); }
    static Point snap(Point p) { return { std::round(p.x * 4.0f) * 0.25f, std::round(p.y * 4.0f) * 0.25f }; }

    // distance from p to the line a-b, and how far along it (0-1) the nearest point is.
    static float distanceToLine(Point p, Point a, Point b, float& t)
    {
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float length2 = dx * dx + dy * dy;
        t = length2 > 1e-6f ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length2, 0.0f, 1.0f) : 0.0f;
        return distance(p, lerp(a, b, t));
    }

    static Point curveAt(Point p0, Point p1, Point p2, Point p3, float t)
    {
        const Point q0 = lerp(p0, p1, t), q1 = lerp(p1, p2, t), q2 = lerp(p2, p3, t);
        return lerp(lerp(q0, q1, t), lerp(q1, q2, t), t);
    }

    static float distanceToCurve(Point p, Point p0, Point p1, Point p2, Point p3, float& t)
    {
        constexpr int steps = 24;
        float best = (std::numeric_limits<float>::max)();
        Point from = p0;
        for (int i = 1; i <= steps; ++i)
        {
            const Point to = curveAt(p0, p1, p2, p3, static_cast<float>(i) / steps);
            float along;
            if (const float d = distanceToLine(p, from, to, along); d < best)
            {
                best = d;
                t = (i - 1 + along) / steps;
            }
            from = to;
        }
        return best;
    }

    int figureStart(int i) const
    {
        while (i > 0 && !nodes[i].starts)
            --i;
        return i;
    }

    int figureEnd(int i) const
    {
        while (i + 1 < static_cast<int>(nodes.size()) && !nodes[i + 1].starts)
            ++i;
        return i;
    }

    bool arriving(int i, Segment& s) const
    {
        if (!nodes[i].starts)
        {
            s = { i - 1, i };
            return true;
        }

        const int last = figureEnd(i);
        s = { last, i };
        return nodes[last].closes;
    }

    bool leaving(int i, Segment& s) const
    {
        const int last = figureEnd(i);
        s = { i, i < last ? i + 1 : figureStart(i) };
        return i < last || nodes[last].closes;
    }

    // which of a point's curve handles to show: not one that sits on the point. The last point of an open figure may have one waiting for the next point.
    struct Handles { bool in, out; };
    Handles handles(int i) const
    {
        const auto& n = nodes[i];
        Segment s;
        const bool in = arriving(i, s) && nodes[s.to].curve && !same(n.in, n.pos);
        const bool out = (!leaving(i, s) || nodes[s.to].curve) && !same(n.out, n.pos);
        return { in, out };
    }

    void load(const std::string& text)
    {
        nodes.clear();
        {
            GeometrySink sink;
            *AccessPtr::put(sink) = new PathNodeSink(nodes);
            SvgParser::detail::BoundsAccumulator extent;
            SvgParser::detail::PathBuilder builder{ sink, extent };
            SvgParser::detail::parsePathData(text, builder);
        }

        // a closing curve that ends back on the figure's first point belongs to that point.
        for (int i = static_cast<int>(nodes.size()) - 1; i > 0; --i)
        {
            const auto n = nodes[i];
            if (!n.closes || !n.curve || n.starts)
                continue;

            auto& first = nodes[figureStart(i)];
            if (distance(n.pos, first.pos) > 0.001f)
                continue;

            first.curve = true;
            first.in = n.in;
            nodes.erase(nodes.begin() + i);
            nodes[i - 1].closes = true;
        }

        current = pathData();
        glowDirty = true;
    }

    static std::string number(float v)
    {
        char text[32];
        snprintf(text, sizeof(text), "%.4f", v);
        std::string s(text);
        s.erase(s.find_last_not_of('0') + 1);
        if (s.back() == '.')
            s.pop_back();
        return s == "-0" ? "0" : s;
    }

    static std::string xy(Point p) { return number(p.x) + ' ' + number(p.y); }

    std::string pathData() const
    {
        std::string d;
        for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
        {
            const auto& n = nodes[i];
            if (!d.empty())
                d += ' ';

            if (n.starts)
                d += "M " + xy(n.pos);
            else if (n.curve)
                d += "C " + xy(nodes[i - 1].out) + ' ' + xy(n.in) + ' ' + xy(n.pos);
            else
                d += "L " + xy(n.pos);

            if (n.closes)
            {
                if (const auto& first = nodes[figureStart(i)]; first.curve)
                    d += " C " + xy(n.out) + ' ' + xy(first.in) + ' ' + xy(first.pos);
                d += " Z";
            }
        }
        return d;
    }

    template<typename Map>
    PathGeometry outline(Factory factory, Map map) const
    {
        auto geometry = factory.createPathGeometry();
        auto sink = geometry.open();

        const int count = static_cast<int>(nodes.size());
        for (int i = 0; i < count; ++i)
        {
            const auto& n = nodes[i];
            if (n.starts)
                sink.beginFigure(map(n.pos), FigureBegin::Filled);
            else if (n.curve)
                sink.addBezier({ map(nodes[i - 1].out), map(n.in), map(n.pos) });
            else
                sink.addLine(map(n.pos));

            if (i + 1 == count || nodes[i + 1].starts)
            {
                const auto& first = nodes[figureStart(i)];
                if (n.closes && first.curve)
                    sink.addBezier({ map(n.out), map(first.in), map(first.pos) });
                sink.endFigure(n.closes ? FigureEnd::Closed : FigureEnd::Open);
            }
        }

        sink.close();
        return geometry;
    }

    // the path's coordinates to ours: its origin is our centre.
    Matrix3x2 toView() const
    {
        return makeTranslation((bounds.left + bounds.right) * 0.5f, (bounds.top + bounds.bottom) * 0.5f);
    }

    void redraw()
    {
        if (drawingHost)
            drawingHost->invalidateRect(&bounds);
    }

    // Hand the path to the document. notify: the gesture is over (one undo step; the host may now replace us).
    void store(bool notify)
    {
        if (ReturnCode::Ok == designer->setPinDefault(pinPath.id, static_cast<int32_t>(current.size()), reinterpret_cast<const uint8_t*>(current.data()), notify))
        {
            loaded = current;
            return;
        }

        // the pin's value comes from a wire: not ours to change.
        load(loaded);
        selected = -1;
        drag = Drag::None;
        edited = false;
    }

    // call after anything that may have altered the path.
    void changed()
    {
        if (auto d = pathData(); d != current)
        {
            current = std::move(d);
            glowDirty = true;
            edited = true;
            store(false);
        }
        redraw();
    }

    void gestureDone()
    {
        if (edited)
        {
            edited = false;
            store(true);
        }
    }

    void setEditing(bool on)
    {
        editing = on;
        selected = clickAdded = -1;
        drag = Drag::None;
        redraw();
    }

    int pointAt(Point p, const Matrix3x2& view) const
    {
        for (int i = static_cast<int>(nodes.size()) - 1; i >= 0; --i)
        {
            if (distance(p, transformPoint(view, nodes[i].pos)) <= kPointReach)
                return i;
        }
        return -1;
    }

    // a handle of the selected point.
    Drag handleAt(Point p, const Matrix3x2& view) const
    {
        if (selected < 0)
            return Drag::None;

        const auto& n = nodes[selected];
        const auto shown = handles(selected);
        if (shown.in && distance(p, transformPoint(view, n.in)) <= kHandleReach)
            return Drag::In;
        if (shown.out && distance(p, transformPoint(view, n.out)) <= kHandleReach)
            return Drag::Out;
        return Drag::None;
    }

    bool segmentAt(Point p, const Matrix3x2& view, Segment& found, float& t) const
    {
        float nearest = kPathReach;
        bool hit{};
        for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
        {
            Segment s;
            if (!arriving(i, s))
                continue;

            const auto& a = nodes[s.from];
            const auto& b = nodes[s.to];
            const auto from = transformPoint(view, a.pos), to = transformPoint(view, b.pos);
            float along{};
            const float d = b.curve
                ? distanceToCurve(p, from, transformPoint(view, a.out), transformPoint(view, b.in), to, along)
                : distanceToLine(p, from, to, along);

            if (d < nearest)
            {
                nearest = d;
                found = s;
                t = along;
                hit = true;
            }
        }
        return hit;
    }

    void addPoint(Point p, bool newFigure)
    {
        PathNode n{ p, p, p };
        n.starts = newFigure || nodes.empty() || nodes.back().closes;
        n.curve = !n.starts && !same(nodes.back().out, nodes.back().pos); // the last point's handle was waiting for this
        nodes.push_back(n);
        selected = static_cast<int>(nodes.size()) - 1;
    }

    void insertPoint(Segment s, float t)
    {
        auto& a = nodes[s.from];
        auto& b = nodes[s.to];

        PathNode n;
        if (b.curve)
        {
            const Point q0 = lerp(a.pos, a.out, t), q1 = lerp(a.out, b.in, t), q2 = lerp(b.in, b.pos, t);
            const Point r0 = lerp(q0, q1, t), r1 = lerp(q1, q2, t);
            n = { lerp(r0, r1, t), r0, r1, true };
            a.out = q0;
            b.in = q2;
        }
        else
        {
            n.pos = n.in = n.out = snap(lerp(a.pos, b.pos, t));
        }

        if (s.to <= s.from) // on the closing segment: the new point is the figure's last
        {
            n.closes = true;
            a.closes = false;
        }

        selected = s.from + 1;
        nodes.insert(nodes.begin() + selected, n);
    }

    void deletePoint(int i)
    {
        const int first = figureStart(i), last = figureEnd(i);
        const auto gone = nodes[i];
        nodes.erase(nodes.begin() + i);

        if (first != last) // the rest of its figure carries on
        {
            if (gone.starts)
            {
                nodes[i].starts = true;
                nodes[i].curve = gone.curve;
            }
            if (gone.closes)
                nodes[i - 1].closes = true;

            if (last - first == 1) // one point left: nothing to close
                nodes[first].closes = nodes[first].curve = false;
        }

        selected = -1;
        drag = Drag::None;
    }

    void toggleCurve(Segment s)
    {
        auto& a = nodes[s.from];
        auto& b = nodes[s.to];
        b.curve = !b.curve;
        a.out = b.curve ? lerp(a.pos, b.pos, 1.0f / 3.0f) : a.pos;
        b.in = b.curve ? lerp(a.pos, b.pos, 2.0f / 3.0f) : b.pos;
    }

    void toggleClosed(int i)
    {
        auto& first = nodes[figureStart(i)];
        auto& last = nodes[figureEnd(i)];
        last.closes = !last.closes;

        if (last.closes) // with a curve, if either end has a handle ready for it
        {
            first.curve = !same(last.out, last.pos) || !same(first.in, first.pos);
        }
        else
        {
            first.curve = false;
            first.in = first.pos;
            last.out = last.pos;
        }
    }

    // The shapes under 'parent' as path nodes, placed by every transform on the way down.
    static void importShapes(tinyxml2::XMLElement* parent, const Matrix3x2& placed, std::vector<PathNode>& out)
    {
        for (auto* child = parent->FirstChildElement(); child; child = child->NextSiblingElement())
        {
            const std::string_view name(child->Name());
            if (name == "defs" || name == "clipPath" || name == "mask" || name == "symbol" || name == "pattern" || name == "marker")
                continue; // not drawn where they are written

            if (!SvgParser::detail::resolveStyle({}, child).display)
                continue;

            auto transform = placed;
            if (const char* text = child->Attribute("transform"))
                transform = SvgParser::detail::parseTransform(text) * placed;

            if (name == "g" || name == "a" || name == "svg" || name == "switch")
            {
                importShapes(child, transform, out);
                continue;
            }

            // one shape. The parser reads the children of what it is given, and ignores transforms.
            tinyxml2::XMLDocument holder;
            auto* root = holder.NewElement("svg");
            holder.InsertEndChild(root);
            root->InsertEndChild(child->DeepClone(&holder));

            std::vector<PathNode> shape;
            {
                GeometrySink sink;
                *AccessPtr::put(sink) = new PathNodeSink(shape);
                SvgParser::detail::appendToSink(root, sink);
            }

            for (auto& n : shape)
            {
                n.pos = transformPoint(transform, n.pos);
                n.in = transformPoint(transform, n.in);
                n.out = transformPoint(transform, n.out);
                out.push_back(n);
            }
        }
    }

    // Replaces the path with every shape of an SVG file, the middle of the document at our centre. One undo step.
    void importSvg(const std::string& filename)
    {
        std::string text;
        {
            std::ifstream file(std::filesystem::path(std::u8string(filename.begin(), filename.end())), std::ios::binary);
            text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }

        tinyxml2::XMLDocument doc;
        if (doc.Parse(text.data(), text.size()) != tinyxml2::XML_SUCCESS)
            return;

        auto* svg = doc.FirstChildElement("svg");
        if (!svg)
            return;

        // the size it is drawn at, and its viewBox scaled to that: as the renderer has it.
        const auto length = [svg](const char* attribute)
        {
            const char* value = svg->Attribute(attribute);
            return value ? SvgParser::detail::parseLength(value, 0.0f, 0.0f) : 0.0f;
        };
        Size size{ length("width"), length("height") };
        Matrix3x2 placed;

        if (const char* viewBox = svg->Attribute("viewBox"))
        {
            SvgParser::detail::Scanner scan(viewBox);
            float x{}, y{}, w{}, h{};
            if (scan.readNumber(x) && scan.readNumber(y) && scan.readNumber(w) && scan.readNumber(h) && w > 0.0f && h > 0.0f)
            {
                if (size.width <= 0.0f)
                    size.width = w;
                if (size.height <= 0.0f)
                    size.height = h;

                placed = makeTranslation(-x, -y) * makeScale(size.width / w, size.height / h);
            }
        }

        std::vector<PathNode> imported;
        importShapes(svg, placed, imported);
        if (imported.empty())
            return; // nothing in it to draw: the path stays

        // a document that gives no size is centred on what it draws.
        Point middle{ size.width * 0.5f, size.height * 0.5f };
        if (size.width <= 0.0f || size.height <= 0.0f)
        {
            Rect extent{ imported.front().pos.x, imported.front().pos.y, imported.front().pos.x, imported.front().pos.y };
            for (const auto& n : imported)
            {
                extent.left = (std::min)(extent.left, n.pos.x);
                extent.top = (std::min)(extent.top, n.pos.y);
                extent.right = (std::max)(extent.right, n.pos.x);
                extent.bottom = (std::max)(extent.bottom, n.pos.y);
            }
            middle = { (extent.left + extent.right) * 0.5f, (extent.top + extent.bottom) * 0.5f };
        }

        for (auto& n : imported)
        {
            for (auto point : { &n.pos, &n.in, &n.out })
            {
                point->x -= middle.x;
                point->y -= middle.y;
            }
        }

        nodes = std::move(imported);
        load(pathData()); // as it will be read back
        selected = clickAdded = -1;
        drag = Drag::None;
        edited = false;
        store(true);
        redraw();
    }

    void browseForSvg()
    {
        if (!dialogHost)
            return;

        gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        dialogHost->createFileDialog(static_cast<int32_t>(gmpi::api::FileDialogType::Open), unknown.put());
        fileDialog = unknown.as<gmpi::api::IFileDialog>();
        if (!fileDialog)
            return;

        fileDialog->addExtension("svg", "SVG image");
        fileDialog->addExtension("*");
        fileDialog->showAsync(nullptr, new gmpi::sdk::FileDialogCallback([this](const std::string& filename) { importSvg(filename); }));
    }

public:
    PathEditor()
    {
        // new text replaces the path, local edits included. The same text again (a pin is notified twice) does not.
        pinPath.onUpdate = [this](PinBase*)
            {
                if (pinPath.value == loaded)
                    return;

                loaded = pinPath.value;
                load(loaded);
                selected = -1;
                drag = Drag::None;
                edited = false;
                redraw();
            };

        pinStyle.onUpdate = [this](PinBase*) { glowDirty = true; redraw(); };
    }

    ReturnCode setHost(gmpi::api::IUnknown* phost) override
    {
        designer = nullptr;
        if (phost)
            phost->queryInterface(&synthedit::IDesigner::guid, designer.put_void());

        return PluginEditor::setHost(phost);
    }

    // IDesignerClient: clicking elsewhere ends the editing.
    gmpi::ReturnCode onSelected(bool isSelected) override
    {
        if (!isSelected && editing)
            setEditing(false);

        return ReturnCode::Ok;
    }

    // IDesignerClient: the Pen tool just added us.
    gmpi::ReturnCode beginEditing() override
    {
        if (designer && !editing)
            setEditing(true);

        return ReturnCode::Ok;
    }

    // IDesignerClient: the path stretches with us. Its origin is our centre, so each point only scales.
    gmpi::ReturnCode onResized(float fromWidth, float fromHeight, float toWidth, float toHeight) override
    {
        if (!designer || fromWidth <= 0.0f || fromHeight <= 0.0f)
            return ReturnCode::Ok;

        const Size scale{ toWidth / fromWidth, toHeight / fromHeight };
        for (auto& n : nodes)
        {
            for (auto* p : { &n.pos, &n.in, &n.out })
            {
                p->x *= scale.width;
                p->y *= scale.height;
            }
        }

        changed();
        edited = false; // the host ends this gesture
        return ReturnCode::Ok;
    }

    // Editing, anywhere in our area. Otherwise only the path itself and what its Style paints, or all of our area while
    // there is no path to click on.
    ReturnCode hitTest(gmpi::drawing::Point point, int32_t /*flags*/) override
    {
        if (!designer)
            return ReturnCode::Fail;

        if (editing || nodes.empty())
            return ReturnCode::Ok;

        const auto view = toView();
        Segment segment{};
        float along{};
        if (segmentAt(point, view, segment, along) || pointAt(point, view) >= 0)
            return ReturnCode::Ok;

        // a fill, or a stroke wider than the line's own reach.
        const StylePaint paint(pinStyle.value.get());
        const bool wide = paint.strokes() && paint.strokeWidth > 2.0f * kPathReach;
        if ((!paint.fills() && !wide) || !drawingHost)
            return ReturnCode::Fail;

        Factory factory;
        {
            gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
            drawingHost->getDrawingFactory(unknown.put());
            if (!unknown || ReturnCode::Ok != unknown->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory)))
                return ReturnCode::Fail;
        }

        auto path = outline(factory, [](Point p) { return p; });

        bool hit{};
        if (paint.fills())
            AccessPtr::get(path)->fillContainsPoint(point, &view, &hit);

        if (!hit && wide)
            AccessPtr::get(path)->strokeContainsPoint(point, paint.strokeWidth, nullptr, &view, &hit);

        return hit ? ReturnCode::Ok : ReturnCode::Fail;
    }

    // Layer 0 = the path, as its Style paints it. Layer 4 = editor guide, drawn only where the panel can be edited: the points and handles while editing.
    ReturnCode renderLayer(gmpi::drawing::api::IDeviceContext* drawingContext, int32_t layer) override
    {
        if (layer != 0 && layer != 4)
            return ReturnCode::NoSupport;

        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        const auto view = toView();
        const auto at = [&view](Point p) { return transformPoint(view, p); };

        if (layer == 0)
        {
            if (nodes.empty())
                return ReturnCode::Ok;

            auto path = outline(g.getFactory(), [](Point p) { return p; });
            auto* style = pinStyle.value.get();
            const StylePaint paint(style);

            if (glowDirty)
            {
                glow = makeGlow(g.getFactory(), path, style, drawingHost ? drawingHost->getRasterizationScale() : 1.0f);
                glowDirty = false;
            }

            TempTransform tt(g, view);
            glow.draw(g); // behind the shape

            StrokeStyle strokeStyle;
            if (paint.strokes() || (paint.fills() && paint.fill->usesArea()))
                strokeStyle = g.getFactory().createStrokeStyle(static_cast<CapStyle>(paint.cap));

            PaintBrush brush;
            if (paint.fills())
            {
                makePathBrush(brush, g, paint.fill, path, 0.0f, strokeStyle);
                if (brush)
                    g.fillGeometry(path, brush);
            }
            if (paint.strokes())
            {
                brush = {};
                makePathBrush(brush, g, paint.stroke, path, paint.strokeWidth, strokeStyle);
                if (brush)
                    g.drawGeometry(path, brush, paint.strokeWidth, strokeStyle);
            }

            return ReturnCode::Ok;
        }

        if (!editing && !nodes.empty())
            return ReturnCode::Ok;

        auto guide = g.createSolidColorBrush(Colors::Orange);
        auto light = g.createSolidColorBrush(Colors::White);
        auto dark = g.createSolidColorBrush(Color{ 0.1f, 0.1f, 0.1f, 1.0f });

        // our area (all there is to see of an empty path) and, when editing, the path's origin.
        {
            StrokeStyleProperties dotted{};
            dotted.lineCap = CapStyle::Round; // Flat caps don't draw dots on Windows.
            dotted.dashStyle = DashStyle::Dot;

            g.drawRectangle({ bounds.left + 0.5f, bounds.top + 0.5f, bounds.right - 0.5f, bounds.bottom - 0.5f }, guide, 1.0f, g.getFactory().createStrokeStyle(dotted));

            if (editing)
            {
                const auto origin = at({});
                g.drawLine({ origin.x - 4.0f, origin.y }, { origin.x + 4.0f, origin.y }, guide, 1.0f);
                g.drawLine({ origin.x, origin.y - 4.0f }, { origin.x, origin.y + 4.0f }, guide, 1.0f);
            }
        }

        if (!editing || nodes.empty())
            return ReturnCode::Ok;

        auto path = outline(g.getFactory(), at);
        g.drawGeometry(path, guide, 1.0f);

        // points: a figure's first is round, the selected one filled.
        for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
        {
            const auto p = at(nodes[i].pos);
            auto& fill = i == selected ? guide : light;
            if (nodes[i].starts)
            {
                g.fillCircle(p, 4.0f, fill);
                g.drawCircle(p, 4.0f, dark, 1.0f);
            }
            else
            {
                const Rect r{ p.x - 3.5f, p.y - 3.5f, p.x + 3.5f, p.y + 3.5f };
                g.fillRectangle(r, fill);
                g.drawRectangle(r, dark, 1.0f);
            }
        }

        // the selected point's curve handles.
        if (selected >= 0)
        {
            const auto& n = nodes[selected];
            const auto shown = handles(selected);
            for (const auto& [show, handle] : { std::pair{ shown.in, n.in }, std::pair{ shown.out, n.out } })
            {
                if (!show)
                    continue;

                const auto h = at(handle);
                g.drawLine(at(n.pos), h, guide, 1.0f);
                g.fillCircle(h, 3.0f, light);
                g.drawCircle(h, 3.0f, dark, 1.0f);
            }
        }

        return ReturnCode::Ok;
    }

    gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override
    {
        pointer = point;

        if (!designer || 0 == (flags & static_cast<int32_t>(gmpi::api::PointerFlags::FirstButton)))
            return ReturnCode::Unhandled; // a right-click goes on to the context menu

        // a double-click starts and ends editing.
        const bool doubleClick = 0 != (flags & static_cast<int32_t>(gmpi::api::PointerFlags::Double));
        if (!editing)
        {
            if (!doubleClick)
                return ReturnCode::Unhandled; // the host selects us, and drags us about

            setEditing(true);
            return ReturnCode::Handled;
        }

        if (doubleClick)
        {
            if (clickAdded >= 0 && clickAdded < static_cast<int>(nodes.size()))
                deletePoint(clickAdded); // made by the first click of the two: not wanted

            setEditing(false);
            changed();
            gestureDone();
            return ReturnCode::Handled;
        }
        clickAdded = -1;

        const auto view = toView();
        Matrix3x2 toPath;
        if (!tryInvert(view, toPath))
            return ReturnCode::Unhandled;

        const auto p = transformPoint(toPath, point);
        downPoint = point;

        Segment segment{};
        float along{};
        if (const auto handle = handleAt(point, view); handle != Drag::None)
        {
            drag = handle;
            grabOffset = (handle == Drag::In ? nodes[selected].in : nodes[selected].out) - p;
        }
        else if (const int i = pointAt(point, view); i >= 0)
        {
            if (flags & static_cast<int32_t>(gmpi::api::PointerFlags::KeyAlt))
            {
                if (arriving(i, segment) || leaving(i, segment))
                    toggleCurve(segment);
            }
            else if (selected != i && selected >= 0 && nodes[i].starts && selected == figureEnd(i) && !nodes[selected].closes)
            {
                toggleClosed(i); // the pen has come back to where it started
            }

            selected = i;
            drag = Drag::Point;
            grabOffset = nodes[i].pos - p;
        }
        else if (segmentAt(point, view, segment, along))
        {
            insertPoint(segment, along);
            clickAdded = selected;
            drag = Drag::Point;
            grabOffset = nodes[selected].pos - p;
        }
        else
        {
            addPoint(snap(p), 0 != (flags & static_cast<int32_t>(gmpi::api::PointerFlags::KeyShift)));
            clickAdded = selected;
            drag = Drag::NewPoint;
        }

        inputHost->setCapture();
        changed();
        return ReturnCode::Ok;
    }

    gmpi::ReturnCode onPointerMove(gmpi::drawing::Point point, int32_t /*flags*/) override
    {
        pointer = point;

        bool captured{};
        inputHost->getCapture(captured);
        if (!captured || drag == Drag::None || selected < 0)
            return ReturnCode::Unhandled;

        Matrix3x2 toPath;
        if (!tryInvert(toView(), toPath))
            return ReturnCode::Unhandled;

        const auto p = transformPoint(toPath, point);
        auto& n = nodes[selected];

        switch (drag)
        {
        case Drag::Point:
        {
            const auto moved = snap(p + grabOffset) - n.pos;
            n.pos = n.pos + moved;
            n.in = n.in + moved;
            n.out = n.out + moved;
        }
        break;

        case Drag::In:
            n.in = snap(p + grabOffset);
            break;

        case Drag::Out:
            n.out = snap(p + grabOffset);
            break;

        case Drag::NewPoint: // dragging out of a new point pulls a handle from it, and its mirror image
            if (distance(point, downPoint) < 3.0f)
                break;

            n.out = snap(p);
            n.in = { 2.0f * n.pos.x - n.out.x, 2.0f * n.pos.y - n.out.y };
            if (!n.starts && !n.curve)
            {
                n.curve = true;
                auto& before = nodes[selected - 1];
                before.out = lerp(before.pos, n.pos, 1.0f / 3.0f);
            }
            break;

        default:
            break;
        }

        changed();
        return ReturnCode::Ok;
    }

    gmpi::ReturnCode onPointerUp(gmpi::drawing::Point point, int32_t /*flags*/) override
    {
        pointer = point;

        bool captured{};
        inputHost->getCapture(captured);
        if (!captured)
            return ReturnCode::Unhandled;

        inputHost->releaseCapture();
        drag = Drag::None;
        gestureDone();
        return ReturnCode::Ok;
    }

    gmpi::ReturnCode populateContextMenu(gmpi::drawing::Point /*point*/, gmpi::api::IUnknown* contextMenuItemsSink) override
    {
        if (!designer)
            return ReturnCode::Unhandled;

        gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        unknown = contextMenuItemsSink;
        auto sink = unknown.as<gmpi::api::IContextItemSink>();
        if (!sink)
            return ReturnCode::Fail;

        ContextMenuHelper menu(sink.get());
        menu.addSeparator();

        if (!editing)
        {
            menu.addItem("Edit Path", [this](int32_t) { setEditing(true); });
            menu.addItem("Import SVG...", [this](int32_t) { browseForSvg(); });
            return ReturnCode::Ok;
        }

        // 'pointer' because the host's point is not in our coordinates.
        if (const int i = pointAt(pointer, toView()); i >= 0)
        {
            selected = i;
            redraw();

            menu.addItem("Delete Point", [this, i](int32_t) { if (i < static_cast<int>(nodes.size())) { deletePoint(i); changed(); gestureDone(); } });

            if (Segment s; arriving(i, s) || leaving(i, s))
            {
                menu.addItem(nodes[s.to].curve ? "Make Segment a Line" : "Make Segment a Curve",
                    [this, s](int32_t) { if (s.from < static_cast<int>(nodes.size()) && s.to < static_cast<int>(nodes.size())) { toggleCurve(s); changed(); gestureDone(); } });
            }

            if (figureStart(i) != figureEnd(i))
            {
                menu.addItem(nodes[figureEnd(i)].closes ? "Open Path" : "Close Path",
                    [this, i](int32_t) { if (i < static_cast<int>(nodes.size())) { toggleClosed(i); changed(); gestureDone(); } });
            }
        }
        else if (!nodes.empty())
        {
            menu.addItem("Clear Path", [this](int32_t) { nodes.clear(); selected = -1; changed(); gestureDone(); });
        }

        menu.addItem("Import SVG...", [this](int32_t) { browseForSvg(); });
        menu.addItem("Done Editing", [this](int32_t) { setEditing(false); });
        return ReturnCode::Ok;
    }

    int32_t addRef() override
    {
        return PluginEditor::addRef();
    }

    int32_t release() override
    {
        return PluginEditor::release();
    }

    ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
    {
        *returnInterface = {};

        if ((*iid) == gmpi::api::IDrawingLayer::guid)
        {
            *returnInterface = static_cast<gmpi::api::IDrawingLayer*>(this);
            PluginEditor::addRef();
            return ReturnCode::Ok;
        }

        if ((*iid) == synthedit::IDesignerClient::guid)
        {
            *returnInterface = static_cast<synthedit::IDesignerClient*>(this);
            PluginEditor::addRef();
            return ReturnCode::Ok;
        }

        return PluginEditor::queryInterface(iid, returnInterface);
    }
};

namespace
{
auto r70 = gmpi::Register<PathEditor>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PathEditor" name="Vector Path" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI graphicsApi="GmpiGui">
      <Pin name="Path" datatype="string_utf8"/>
      <Pin name="Style" datatype="object:style"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Draws Text on one line, centred, in its Font (else sized to our height: Text Render's look), as its Style paints it.
// Where the host lets us design (synthedit::IDesigner: the editor, panel unlocked) a double-click starts typing into the
// text itself, in its own font, and each change is stored as the Text pin's default. Enter, Tab, a click elsewhere or
// deselecting the module ends it; Esc puts the text back. Until then the text is one object: the host selects and drags us.
class VectorText final : public PluginEditor, public gmpi::api::IDrawingLayer, public synthedit::IDesignerClient, public NumberEditClient
{
    In<std::string>  pinText;
    ObjectIn<IStyle> pinStyle;
    ObjectIn<drawing::api::ITextFormat> pinFont;

    gmpi::shared_ptr<synthedit::IDesigner> designer; // null = display only

    NumberEdit editor;
    std::string text;     // what is shown: the pin's, or what has been typed
    std::string before;   // the text when the editing began, for Esc
    bool editing{};
    bool edited{};        // stored since the editing began
    bool openOnRelease{}; // a double-click starts the editing as the button comes up: a key listener opened mid-press loses the focus to the release

    Rect textBox{};       // where the text is drawn, and what it was measured from
    std::string boxText;
    Rect boxBounds{};

    GlowImage glow;
    bool glowDirty = true;
    std::string glowText;
    Rect glowBounds{};

    Rect textArea() const
    {
        return { bounds.left + 2.0f, bounds.top + 2.0f, bounds.right - 2.0f, bounds.bottom - 2.0f };
    }

    // top-left, on one line: the text is centred by where it is drawn, as the editor centres it.
    TextFormat makeFormat(Factory factory) const
    {
        if (pinFont)
        {
            TextFormat font;
            pinFont.value->queryInterface(&drawing::api::ITextFormat::guid, AccessPtr::put_void(font));
            if (font)
                return font; // drawn in rects wider than the text: it never wraps
        }

        auto format = factory.createTextFormat((std::max)(1.0f, getHeight(textArea())));
        format.setWordWrapping(gmpi::drawing::WordWrapping::NoWrap);
        return format;
    }

    std::string shown() const
    {
        return editing ? editor.unsavedText() : text;
    }

    void updateTextBox(TextFormat& format)
    {
        const auto current = shown();
        if (current == boxText && bounds == boxBounds && !empty(textBox))
            return;

        const auto area = textArea();
        const auto size = format.getTextExtentU(current);
        const float left = 0.5f * (area.left + area.right - size.width);
        const float top = 0.5f * (area.top + area.bottom - size.height);

        textBox = { left, top, left + size.width, top + size.height };
        boxText = current;
        boxBounds = bounds;
    }

    void redraw()
    {
        if (drawingHost)
            drawingHost->invalidateRect(&bounds);
    }

    // Hand the text to the document. notify: the editing is over (one undo step).
    bool store(const std::string& value, bool notify)
    {
        return designer && ReturnCode::Ok == designer->setPinDefault(pinText.id, static_cast<int32_t>(value.size()), reinterpret_cast<const uint8_t*>(value.data()), notify);
    }

    void startEditing()
    {
        if (editing || !designer || !dialogHost)
            return;

        before = text;
        edited = false;
        editor.setText(text);
        editing = true;
        editor.show(dialogHost, &bounds);
        redraw();
    }

public:
    VectorText() : editor(*this)
    {
        editor.anyText = true;
        editor.selectionColor = colorFromHex(0x2F7FEDu); // as a text box selects
        editor.selectedTextColor = Colors::White;

        pinText.onUpdate = [this](PinBase*)
            {
                if (editing)
                    return; // ours to say, until the editing ends

                text = pinText.value;
                redraw();
            };
        pinStyle.onUpdate = [this](PinBase*) { glowDirty = true; redraw(); };
        pinFont.onUpdate = [this](PinBase*)
            {
                editor.clearLayout();
                textBox = {};
                glowDirty = true;
                redraw();
            };
    }

    ReturnCode setHost(gmpi::api::IUnknown* phost) override
    {
        designer = nullptr;
        if (phost)
            phost->queryInterface(&synthedit::IDesigner::guid, designer.put_void());

        return PluginEditor::setHost(phost);
    }

    ReturnCode arrange(const gmpi::drawing::Rect* finalRect) override
    {
        if (getHeight(*finalRect) != getHeight(bounds))
            editor.clearLayout(); // the font is sized to our height

        glowDirty = true;
        return PluginEditor::arrange(finalRect);
    }

    // NumberEditClient: what is typed goes to the document as it is typed.
    void repaintText() override
    {
        if (editing)
        {
            if (auto typed = editor.unsavedText(); typed != text && store(typed, false))
            {
                text = std::move(typed);
                edited = true;
            }
        }
        redraw();
    }

    void setEditValue(std::string) override
    {
    }

    void endEditValue() override
    {
        if (!editing)
            return;

        editing = false;

        if (editor.escaped)
            text = before;

        if (edited)
        {
            edited = false;
            store(text, true);
        }
        redraw();
    }

    // IDesignerClient: deselecting us ends the editing.
    gmpi::ReturnCode onSelected(bool isSelected) override
    {
        if (!isSelected)
        {
            openOnRelease = false;
            if (editing)
                editor.hide();
        }
        return ReturnCode::Ok;
    }

    // IDesignerClient: the Text tool just added us.
    gmpi::ReturnCode beginEditing() override
    {
        startEditing();
        return ReturnCode::Ok;
    }

    gmpi::ReturnCode onResized(float, float, float, float) override { return ReturnCode::Ok; }

    // Editing, anywhere in our area. Otherwise only the text itself, or all of our area while there is none to click on.
    ReturnCode hitTest(gmpi::drawing::Point point, int32_t /*flags*/) override
    {
        if (!designer)
            return ReturnCode::Fail;

        if (editing || text.empty())
            return ReturnCode::Ok;

        if (drawingHost)
        {
            gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
            drawingHost->getDrawingFactory(unknown.put());
            Factory factory;
            if (unknown && ReturnCode::Ok == unknown->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory)))
            {
                auto format = makeFormat(factory);
                updateTextBox(format);
            }
        }

        return pointInRect(point, inflateRect(textBox, 2.0f)) ? ReturnCode::Ok : ReturnCode::Fail;
    }

    // Layer 0 = the text. Layer 4 = editor guide, drawn only where the panel can be edited: our area, while editing or empty.
    ReturnCode renderLayer(gmpi::drawing::api::IDeviceContext* drawingContext, int32_t layer) override
    {
        if (layer != 0 && layer != 4)
            return ReturnCode::NoSupport;

        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        if (layer == 4)
        {
            if (editing || text.empty())
            {
                StrokeStyleProperties dotted{};
                dotted.lineCap = CapStyle::Round; // Flat caps don't draw dots on Windows.
                dotted.dashStyle = DashStyle::Dot;

                auto guide = g.createSolidColorBrush(Colors::Orange);
                g.drawRectangle({ bounds.left + 0.5f, bounds.top + 0.5f, bounds.right - 0.5f, bounds.bottom - 0.5f }, guide, 1.0f, g.getFactory().createStrokeStyle(dotted));
            }
            return ReturnCode::Ok;
        }

        auto format = makeFormat(g.getFactory());
        updateTextBox(format);

        const auto current = shown();
        auto* style = pinStyle.value.get();
        const auto textColor = colorOf(textPaint(style));
        const Rect drawRect{ textBox.left, textBox.top, textBox.right + 4.0f, textBox.bottom + 4.0f }; // room for the last glyph

        if (glowDirty || current != glowText || bounds != glowBounds)
        {
            glow = {};
            float radius{};
            if (style && ReturnCode::Ok == style->getGlowRadius(&radius) && radius > 0.0f && textColor.a > 0.0f && !current.empty())
            {
                glow = makeGlowImage(g.getFactory(), textBox, radius, glowTint(style, textColor), drawingHost ? drawingHost->getRasterizationScale() : 1.0f,
                    [&](Graphics& mask, const IHasBrush& brush) { mask.drawTextU(current, format, drawRect, brush); });
            }
            glowText = current;
            glowBounds = bounds;
            glowDirty = false;
        }
        glow.draw(g); // behind the text

        if (editing)
        {
            // the editor draws the text, its selection and its cursor, centred as we centre it.
            const auto area = textArea();
            editor.render(g, format, Rect{ area.left - 10000.0f, area.top, area.right + 10000.0f, area.bottom }, textColor);
        }
        else if (PaintBrush brush(g, textPaint(style), textBox); brush)
        {
            g.drawTextU(current, format, drawRect, brush);
        }

        return ReturnCode::Ok;
    }

    gmpi::ReturnCode onPointerDown(gmpi::drawing::Point point, int32_t flags) override
    {
        if (!designer || 0 == (flags & static_cast<int32_t>(gmpi::api::PointerFlags::FirstButton)))
            return ReturnCode::Unhandled; // a right-click goes on to the context menu

        if (editing)
        {
            inputHost->setCapture();
            editor.moveCursorToX(point.x); // a click in the text places the cursor
            return ReturnCode::Handled;
        }

        if (0 == (flags & static_cast<int32_t>(gmpi::api::PointerFlags::Double)))
            return ReturnCode::Unhandled; // the host selects us, and drags us about

        openOnRelease = true;
        inputHost->setCapture();
        return ReturnCode::Handled;
    }

    gmpi::ReturnCode onPointerUp(gmpi::drawing::Point /*point*/, int32_t /*flags*/) override
    {
        bool captured{};
        inputHost->getCapture(captured);
        if (!captured)
            return ReturnCode::Unhandled;

        inputHost->releaseCapture();

        if (openOnRelease)
        {
            openOnRelease = false;
            startEditing();
        }
        return ReturnCode::Handled;
    }

    gmpi::ReturnCode populateContextMenu(gmpi::drawing::Point /*point*/, gmpi::api::IUnknown* contextMenuItemsSink) override
    {
        if (!designer || editing)
            return ReturnCode::Unhandled;

        gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
        unknown = contextMenuItemsSink;
        auto sink = unknown.as<gmpi::api::IContextItemSink>();
        if (!sink)
            return ReturnCode::Fail;

        ContextMenuHelper menu(sink.get());
        menu.addSeparator();
        menu.addItem("Edit Text", [this](int32_t) { startEditing(); });
        return ReturnCode::Ok;
    }

    int32_t addRef() override
    {
        return PluginEditor::addRef();
    }

    int32_t release() override
    {
        return PluginEditor::release();
    }

    ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
    {
        *returnInterface = {};

        if ((*iid) == gmpi::api::IDrawingLayer::guid)
        {
            *returnInterface = static_cast<gmpi::api::IDrawingLayer*>(this);
            PluginEditor::addRef();
            return ReturnCode::Ok;
        }

        if ((*iid) == synthedit::IDesignerClient::guid)
        {
            *returnInterface = static_cast<synthedit::IDesignerClient*>(this);
            PluginEditor::addRef();
            return ReturnCode::Ok;
        }

        return PluginEditor::queryInterface(iid, returnInterface);
    }
};

namespace
{
auto r71 = gmpi::Register<VectorText>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: VectorText" name="Text" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI graphicsApi="GmpiGui">
      <Pin name="Text" datatype="string_utf8"/>
      <Pin name="Style" datatype="object:style"/>
      <Pin name="Font" datatype="object:font"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// ============================================================================================
// Instancing proof-of-concept: one template geometry drawn N times under a LIST of transforms.
// Mirrors Houdini Copy-to-Points / Unreal ISM / TouchDesigner Geometry COMP: repetition lives
// in the DATA (a transform list on one wire), not in duplicated nodes/wires.
// ============================================================================================

// A list of transforms carried on one 'object:transformlist' wire. Reference counted.
struct DECLSPEC_NOVTABLE ITransformList : gmpi::api::IUnknown
{
    virtual int32_t getCount() = 0;
    virtual gmpi::ReturnCode getTransform(int32_t index, gmpi::drawing::Matrix3x2* returnTransform) = 0;

    // {55CECBC5-88D6-48CB-83A4-DD42814BD8D3}
    inline static const gmpi::api::Guid guid =
    { 0x55cecbc5, 0x88d6, 0x48cb, { 0x83, 0xa4, 0xdd, 0x42, 0x81, 0x4b, 0xd8, 0xd3 } };
};

struct TransformListObject final : public ITransformList
{
    std::vector<gmpi::drawing::Matrix3x2> transforms;

    int32_t getCount() override { return static_cast<int32_t>(transforms.size()); }
    gmpi::ReturnCode getTransform(int32_t index, gmpi::drawing::Matrix3x2* out) override
    {
        if (index < 0 || index >= static_cast<int32_t>(transforms.size()))
            return gmpi::ReturnCode::Fail;
        *out = transforms[index];
        return gmpi::ReturnCode::Ok;
    }

    GMPI_QUERYINTERFACE_METHOD(ITransformList);
    GMPI_REFCOUNT
};

// Generates N translation transforms evenly spaced around a ring - the "spawn 100 points"
// half: one module emits the whole collection on a single wire.
struct RingOfTransforms final : public PluginEditorNoGui
{
    In<int32_t> pinCount;
    In<float>   pinRadius;
    ObjectOut<ITransformList> pinTransforms;

    ReturnCode process() override
    {
        if (!pinTransforms)
            pinTransforms.value.attach(new TransformListObject());

        // Lay the ring out around the origin (0,0); the renderer centres its own frame, so we
        // don't need to know the target widget's size or position. This generator only places
        // points - compose a Scale/Rotate onto the whole list downstream with Transform Each.
        auto* list = static_cast<TransformListObject*>(pinTransforms.value.get());
        const int n = (std::max)(0, pinCount.value);
        list->transforms.resize(n);
        for (int i = 0; i < n; ++i)
        {
            const float angle = static_cast<float>(i) / static_cast<float>((std::max)(1, n)) * 2.0f * static_cast<float>(M_PI);
            list->transforms[i] = makeTranslation(pinRadius.value * cosf(angle), pinRadius.value * sinf(angle));
        }

        pinTransforms.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r31 = gmpi::Register<RingOfTransforms>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RingOfTransforms" name="Ring of Transforms" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Count" datatype="int" default="12"/>
      <Pin name="Radius" datatype="float" default="40"/>
      <Pin name="Transforms" datatype="object:transformlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// ============================================================================================
// Generic layout spine. RingOfTransforms is a convenience preset; the same ring (or a line,
// spiral, ...) can be built from these primitives, with both repetition AND per-element variation
// living in the data (cf. Houdini point attributes / Blender fields). A 'number list' carries one
// scalar per element; per-element math maps a function over the whole list; an assembler turns
// coordinate lists into transforms. Angles are in TURNS (1 turn = full circle).
// ============================================================================================

// A list of scalars carried on one 'object:numberlist' wire (a per-element attribute).
struct DECLSPEC_NOVTABLE INumberList : gmpi::api::IUnknown
{
    virtual int32_t getCount() = 0;
    virtual gmpi::ReturnCode getValue(int32_t index, float* returnValue) = 0;

    // {EDA1B70A-9592-4B8E-B712-B3CD49561F6B}
    inline static const gmpi::api::Guid guid =
    { 0xeda1b70a, 0x9592, 0x4b8e, { 0xb7, 0x12, 0xb3, 0xcd, 0x49, 0x56, 0x1f, 0x6b } };
};

struct NumberListObject final : public INumberList
{
    std::vector<float> values;

    int32_t getCount() override { return static_cast<int32_t>(values.size()); }
    gmpi::ReturnCode getValue(int32_t index, float* out) override
    {
        if (index < 0 || index >= static_cast<int32_t>(values.size()))
            return gmpi::ReturnCode::Fail;
        *out = values[index];
        return gmpi::ReturnCode::Ok;
    }

    GMPI_QUERYINTERFACE_METHOD(INumberList);
    GMPI_REFCOUNT
};

// Spawn N numbers spread from Start to End (End exclusive, so a full-turn ring closes cleanly):
//   value[i] = Start + (End - Start) * i / Count.   This is the "make N elements" primitive.
struct Series final : public PluginEditorNoGui
{
    In<int32_t> pinCount;
    In<float>   pinStart;
    In<float>   pinEnd;
    ObjectOut<INumberList> pinOut;

    ReturnCode process() override
    {
        if (!pinOut)
            pinOut.value.attach(new NumberListObject());

        auto* out = static_cast<NumberListObject*>(pinOut.value.get());
        const int n = (std::max)(0, pinCount.value);
        out->values.resize(n);
        for (int i = 0; i < n; ++i)
            out->values[i] = pinStart.value + (pinEnd.value - pinStart.value) * (static_cast<float>(i) / static_cast<float>((std::max)(1, n)));

        pinOut.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r34 = gmpi::Register<Series>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Series" name="Series" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Count" datatype="int" default="12"/>
      <Pin name="Start" datatype="float" default="0"/>
      <Pin name="End" datatype="float" default="1"/>
      <Pin name="Numbers" datatype="object:numberlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Per-element math: maps one function over every value in a number list (cf. Houdini wrangle /
// Blender field). K is the operand for Multiply/Add; Cos/Sin take their input in TURNS.
struct NumberMath final : public PluginEditorNoGui
{
    In<int32_t> pinOp;        // 0=Multiply, 1=Add, 2=Cos, 3=Sin
    In<float>   pinK;
    ObjectIn<INumberList>  pinIn;
    ObjectOut<INumberList> pinOut;

    ReturnCode process() override
    {
        if (!pinOut)
            pinOut.value.attach(new NumberListObject());

        auto* out = static_cast<NumberListObject*>(pinOut.value.get());
        if (auto* in = pinIn.value.get())
        {
            const int n = in->getCount();
            const float k = pinK.value;
            const float turns = 2.0f * static_cast<float>(M_PI);
            out->values.resize(n);
            for (int i = 0; i < n; ++i)
            {
                float v{};
                in->getValue(i, &v);
                switch (pinOp.value)
                {
                default:
                case 0: v = v * k;            break;
                case 1: v = v + k;            break;
                case 2: v = cosf(v * turns);  break;
                case 3: v = sinf(v * turns);  break;
                }
                out->values[i] = v;
            }
        }
        else
        {
            out->values.clear();
        }

        pinOut.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r35 = gmpi::Register<NumberMath>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: NumberMath" name="Number Math" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Op" datatype="enum" default="0" metadata="Multiply,Add,Cos (turns),Sin (turns)"/>
      <Pin name="K" datatype="float" default="1"/>
      <Pin name="Numbers" datatype="object:numberlist"/>
      <Pin name="Numbers" datatype="object:numberlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Assemble a transform list from coordinate lists: transform[i] = translate(X[i], Y[i]).
// A missing/short list contributes 0 for that axis (so X-only gives a line along X).
struct TranslateXY final : public PluginEditorNoGui
{
    ObjectIn<INumberList>     pinX;
    ObjectIn<INumberList>     pinY;
    ObjectOut<ITransformList> pinOut;

    ReturnCode process() override
    {
        if (!pinOut)
            pinOut.value.attach(new TransformListObject());

        auto* out = static_cast<TransformListObject*>(pinOut.value.get());
        auto* xs = pinX.value.get();
        auto* ys = pinY.value.get();
        const int nx = xs ? xs->getCount() : 0;
        const int ny = ys ? ys->getCount() : 0;
        const int n = (std::max)(nx, ny);
        out->transforms.resize(n);
        for (int i = 0; i < n; ++i)
        {
            float x{}, y{};
            if (i < nx) xs->getValue(i, &x);
            if (i < ny) ys->getValue(i, &y);
            out->transforms[i] = makeTranslation(x, y);
        }

        pinOut.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r36 = gmpi::Register<TranslateXY>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TranslateXY" name="Translate XY" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="X" datatype="object:numberlist"/>
      <Pin name="Y" datatype="object:numberlist"/>
      <Pin name="Transforms" datatype="object:transformlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Composes one transform onto every element of a transform list - the dataflow "map over the
// collection" operation (cf. a Grasshopper component / Houdini wrangle). out[i] = Transform * In[i],
// i.e. Transform is applied to the template first, then each item's own placement. This is how you
// scale a unit template, rotate/offset the whole field, etc. WITHOUT baking it into the generator.
// Transform defaults to identity, so an unconnected node passes the list through unchanged.
struct TransformEach final : public PluginEditorNoGui
{
    In<gmpi::drawing::Matrix3x2> pinTransform;
    ObjectIn<ITransformList>      pinIn;
    ObjectOut<ITransformList>     pinOut;

    ReturnCode process() override
    {
        if (!pinOut)
            pinOut.value.attach(new TransformListObject());

        auto* out = static_cast<TransformListObject*>(pinOut.value.get());
        if (auto* in = pinIn.value.get())
        {
            const int n = in->getCount();
            out->transforms.resize(n);
            for (int i = 0; i < n; ++i)
            {
                gmpi::drawing::Matrix3x2 t;
                in->getTransform(i, &t);
                out->transforms[i] = pinTransform.value * t;
            }
        }
        else
        {
            out->transforms.clear();
        }

        pinOut.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r33 = gmpi::Register<TransformEach>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TransformEach" name="Transform Each" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Transform" datatype="struct:transform"/>
      <Pin name="Transforms" datatype="object:transformlist"/>
      <Pin name="Transforms" datatype="object:transformlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// ---- Per-element (per-instance) variation ---------------------------------------------------
// Assemble per-instance SCALE transforms from number lists, then compose them element-wise onto
// the placement list. This is how a number list drives a different size for every instance (cf.
// Houdini's pscale attribute / Blender capturing a field). Y unconnected = uniform scale.
struct ScaleXY final : public PluginEditorNoGui
{
    ObjectIn<INumberList>     pinX;
    ObjectIn<INumberList>     pinY;
    ObjectOut<ITransformList> pinOut;

    ReturnCode process() override
    {
        if (!pinOut)
            pinOut.value.attach(new TransformListObject());

        auto* out = static_cast<TransformListObject*>(pinOut.value.get());
        auto* xs = pinX.value.get();
        auto* ys = pinY.value.get();
        const int nx = xs ? xs->getCount() : 0;
        const int ny = ys ? ys->getCount() : 0;
        const int n = (std::max)(nx, ny);
        out->transforms.resize(n);
        for (int i = 0; i < n; ++i)
        {
            float x = 1.0f, y = 1.0f;
            if (i < nx) xs->getValue(i, &x);
            if (ny > 0) { if (i < ny) ys->getValue(i, &y); }  // Y connected: use it
            else        { y = x; }                            // Y unconnected: uniform scale
            out->transforms[i] = makeScale(x, y);
        }

        pinOut.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r37 = gmpi::Register<ScaleXY>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: ScaleXY" name="Scale XY" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="X" datatype="object:numberlist"/>
      <Pin name="Y" datatype="object:numberlist"/>
      <Pin name="Transforms" datatype="object:transformlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Compose two transform lists element-wise: out[i] = A[i] * B[i] (apply A then B). The list
// version of CombineTransforms - e.g. CombineEach(per-instance scales, placements) gives each
// instance its own size at its own position. Counts that differ are truncated to the shorter.
struct CombineEach final : public PluginEditorNoGui
{
    ObjectIn<ITransformList>  pinA;
    ObjectIn<ITransformList>  pinB;
    ObjectOut<ITransformList> pinOut;

    ReturnCode process() override
    {
        if (!pinOut)
            pinOut.value.attach(new TransformListObject());

        auto* out = static_cast<TransformListObject*>(pinOut.value.get());
        auto* a = pinA.value.get();
        auto* b = pinB.value.get();
        const int na = a ? a->getCount() : 0;
        const int nb = b ? b->getCount() : 0;
        const int n = (std::min)(na, nb);
        out->transforms.resize(n);
        for (int i = 0; i < n; ++i)
        {
            gmpi::drawing::Matrix3x2 ta, tb;
            a->getTransform(i, &ta);
            b->getTransform(i, &tb);
            out->transforms[i] = ta * tb;
        }

        pinOut.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r38 = gmpi::Register<CombineEach>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: CombineEach" name="Combine Each" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="A" datatype="object:transformlist"/>
      <Pin name="B" datatype="object:transformlist"/>
      <Pin name="A x B" datatype="object:transformlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Draws one template geometry once per transform in the list - the instancing renderer.
// Author the look once (template + style); the transform list drives how many copies appear.
struct RenderInstances final : public PluginEditor
{
    ObjectIn<drawing::api::IPathGeometry> pinTemplate;
    ObjectIn<ITransformList>              pinTransforms;
    ObjectIn<IStyle>                      pinStyle;

    GlowImage glow; // of the template, drawn under every instance
    bool glowDirty = true;

    RenderInstances()
    {
        auto invalidate = [this](PinBase*) { glowDirty = true; if (drawingHost) drawingHost->invalidateRect({}); };
        pinTemplate.onUpdate = invalidate;
        pinTransforms.onUpdate = invalidate;
        pinStyle.onUpdate = invalidate;
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        if (!pinTemplate || !pinTransforms)
            return ReturnCode::Ok;

        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        // wrap the template geometry.
        PathGeometry geometry;
        if (ReturnCode::Ok != pinTemplate.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return ReturnCode::Fail;

        // resolve the style (default white 1px stroke, no fill).
        const StylePaint paint(pinStyle.value.get());
        const float strokeWidth = paint.strokeWidth;

        // brushes/stroke-style are transform-independent, so create once and reuse for every instance.
        auto strokeStyle = g.getFactory().createStrokeStyle(static_cast<CapStyle>(paint.cap));
        PaintBrush fillBrush, strokeBrush;
        if (paint.fills())
            makePathBrush(fillBrush, g, paint.fill, geometry, 0.0f, strokeStyle);
        if (paint.strokes())
            makePathBrush(strokeBrush, g, paint.stroke, geometry, strokeWidth, strokeStyle);

        auto* list = pinTransforms.value.get();

        // Put the origin at the widget's centre, so upstream generators can lay instances out
        // around (0,0) without knowing the widget's size or position.
        const auto originalTransform = g.getTransform();
        const auto base = makeTranslation(getWidth(bounds) * 0.5f, getHeight(bounds) * 0.5f) * originalTransform;

        const int count = list->getCount();

        if (glowDirty)
        {
            glow = makeGlow(g.getFactory(), geometry, pinStyle.value.get(), drawingHost ? drawingHost->getRasterizationScale() : 1.0f);
            glowDirty = false;
        }
        if (glow.bitmap) // every glow first, so none lands on top of a neighbouring shape.
        {
            for (int i = 0; i < count; ++i)
            {
                gmpi::drawing::Matrix3x2 t;
                if (ReturnCode::Ok != list->getTransform(i, &t))
                    continue;

                g.setTransform(t * base);
                glow.draw(g);
            }
        }

        for (int i = 0; i < count; ++i)
        {
            gmpi::drawing::Matrix3x2 t;
            if (ReturnCode::Ok != list->getTransform(i, &t))
                continue;

            g.setTransform(t * base);  // place this instance, relative to the widget centre.

            if (fillBrush)
                g.fillGeometry(geometry, fillBrush);
            if (strokeBrush)
                g.drawGeometry(geometry, strokeBrush, strokeWidth, strokeStyle);
        }
        g.setTransform(originalTransform);

        return ReturnCode::Ok;
    }
};

namespace
{
auto r32 = gmpi::Register<RenderInstances>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RenderInstances" name="Render Instances" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Path" datatype="object:path"/>
      <Pin name="Transforms" datatype="object:transformlist"/>
      <Pin name="Style" datatype="object:style"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// ============================================================================================
// Per-instance GEOMETRY: a list of paths, one per instance. This is how you vary RADIUS with a
// CONSTANT stroke width - each circle is built at its own real radius (size in the geometry, not
// a render scale) and drawn at 1:1, so the stroke isn't scaled. (cf. Houdini copying a different
// piece per point.) Contrast RenderInstances, where one template is scaled per instance and the
// stroke scales with it.
// ============================================================================================

// A list of path geometries carried on one 'object:pathlist' wire.
struct DECLSPEC_NOVTABLE IPathList : gmpi::api::IUnknown
{
    virtual int32_t getCount() = 0;
    // Returns a BORROWED pointer (the list owns it; valid while you hold the list).
    virtual gmpi::ReturnCode getPath(int32_t index, drawing::api::IPathGeometry** returnPath) = 0;

    // {80415BF2-B842-480A-ADB4-33D6CCA40DD3}
    inline static const gmpi::api::Guid guid =
    { 0x80415bf2, 0xb842, 0x480a, { 0xad, 0xb4, 0x33, 0xd6, 0xcc, 0xa4, 0x0d, 0xd3 } };
};

struct PathListObject final : public IPathList
{
    std::vector<gmpi::drawing::PathGeometry> paths;

    int32_t getCount() override { return static_cast<int32_t>(paths.size()); }
    gmpi::ReturnCode getPath(int32_t index, drawing::api::IPathGeometry** out) override
    {
        if (index < 0 || index >= static_cast<int32_t>(paths.size()))
        {
            *out = nullptr;
            return gmpi::ReturnCode::Fail;
        }
        *out = AccessPtr::get(paths[index]); // borrowed
        return gmpi::ReturnCode::Ok;
    }

    GMPI_QUERYINTERFACE_METHOD(IPathList);
    GMPI_REFCOUNT
};

// Build one circle geometry per radius in the list, each at its ACTUAL radius (centred on the
// origin). Pair with placement-only transforms + RenderEach for constant stroke width.
struct Circles final : public GraphicsProcessor
{
    ObjectIn<INumberList> pinRadii;
    ObjectOut<IPathList>  pinPaths;

    ReturnCode process() override
    {
        if (!pinPaths)
            pinPaths.value.attach(new PathListObject());

        auto* out = static_cast<PathListObject*>(pinPaths.value.get());
        out->paths.clear();

        if (auto* radii = pinRadii.value.get())
        {
            const int n = radii->getCount();
            out->paths.reserve(n);
            constexpr float pi = static_cast<float>(M_PI);
            for (int i = 0; i < n; ++i)
            {
                float radius = 1.0f;
                radii->getValue(i, &radius);

                auto geom = drawingFactory.createPathGeometry();
                auto sink = geom.open();
                sink.beginFigure({ 0.0f, -radius }, drawing::FigureBegin::Filled);
                sink.addArc({ { 0.0f,  radius }, { radius, radius }, pi, SweepDirection::Clockwise, ArcSize::Small });
                sink.addArc({ { 0.0f, -radius }, { radius, radius }, pi, SweepDirection::Clockwise, ArcSize::Small });
                sink.endFigure(FigureEnd::Closed);
                sink.close();

                out->paths.push_back(std::move(geom));
            }
        }

        pinPaths.send();
        return ReturnCode::Ok;
    }
};

namespace
{
auto r39 = gmpi::Register<Circles>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Circles" name="Circles" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Radius" datatype="object:numberlist"/>
      <Pin name="Paths" datatype="object:pathlist" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Draws a LIST of geometries, one per transform (zipped): path[i] at transform[i]. Because each
// geometry already carries its real size and the transform is placement-only, the stroke width is
// drawn at 1:1 - the same in pixels for every instance regardless of its radius.
struct RenderEach final : public PluginEditor
{
    ObjectIn<IPathList>      pinPaths;
    ObjectIn<ITransformList> pinTransforms;
    ObjectIn<IStyle>         pinStyle;

    std::vector<GlowImage> glows; // one per path
    bool glowDirty = true;

    RenderEach()
    {
        auto invalidate = [this](PinBase*) { glowDirty = true; if (drawingHost) drawingHost->invalidateRect({}); };
        pinPaths.onUpdate = invalidate;
        pinTransforms.onUpdate = invalidate;
        pinStyle.onUpdate = invalidate;
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        if (!pinPaths || !pinTransforms)
            return ReturnCode::Ok;

        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        auto* paths = pinPaths.value.get();
        auto* xforms = pinTransforms.value.get();

        const StylePaint paint(pinStyle.value.get());
        const float strokeWidth = paint.strokeWidth;


        auto strokeStyle = g.getFactory().createStrokeStyle(static_cast<CapStyle>(paint.cap));
        PaintBrush fillBrush, strokeBrush; // remade per path only when laid over the shape (a gradient)

		const auto originalTransform = g.getTransform();
        const auto base = makeTranslation(getWidth(bounds) * 0.5f, getHeight(bounds) * 0.5f) * originalTransform;
        const int n = (std::min)(paths->getCount(), xforms->getCount());

        if (glowDirty)
        {
            const float scale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
            glows.assign(n, {});
            for (int i = 0; i < n; ++i)
            {
                drawing::api::IPathGeometry* raw{};
                if (ReturnCode::Ok != paths->getPath(i, &raw) || !raw)
                    continue;

                PathGeometry geometry;
                raw->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry));
                glows[i] = makeGlow(g.getFactory(), geometry, pinStyle.value.get(), scale);
            }
            glowDirty = false;
        }

        // every glow first, so none lands on top of a neighbouring shape.
        for (int i = 0; i < (std::min)(n, static_cast<int>(glows.size())); ++i)
        {
            if (!glows[i].bitmap)
                continue;

            gmpi::drawing::Matrix3x2 t;
            xforms->getTransform(i, &t);
            g.setTransform(t * base);
            glows[i].draw(g);
        }

        for (int i = 0; i < n; ++i)
        {
            drawing::api::IPathGeometry* raw{};
            if (ReturnCode::Ok != paths->getPath(i, &raw) || !raw)
                continue;

            PathGeometry geometry;
            raw->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry));

            gmpi::drawing::Matrix3x2 t;
            xforms->getTransform(i, &t);
            g.setTransform(t * base); // placement only -> stroke width stays at 1:1 (constant)

            if (paint.fills())
            {
                makePathBrush(fillBrush, g, paint.fill, geometry, 0.0f, strokeStyle);
                if (fillBrush)
                    g.fillGeometry(geometry, fillBrush);
            }
            if (paint.strokes())
            {
                makePathBrush(strokeBrush, g, paint.stroke, geometry, strokeWidth, strokeStyle);
                if (strokeBrush)
                    g.drawGeometry(geometry, strokeBrush, strokeWidth, strokeStyle);
            }
        }
        g.setTransform(originalTransform);

        return ReturnCode::Ok;
    }
};

namespace
{
auto r40 = gmpi::Register<RenderEach>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RenderEach" name="Render Each" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Paths" datatype="object:pathlist"/>
      <Pin name="Transforms" datatype="object:transformlist"/>
      <Pin name="Style" datatype="object:style"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct Render2Bitmap final : public GraphicsProcessor
{
    ObjectIn<drawing::api::IPathGeometry>  pinInput;
    ObjectOut<drawing::api::IBitmap>       pinOutput;

    Bitmap bitmap;

    ReturnCode process() override
    {
        if (!pinInput)
            return ReturnCode::Ok;

        // wrap the incoming interface so we can draw it.
        PathGeometry geometry;
        if (ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return ReturnCode::Fail;
        {
            const SizeU size{ 100, 100 };// getWidth(bounds), getHeight(bounds)}; size is zero on first process.
            const int32_t flags = (int32_t)BitmapRenderTargetFlags::Mask;

            // get factory.
            Factory factory;
            {
                gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
                drawingHost->getDrawingFactory(unknown.put());
                unknown->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory));
            }

            // create a bitmap render target on CPU.
            auto g2 = factory.createCpuRenderTarget(size, flags);

            g2.beginDraw();

            auto brush = g2.createSolidColorBrush(Colors::White);
            auto strokeStyle = factory.createStrokeStyle(CapStyle::Flat);

            g2.drawGeometry(geometry, brush);

            g2.endDraw();

            bitmap = g2.getBitmap();
        }

        pinOutput = AccessPtr::get(bitmap);

        return ReturnCode::Ok;
    }
};

namespace
{
auto r19 = gmpi::Register<Render2Bitmap>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Render2Bitmap" name="Render2Bitmap" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Path" datatype="object:path"/>
      <Pin name="Bitmap" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// coverage 0-255 of one pixel, or -1 for a pixel format it doesn't know.
static int pixelCoverage(int32_t format, const uint8_t* pixel)
{
    using Pixels = drawing::api::IBitmapPixels;
    const auto toByte = [](float a) { return static_cast<int>(std::clamp(a, 0.0f, 1.0f) * 255.0f + 0.5f); };

    switch (format)
    {
    case Pixels::Alpha_8i:
        return pixel[0];

    case Pixels::BGRA_sRGB_8i:
    case Pixels::RGBA_sRGB_8i:
        return pixel[3];

    case Pixels::RGBA_16i:
    {
        uint16_t a;
        std::memcpy(&a, pixel + 6, sizeof(a));
        return a >> 8;
    }

    case Pixels::RGBA_16f:
    {
        uint16_t a;
        std::memcpy(&a, pixel + 6, sizeof(a));
        return toByte(drawing::detail::halfToFloat(a));
    }

    case Pixels::RGBA_32f:
    {
        float a;
        std::memcpy(&a, pixel + 12, sizeof(a));
        return toByte(a);
    }
    }
    return -1;
}

// the bitmap's pixel format, or 0 if its pixels can't be read (e.g. it's on the GPU).
static int32_t pixelFormatOf(drawing::api::IBitmap* bitmap)
{
    gmpi::shared_ptr<drawing::api::IBitmapPixels> pixels;
    int32_t format{};
    if (bitmap && ReturnCode::Ok == bitmap->lockPixels(pixels.put(), (int32_t)drawing::BitmapLockFlags::Read) && pixels)
        pixels->getPixelFormat(&format);
    return format;
}

// A mask (or any image's alpha channel) as a tinted 32-bit sRGB bitmap. Empty for a format it doesn't know.
static Bitmap maskToBitmap(Factory& factory, Bitmap& input, drawing::Color tint)
{
    const auto size = input.getSize();
    auto src = input.lockPixels();
    const auto format = src.getPixelFormat();
    if (pixelCoverage(format, src.getAddress()) < 0)
        return {};

    auto output = factory.createImage(size, (int32_t)drawing::BitmapRenderTargetFlags::SRGBPixels | (int32_t)drawing::BitmapRenderTargetFlags::CpuReadable);
    {
        auto dst = output.lockPixels(drawing::BitmapLockFlags::Write);
        if (dst.getBytesPerPixel() != 4)
            return {};

        // rows may be padded, so step by each bitmap's own stride.
        const auto srcStride = src.getBytesPerRow();
        const auto srcPixelSize = src.getBytesPerPixel();
        const auto dstStride = dst.getBytesPerRow();
        const float tintf[3] = { tint.r, tint.g, tint.b };
        constexpr float inv255 = 1.0f / 255.0f;

        for (uint32_t y = 0; y < size.height; ++y)
        {
            const uint8_t* srcRow = src.getAddress() + static_cast<size_t>(y) * srcStride;
            uint8_t* dstRow = dst.getAddress() + static_cast<size_t>(y) * dstStride;

            for (uint32_t x = 0; x < size.width; ++x)
            {
                const int alpha = pixelCoverage(format, srcRow + x * srcPixelSize);
                uint8_t* pixel = dstRow + x * 4;

                if (alpha == 0)
                {
                    pixel[0] = pixel[1] = pixel[2] = pixel[3] = 0;
                    continue;
                }

                // pre-multiply in linear space, then back to sRGB.
                const float alphaNorm = alpha * inv255;
                for (int j = 0; j < 3; ++j)
                    pixel[j] = drawing::linearPixelToSRGB(tintf[j] * alphaNorm);
                pixel[3] = static_cast<uint8_t>(alpha);
            }
        }
    }
    return output;
}

struct RenderBitmap final : public PluginEditor
{
    ObjectIn<drawing::api::IBitmap> pinInput;
    In<float> pinOffsetX; // DIPs; shifts the bitmap from centre (e.g. a neumorphic drop-shadow offset)
    In<float> pinOffsetY;

    Bitmap maskAsImage; // an 8-bit input, converted to 32-bit (white) for drawing.

    ReturnCode process() override
    {
        maskAsImage = {};
        if (pixelFormatOf(pinInput.value.get()) == drawing::api::IBitmapPixels::Alpha_8i)
        {
            Bitmap mask;
            pinInput.value->queryInterface(&drawing::api::IBitmap::guid, AccessPtr::put_void(mask));

            Factory factory;
            {
                gmpi::shared_ptr<gmpi::api::IUnknown> unknown;
                drawingHost->getDrawingFactory(unknown.put());
                unknown->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory));
            }
            maskAsImage = maskToBitmap(factory, mask, Colors::White);
        }

        drawingHost->invalidateRect(&bounds);
        return ReturnCode::Ok;
    }

    ReturnCode render(gmpi::drawing::api::IDeviceContext* drawingContext) override
    {
        if (!pinInput)
            return ReturnCode::Ok;

        Graphics g(drawingContext);
        ClipDrawingToBounds _(g, bounds);

        // wrap the incoming interface so we can draw it.
        Bitmap bitmap = maskAsImage;
        if (!bitmap && ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IBitmap::guid, AccessPtr::put_void(bitmap)))
            return ReturnCode::Fail;

        const auto size = bitmap.getSize();

        // The bitmap is at physical resolution; its DIP footprint is pixels / rasterizationScale.
        // Draw it centred on the widget so it aligns with other origin-centred layers.
        const float scale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
        const float halfW = 0.5f * size.width / scale;
        const float halfH = 0.5f * size.height / scale;

        TempTransform tt(g, makeTranslation(getWidth(bounds) * 0.5f, getHeight(bounds) * 0.5f));

        const float ox = pinOffsetX.value;
        const float oy = pinOffsetY.value;
        const Rect dest{ -halfW + ox, -halfH + oy, halfW + ox, halfH + oy };
        const Rect src{ 0, 0, static_cast<float>(size.width), static_cast<float>(size.height) };
        g.drawBitmap(bitmap, dest, src);

        return ReturnCode::Ok;
    }
};

namespace
{
auto r20 = gmpi::Register<RenderBitmap>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RenderBitmap" name="RenderBitmap" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Bitmap" datatype="object:bitmap"/>
      <Pin name="Offset X" datatype="float"/>
      <Pin name="Offset Y" datatype="float"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Soft shadow/glow of a path. Mode picks where the softness falls (glow vs shadow is then just the
// tint - light reads as a glow, dark as a shadow):
//   Glow         - blur the stroked outline (softness straddles the edge)
//   Drop Shadow  - blur the filled shape, unclipped (interior + halo; sits behind an opaque object)
//   Outer Glow   - blur the filled shape, clip to OUTSIDE the edge (halo only, hollow interior)
//   Inner Shadow - blur the shape's INVERSE, clip to INSIDE the edge (soft rim, recessed look)
// The OUTPUT bitmap is full physical resolution (logical * rasterization
// scale) and sized symmetrically about the origin, so a centred RenderBitmap aligns it with the
// (centred) sharp geometry. The expensive blur runs at a reduced (1/ds) resolution and is then
// upsampled into the full-res output; an integer ds keeps the upscale clean. Downsample = off
// forces full-resolution blur.
struct BlurBitmap final : public GraphicsProcessor
{
    ObjectIn<drawing::api::IPathGeometry> pinPath;
    ObjectIn<IStyle>         pinStyle;
    In<float>                pinBlurRadius;   // in DIPs
    In<bool>                 pinDownsample;
    In<int32_t>              pinMode;         // 0 Glow, 1 Drop Shadow, 2 Outer Glow, 3 Inner Shadow
    ObjectOut<drawing::api::IBitmap> pinOutput;

    Bitmap blurredBitmap;

    BlurBitmap()
    {
        pinBlurRadius.value  = 8.0f;
        pinDownsample.value  = true;
    }

    ReturnCode process() override
    {
        if (!pinPath)
            return ReturnCode::Ok;

        PathGeometry geometry;
        if (ReturnCode::Ok != pinPath.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return ReturnCode::Fail;

        Factory factory;
        {
            gmpi::shared_ptr<gmpi::api::IUnknown> u;
            drawingHost->getDrawingFactory(u.put());
            u->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory));
        }

        // resolve the glow from the same Style interface that Render uses: the stroke colour is
        // the glow tint, the stroke width sets how thick the glowed shape is. Default white/4px.
        gmpi::drawing::Color tint = Colors::White;
        float strokeWidthRaw = 4.0f;
        if (auto* style = pinStyle.value.get())
        {
            tint = colorOf(style->getStroke());
            style->getStrokeWidth(&strokeWidthRaw);
        }

        const float scale   = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
        const float strokeW = (std::max)(0.0f, strokeWidthRaw);
        const float blurDip = (std::max)(0.0f, pinBlurRadius.value);

        // Symmetric extent (DIPs) about the origin: geometry is authored centred on the origin,
        // so the bitmap centre == the geometry origin and a centred draw aligns the layers.
        // 0 Glow (blur the stroke), 1 Drop Shadow (fill, unclipped), 2 Outer Glow (fill, clip to
        // outside the edge), 3 Inner Shadow (blur the INVERSE, clip to inside the edge).
        const bool useFill     = pinMode.value != 0; // everything but Glow fills the shape
        const bool innerShadow = pinMode.value == 3; // blur the inverse of the shape
        const bool clipInside  = pinMode.value == 3; // keep only the soft rim inside the edge
        const bool clipOutside = pinMode.value == 2; // keep only the halo outside the edge

        auto strokeStyle = factory.createStrokeStyle(CapStyle::Round);
        // Fill modes measure the plain shape (stroke width 0); glow measures the widened stroke.
        const Rect wb = geometry.getWidenedBounds(useFill ? 0.0f : strokeW, strokeStyle);
        if (!std::isfinite(wb.left) || !std::isfinite(wb.right) || !std::isfinite(wb.top) || !std::isfinite(wb.bottom))
            return ReturnCode::Ok; // empty/degenerate geometry
        float halfDip = 0.0f;
        for (float v : { std::fabs(wb.left), std::fabs(wb.right), std::fabs(wb.top), std::fabs(wb.bottom) })
            halfDip = (std::max)(halfDip, v);
        halfDip += blurDip + 1.0f;               // room for the blur to fade to zero
        const float dipSize = 2.0f * halfDip;

        const int outDim = (std::max)(1, static_cast<int>(dipSize * scale + 0.5f)); // full physical res

        // The smooth blur runs at outDim / ds. Any integer ds keeps the integer upscale clean.
        int ds = 1;
        if (pinDownsample.value)
        {
            constexpr int kMaxBlurDim = 256;
            ds = (std::max)(1, static_cast<int>(std::ceil(static_cast<float>(outDim) / kMaxBlurDim)));
        }
        const int   loDim   = (std::max)(1, outDim / ds);
        const float loScale = static_cast<float>(loDim) / dipSize; // DIP -> blur-buffer pixel

        // render the stroked path into a low-res mask, drawing in DIPs (origin -> buffer centre).
        std::vector<uint8_t> mask(static_cast<size_t>(loDim) * loDim, 0);
        {
            auto rt = factory.createCpuRenderTarget(SizeU{ static_cast<uint32_t>(loDim), static_cast<uint32_t>(loDim) },
                (int32_t)BitmapRenderTargetFlags::Mask | (int32_t)BitmapRenderTargetFlags::CpuReadable);
            rt.beginDraw();
            rt.setTransform(makeTranslation(halfDip, halfDip) * makeScale(loScale));
            auto brush = rt.createSolidColorBrush(Colors::White);
            if (useFill)
                rt.fillGeometry(geometry, brush);   // solid shape (drop shadow / outer glow / inner shadow)
            else
                rt.drawGeometry(geometry, brush, strokeW, strokeStyle); // glow around the outline
            rt.endDraw();

            auto maskBmp = rt.getBitmap();
            auto d = maskBmp.lockPixels();
            const auto stride = d.getBytesPerRow();
            const uint8_t* srcp = d.getAddress();
            for (int y = 0; y < loDim; ++y)
                std::memcpy(&mask[static_cast<size_t>(y) * loDim], srcp + static_cast<size_t>(y) * stride, loDim);
        }

        // Inner shadow: blur the INVERSE of the shape (keep the sharp shape to clip against after).
        // The blurred inverse bleeds inward past the edge; clipping to the shape leaves a soft rim
        // hugging the inside of the outline - a recessed / pressed look.
        std::vector<uint8_t> shape;
        if (clipInside || clipOutside)
            shape = mask;                                  // sharp shape coverage, kept for the clip
        if (innerShadow)
            for (auto& m : mask) m = static_cast<uint8_t>(255 - m); // blur the inverse

        // blur the mask (radius in blur-buffer pixels => blurDip DIPs once upsampled).
        const unsigned blurPx = static_cast<unsigned>((std::max)(1.0f, blurDip * loScale + 0.5f));
        ginSingleChannel(mask.data(), loDim, loDim, blurPx, loDim);

        if (clipInside) // Inner Shadow: keep only the soft rim inside the shape
        {
            for (size_t i = 0; i < mask.size(); ++i)
                mask[i] = static_cast<uint8_t>((static_cast<int>(mask[i]) * shape[i]) / 255);
        }
        else if (clipOutside) // Outer Glow: erase the interior, keep the halo outside the edge
        {
            for (size_t i = 0; i < mask.size(); ++i)
                mask[i] = static_cast<uint8_t>((static_cast<int>(mask[i]) * (255 - shape[i])) / 255);
        }

        // tint + integer-upsample the blurred mask into the full-res output bitmap.
        blurredBitmap = factory.createImage(outDim, outDim,
            (int32_t)drawing::BitmapRenderTargetFlags::SRGBPixels | (int32_t)drawing::BitmapRenderTargetFlags::CpuReadable);
        {
            auto dd = blurredBitmap.lockPixels(drawing::BitmapLockFlags::Write);
            const auto dstride = dd.getBytesPerRow();
            uint8_t* dst = dd.getAddress();
            const float tintf[3] = { tint.r, tint.g, tint.b };
            const float ta = tint.a;
            constexpr float inv255 = 1.0f / 255.0f;
            for (int y = 0; y < outDim; ++y)
            {
                const int sy = (std::min)(loDim - 1, y / ds);
                uint8_t* drow = dst + static_cast<size_t>(y) * dstride;
                for (int x = 0; x < outDim; ++x)
                {
                    const int sx = (std::min)(loDim - 1, x / ds);
                    const uint8_t a8 = mask[static_cast<size_t>(sy) * loDim + sx];
                    uint8_t* px = drow + x * 4;
                    if (a8 == 0)
                    {
                        px[0] = px[1] = px[2] = px[3] = 0;
                    }
                    else
                    {
                        const float an = a8 * inv255 * ta;
                        for (int j = 0; j < 3; ++j)
                            px[j] = drawing::linearPixelToSRGB(tintf[j] * an);
                        px[3] = static_cast<uint8_t>(255.0f * an + 0.5f);
                    }
                }
            }
        }

        pinOutput = AccessPtr::get(blurredBitmap);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r21 = gmpi::Register<BlurBitmap>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: BlurBitmap" name="Blur" category="Debug/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Path" datatype="object:path"/>
      <Pin name="Style" datatype="object:style"/>
      <Pin name="Blur Radius" datatype="float" default="8"/>
      <Pin name="Downsample" datatype="bool" default="1"/>
      <Pin name="Mode" datatype="enum" default="0" metadata="Glow,Drop Shadow,Outer Glow,Inner Shadow"/>
      <Pin name="Blurred" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

struct TextFormatNode final : public GraphicsProcessor
{
    ObjectOut<drawing::api::ITextFormat> pinOutput;

    gmpi::drawing::TextFormat textFormat;

    ReturnCode process() override
    {
        if (!pinOutput)
        {
			textFormat = drawingFactory.createTextFormat(20.0f);

            pinOutput = AccessPtr::get(textFormat);
        }

        return ReturnCode::Ok;
    }
};

namespace
{
auto r22 = gmpi::Register<TextFormatNode>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TextFormat" name="TextFormat" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Font" datatype="object:font" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// CSS's font-family: "Inter, 'Segoe UI', Arial". The first one installed is used.
static std::vector<std::string> fontFamilies(const std::string& list)
{
    std::vector<std::string> names;
    for (size_t start = 0; start <= list.size();)
    {
        auto end = list.find(',', start);
        if (end == std::string::npos)
            end = list.size();

        const auto name = list.substr(start, end - start);
        constexpr const char* trim = " \t\"'";
        if (const auto first = name.find_first_not_of(trim); first != std::string::npos)
            names.push_back(name.substr(first, name.find_last_not_of(trim) + 1 - first));

        start = end + 1;
    }
    return names;
}

// Bundles how text is set into a single 'object:font' output, as Style does for how a shape is painted.
// Size is CSS's font-size. A family that isn't installed falls back to the next, then to Arial.
struct FontBuilder final : public GraphicsProcessor
{
    In<std::string> pinFamily;
    In<int32_t>     pinWeight;
    In<float>       pinSize;
    In<bool>        pinItalic;
    ObjectOut<drawing::api::ITextFormat> pinFont;

    FontBuilder()
    {
        pinFamily.value = "Arial";
        pinWeight.value = 400;
        pinSize.value = 16.0f;
    }

    ReturnCode process() override
    {
        const auto names = fontFamilies(pinFamily.value);
        const std::vector<std::string_view> stack(names.begin(), names.end());

        // a new format each time: one a module holds can't change under it.
        auto format = drawingFactory.createTextFormat(
            (std::max)(1.0f, pinSize.value),
            stack,
            static_cast<FontWeight>(std::clamp(pinWeight.value, 1, 999)),
            pinItalic.value ? FontStyle::Italic : FontStyle::Normal,
            FontStretch::Normal,
            FontFlags::SystemHeight
        );

        pinFont = AccessPtr::get(format);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r72 = gmpi::Register<FontBuilder>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Font" name="Font" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Family" datatype="string_utf8" default="Arial"/>
      <Pin name="Weight" datatype="enum" default="400" metadata="Thin=100,Extra Light=200,Light=300,Regular=400,Medium=500,Semi Bold=600,Bold=700,Extra Bold=800,Black=900"/>
      <Pin name="Size" datatype="float" default="16"/>
      <Pin name="Italic" datatype="bool"/>
      <Pin name="Font" datatype="object:font" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Renders text to a colour bitmap, sized to the text extent at physical resolution and centred
// on the origin (so a centred RenderBitmap places it in the middle of the control). Mirrors
// BlurBitmap's mask->tint->createImage path, minus the blur.
struct RenderText2Bitmap final : public GraphicsProcessor
{
    ObjectIn<drawing::api::ITextFormat> pinInput;
    In<std::string>                     pinText;
    ObjectIn<IStyle>                    pinStyle;
    ObjectOut<drawing::api::IBitmap>    pinOutput;

    Bitmap bitmap;

    ReturnCode process() override
    {
        if (!pinInput || pinText.value.empty())
            return ReturnCode::Ok;

        TextFormat textFormat;
        if (ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::ITextFormat::guid, AccessPtr::put_void(textFormat)))
            return ReturnCode::Fail;

        Factory factory;
        {
            gmpi::shared_ptr<gmpi::api::IUnknown> u;
            drawingHost->getDrawingFactory(u.put());
            u->queryInterface(&drawing::api::IFactory::guid, AccessPtr::put_void(factory));
        }

        // text colour comes from the Style's fill (text is a filled shape). Default white.
        gmpi::drawing::Color tint = Colors::White;
        if (auto* style = pinStyle.value.get())
            tint = colorOf(style->getFill());

        const float scale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;

        // measure the text (DIPs); pad a little; size symmetric about the origin.
        const Size ext = textFormat.getTextExtentU(pinText.value);
        const float halfW = ext.width * 0.5f + 2.0f;
        const float halfH = ext.height * 0.5f + 2.0f;
        const int   w = (std::max)(1, static_cast<int>(2.0f * halfW * scale + 0.5f));
        const int   h = (std::max)(1, static_cast<int>(2.0f * halfH * scale + 0.5f));

        // render the (white) text into a mask, drawing in DIPs (origin -> buffer centre,
        // text laid out from -ext/2 so it's centred on the origin).
        std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
        {
            auto rt = factory.createCpuRenderTarget(SizeU{ static_cast<uint32_t>(w), static_cast<uint32_t>(h) },
                (int32_t)BitmapRenderTargetFlags::Mask | (int32_t)BitmapRenderTargetFlags::CpuReadable);
            rt.beginDraw();
            rt.setTransform(makeTranslation(halfW, halfH) * makeScale(scale));
            auto brush = rt.createSolidColorBrush(Colors::White);
            rt.drawTextU(pinText.value, textFormat,
                Rect{ -ext.width * 0.5f, -ext.height * 0.5f, ext.width * 0.5f, ext.height * 0.5f }, brush);
            rt.endDraw();

            auto maskBmp = rt.getBitmap();
            auto d = maskBmp.lockPixels();
            const auto stride = d.getBytesPerRow();
            const uint8_t* srcp = d.getAddress();
            for (int y = 0; y < h; ++y)
                std::memcpy(&mask[static_cast<size_t>(y) * w], srcp + static_cast<size_t>(y) * stride, w);
        }

        // tint the coverage with the text colour into a full-res output bitmap.
        bitmap = factory.createImage(w, h,
            (int32_t)drawing::BitmapRenderTargetFlags::SRGBPixels | (int32_t)drawing::BitmapRenderTargetFlags::CpuReadable);
        {
            auto dd = bitmap.lockPixels(drawing::BitmapLockFlags::Write);
            const auto dstride = dd.getBytesPerRow();
            uint8_t* dst = dd.getAddress();
            const float tintf[3] = { tint.r, tint.g, tint.b };
            const float ta = tint.a;
            constexpr float inv255 = 1.0f / 255.0f;
            for (int y = 0; y < h; ++y)
            {
                uint8_t* drow = dst + static_cast<size_t>(y) * dstride;
                const uint8_t* mrow = &mask[static_cast<size_t>(y) * w];
                for (int x = 0; x < w; ++x)
                {
                    const uint8_t a8 = mrow[x];
                    uint8_t* px = drow + x * 4;
                    if (a8 == 0) { px[0] = px[1] = px[2] = px[3] = 0; }
                    else
                    {
                        const float an = a8 * inv255 * ta;
                        for (int j = 0; j < 3; ++j)
                            px[j] = drawing::linearPixelToSRGB(tintf[j] * an);
                        px[3] = static_cast<uint8_t>(255.0f * an + 0.5f);
                    }
                }
            }
        }

        pinOutput = AccessPtr::get(bitmap);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r23 = gmpi::Register<RenderText2Bitmap>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: RenderText2Bitmap" name="RenderText2Bitmap" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Font" datatype="object:font"/>
      <Pin name="Text" datatype="string_utf8"/>
      <Pin name="Style" datatype="object:style"/>
      <Pin name="Bitmap" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Text rendered to an 8-bit mask, centred on the origin.
struct TextToMask final : public GraphicsProcessor
{
    ObjectIn<drawing::api::ITextFormat> pinFont;
    In<std::string>                     pinText;
    In<bool>                            pinX2; // twice the DPI
    ObjectOut<drawing::api::IBitmap>    pinOutput;

    Bitmap bitmap;

    ReturnCode process() override
    {
        if (!pinFont || pinText.value.empty())
            return ReturnCode::Ok;

        TextFormat textFormat;
        if (ReturnCode::Ok != pinFont.value->queryInterface(&drawing::api::ITextFormat::guid, AccessPtr::put_void(textFormat)))
            return ReturnCode::Fail;

        const float scale = (drawingHost ? drawingHost->getRasterizationScale() : 1.0f) * (pinX2.value ? 2.0f : 1.0f);

        // measure the text (DIPs), pad a little, size symmetric about the origin.
        const Size ext = textFormat.getTextExtentU(pinText.value);
        const float halfW = ext.width * 0.5f + 2.0f;
        const float halfH = ext.height * 0.5f + 2.0f;
        const SizeU size{
            static_cast<uint32_t>((std::max)(1, static_cast<int>(2.0f * halfW * scale + 0.5f))),
            static_cast<uint32_t>((std::max)(1, static_cast<int>(2.0f * halfH * scale + 0.5f)))
        };

        auto rt = drawingFactory.createCpuRenderTarget(size, (int32_t)BitmapRenderTargetFlags::Mask | (int32_t)BitmapRenderTargetFlags::CpuReadable);
        rt.beginDraw();
        rt.setTransform(makeTranslation(halfW, halfH) * makeScale(scale));
        auto brush = rt.createSolidColorBrush(Colors::White);
        rt.drawTextU(pinText.value, textFormat,
            Rect{ -ext.width * 0.5f, -ext.height * 0.5f, ext.width * 0.5f, ext.height * 0.5f }, brush);
        rt.endDraw();

        bitmap = rt.getBitmap();
        pinOutput = AccessPtr::get(bitmap);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r45 = gmpi::Register<TextToMask>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: TextToMask" name="Text to Mask" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Font" datatype="object:font"/>
      <Pin name="Text" datatype="string_utf8"/>
      <Pin name="x2" datatype="bool"/>
      <Pin name="Bitmap8" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// A path rendered to an 8-bit mask, centred on the origin. The Style picks fill and/or stroke as
// Render does (default a 1px stroke); only whether each is drawn matters, not its colour.
struct PathToMask final : public GraphicsProcessor
{
    ObjectIn<drawing::api::IPathGeometry> pinPath;
    ObjectIn<IStyle>                      pinStyle;
    In<bool>                              pinX2; // twice the DPI
    ObjectOut<drawing::api::IBitmap>      pinOutput;

    Bitmap bitmap;

    ReturnCode process() override
    {
        if (!pinPath)
            return ReturnCode::Ok;

        PathGeometry geometry;
        if (ReturnCode::Ok != pinPath.value->queryInterface(&drawing::api::IPathGeometry::guid, AccessPtr::put_void(geometry)))
            return ReturnCode::Fail;

        const StylePaint paint(pinStyle.value.get());
        const float strokeWidth = paint.strokeWidth;
        const bool doFill = paint.fills();
        const bool doStroke = paint.strokes();
        if (!doFill && !doStroke)
            return ReturnCode::Ok;

        const float scale = (drawingHost ? drawingHost->getRasterizationScale() : 1.0f) * (pinX2.value ? 2.0f : 1.0f);

        auto strokeStyle = drawingFactory.createStrokeStyle(static_cast<CapStyle>(paint.cap));
        const Rect extent = geometry.getWidenedBounds(doStroke ? strokeWidth : 0.0f, strokeStyle);
        if (!std::isfinite(extent.left) || !std::isfinite(extent.right) || !std::isfinite(extent.top) || !std::isfinite(extent.bottom))
            return ReturnCode::Ok; // empty path

        // size symmetric about the origin, padded a little for antialiasing.
        const float halfW = (std::max)(std::fabs(extent.left), std::fabs(extent.right)) + 1.0f;
        const float halfH = (std::max)(std::fabs(extent.top), std::fabs(extent.bottom)) + 1.0f;
        const SizeU size{
            static_cast<uint32_t>((std::max)(1, static_cast<int>(2.0f * halfW * scale + 0.5f))),
            static_cast<uint32_t>((std::max)(1, static_cast<int>(2.0f * halfH * scale + 0.5f)))
        };

        auto rt = drawingFactory.createCpuRenderTarget(size, (int32_t)BitmapRenderTargetFlags::Mask | (int32_t)BitmapRenderTargetFlags::CpuReadable);
        rt.beginDraw();
        rt.setTransform(makeTranslation(halfW, halfH) * makeScale(scale));
        auto brush = rt.createSolidColorBrush(Colors::White);
        if (doFill)
            rt.fillGeometry(geometry, brush);
        if (doStroke)
            rt.drawGeometry(geometry, brush, strokeWidth, strokeStyle);
        rt.endDraw();

        bitmap = rt.getBitmap();
        pinOutput = AccessPtr::get(bitmap);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r47 = gmpi::Register<PathToMask>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: PathToMask" name="Path to Mask" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Path" datatype="object:path"/>
      <Pin name="Style" datatype="object:style"/>
      <Pin name="x2" datatype="bool"/>
      <Pin name="Bitmap8" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// A mask (or any image's alpha channel) to a 32-bit sRGB bitmap.
struct Mask2Bitmap final : public GraphicsProcessor
{
    ObjectIn<drawing::api::IBitmap>  pinInput;
    ObjectOut<drawing::api::IBitmap> pinOutput;

    drawing::Color tint = drawing::colorFromHex(0xffffffu);
    Bitmap outputBitmap;

    ReturnCode process() override
    {
        if (!pinInput)
            return ReturnCode::Ok;

        Bitmap input;
        if (ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IBitmap::guid, AccessPtr::put_void(input)))
            return ReturnCode::Fail;

        outputBitmap = maskToBitmap(drawingFactory, input, tint);
        if (!outputBitmap)
            return ReturnCode::Fail;

        pinOutput = AccessPtr::get(outputBitmap);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r24 = gmpi::Register<Mask2Bitmap>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Mask2Bitmap" name="Mask2Bitmap" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Bitmap8" datatype="object:bitmap"/>
      <Pin name="Bitmap24" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// Blurs an 8-bit mask (or any image's alpha channel) into an 8-bit mask. The output grows by the
// radius on every side so the blur can fade out, and keeps the input's centre.
struct Blur2 final : public GraphicsProcessor
{
    ObjectIn<drawing::api::IBitmap>  pinInput;
    In<float>                        pinBlurRadius; // in DIPs
    ObjectOut<drawing::api::IBitmap> pinOutput;

    Bitmap blurredBitmap;

    Blur2()
    {
        pinBlurRadius.value = 8.0f;
    }

    ReturnCode process() override
    {
        if (!pinInput)
            return ReturnCode::Ok;

        Bitmap input;
        if (ReturnCode::Ok != pinInput.value->queryInterface(&drawing::api::IBitmap::guid, AccessPtr::put_void(input)))
            return ReturnCode::Fail;

        const float scale = drawingHost ? drawingHost->getRasterizationScale() : 1.0f;
        const int radius = std::clamp(static_cast<int>(pinBlurRadius.value * scale + 0.5f), 0, 254);

        const auto inSize = input.getSize();
        const int w = static_cast<int>(inSize.width) + 2 * radius;
        const int h = static_cast<int>(inSize.height) + 2 * radius;
        if (w <= 0 || h <= 0)
            return ReturnCode::Ok;

        std::vector<uint8_t> mask(static_cast<size_t>(w) * h, 0);
        {
            auto src = input.lockPixels();
            const auto format = src.getPixelFormat();
            if (pixelCoverage(format, src.getAddress()) < 0)
                return ReturnCode::Fail;

            const auto stride = src.getBytesPerRow();
            const auto pixelSize = src.getBytesPerPixel();
            for (uint32_t y = 0; y < inSize.height; ++y)
            {
                const uint8_t* srcRow = src.getAddress() + static_cast<size_t>(y) * stride;
                uint8_t* maskRow = &mask[static_cast<size_t>(y + radius) * w + radius];
                for (uint32_t x = 0; x < inSize.width; ++x)
                    maskRow[x] = static_cast<uint8_t>(pixelCoverage(format, srcRow + x * pixelSize));
            }
        }

        if (radius > 0)
            ginSingleChannel(mask.data(), w, h, radius);

        blurredBitmap = drawingFactory.createImage(w, h, (int32_t)drawing::BitmapRenderTargetFlags::Mask | (int32_t)drawing::BitmapRenderTargetFlags::CpuReadable);
        {
            auto dst = blurredBitmap.lockPixels(drawing::BitmapLockFlags::Write);
            if (dst.getBytesPerPixel() != 1)
                return ReturnCode::Fail;

            const auto stride = dst.getBytesPerRow();
            for (int y = 0; y < h; ++y)
                std::memcpy(dst.getAddress() + static_cast<size_t>(y) * stride, &mask[static_cast<size_t>(y) * w], w);
        }

        pinOutput = AccessPtr::get(blurredBitmap);
        return ReturnCode::Ok;
    }
};

namespace
{
auto r46 = gmpi::Register<Blur2>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: Blur2" name="Blur2" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Bitmap8" datatype="object:bitmap"/>
      <Pin name="Blur Radius" datatype="float" default="8"/>
      <Pin name="Bitmap8" datatype="object:bitmap" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

#if 0
// Three diagnostics for the measure()/arrange() layout protocol (see PluginEditor::measure's
// comment for the protocol itself). No rendering - these are invisible, probed only via their pins.

// The 'desired size' measure() reports (its OUT parameter) is driven directly by the Width/Height
// pins, ignoring whatever availableSize the host offers - a patch-settable fixed size.
class SizeMeasureIn final : public PluginEditor
{
    In<float> pinWidth;
    In<float> pinHeight;

public:
    SizeMeasureIn()
    {
        pinWidth.value = 100.0f;
        pinHeight.value = 100.0f;

        auto invalidate = [this](PinBase*) { if (drawingHost) drawingHost->invalidateMeasure(); };
        pinWidth.onUpdate = invalidate;
        pinHeight.onUpdate = invalidate;
    }

    ReturnCode measure(const gmpi::drawing::Size* availableSize, gmpi::drawing::Size* returnDesiredSize) override
    {
        returnDesiredSize->width = pinWidth.value;
        returnDesiredSize->height = pinHeight.value;
        return ReturnCode::Ok;
    }
};

namespace
{
auto r52 = gmpi::Register<SizeMeasureIn>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: SizeMeasureIn" name="Size Measure In" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI graphicsApi="GmpiGui">
      <Pin name="Width" datatype="float" default="100"/>
      <Pin name="Height" datatype="float" default="100"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

// The Width/Height pins override the 'allowed size' measure() is given (its IN parameter,
// availableSize) before delegating to the normal echo-back behaviour - so the value returned to
// whoever called measure() on this module is whatever that (overridden) call produces, including
// the zero-size guard.
class SizeMeasureOut final : public PluginEditor
{
    In<float> pinWidth;
    In<float> pinHeight;

public:
    SizeMeasureOut()
    {
        pinWidth.value = 100.0f;
        pinHeight.value = 100.0f;

        auto invalidate = [this](PinBase*) { if (drawingHost) drawingHost->invalidateMeasure(); };
        pinWidth.onUpdate = invalidate;
        pinHeight.onUpdate = invalidate;
    }

    ReturnCode measure(const gmpi::drawing::Size* availableSize, gmpi::drawing::Size* returnDesiredSize) override
    {
        gmpi::drawing::Size overriddenAvailable{ pinWidth.value, pinHeight.value };
        return PluginEditor::measure(&overriddenAvailable, returnDesiredSize);
    }
};

namespace
{
auto r53 = gmpi::Register<SizeMeasureOut>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: SizeMeasureOut" name="Size Measure Out" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI graphicsApi="GmpiGui">
      <Pin name="Width" datatype="float" default="100"/>
      <Pin name="Height" datatype="float" default="100"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}
#endif

// Reports the size of whatever hosts this module (its immediate parent view/panel), out through
// the Width/Height pins - via IParentSize, not by being measured/arranged itself.
class ControlSize final : public PluginEditorNoGui, public synthedit::IParentSizeClient
{
    Out<float> pinWidth;
    Out<float> pinHeight;

public:
    ReturnCode setHost(gmpi::api::IUnknown* phost) override
    {
        auto result = PluginEditorNoGui::setHost(phost);

        if (auto parentSize = editorHost.as<synthedit::IParentSize>(); parentSize)
            parentSize->relayParentSize(this);

        return result;
    }

    // IParentSizeClient
    gmpi::ReturnCode onParentSize(float width, float height) override
    {
        pinWidth = width;
        pinHeight = height;
        return ReturnCode::Ok;
    }

    int32_t addRef() override
    {
        return PluginEditorNoGui::addRef();
    }

    int32_t release() override
    {
        return PluginEditorNoGui::release();
    }

    ReturnCode queryInterface(const gmpi::api::Guid* iid, void** returnInterface) override
    {
        *returnInterface = {};

        if ((*iid) == synthedit::IParentSizeClient::guid)
        {
            *returnInterface = static_cast<synthedit::IParentSizeClient*>(this);
            PluginEditorNoGui::addRef();
            return ReturnCode::Ok;
        }

        return PluginEditorNoGui::queryInterface(iid, returnInterface);
    }
};

namespace
{
auto r54 = gmpi::Register<ControlSize>::withXml(R"XML(
<?xml version="1.0" encoding="utf-8" ?>

<PluginList>
  <Plugin id="SE: ControlSize" name="Control Size" category="Experimental/Cadmium" vendor="Jeff McClintock">
    <GUI>
      <Pin name="Width" datatype="float" direction="out"/>
      <Pin name="Height" datatype="float" direction="out"/>
    </GUI>
  </Plugin>
</PluginList>
)XML");
}

