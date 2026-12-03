#include "Application.h"
#include "ParameterEdit.h"
#include "PatchParameter.h"
#include "PatchManager.h"
#include "SynthEditDocBase.h"
#include "commandMgr.h"

namespace
{
// the undo step's name.
std::wstring describe(ParameterFieldType field)
{
	switch (field)
	{
	case FT_VALUE:
		return L"Value";
	case FT_RANGE_LO:
		return L"Low";
	case FT_RANGE_HI:
		return L"High";
	case FT_SHORT_NAME:
		return L"Rename Parameter";
	case FT_HINT:
		return L"Hint";
	case FT_IGNORE_PROGRAM_CHANGE:
		return L"Ignore Program Change";
	case FT_PRIVATE:
		return L"Private";
	case FT_STATEFUL:
		return L"Stateful";
	default:
		return L"Edit Parameter";
	}
}
}

void editParameterField(PatchParameter_base* parameter, ParameterFieldType field, RawView value)
{
	const RawData before(parameter->GetValue(field));
	const RawData after(value);
	if (static_cast<std::string>(before) == static_cast<std::string>(after))
		return;

	parameter->SetValue(value, field);

	auto commands = parameter->getPatchManager()->Application()->CommandManager();

	if (parameter->changeDiscardsData(field))
	{
		commands->DoCheckpoint(describe(field)); // a full snapshot
		return;
	}

	// a value is one patch's: undo and redo go back to that patch, whichever is current by then.
	const int patch = FT_VALUE == field ? parameter->EffectivePatch() : -1;

	// found by handle: an undo past a full snapshot replays this on a reloaded document.
	const auto set = [handle = parameter->Handle(), field, patch](RawData v)
		{
			return [handle, field, patch, v](CSynthEditDocBase* document)
				{
					if (auto parameter = dynamic_cast<PatchParameter_base*>(document->uniqueIdDatabase.HandleToObjectWithNull(handle)))
						parameter->SetValue(RawView(v), field, 0, patch);
				};
		};

	commands->DoCheckpoint(describe(field), set(before), set(after));
}
