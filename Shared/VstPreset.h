#pragma once
#include <string>
#include "UUID_Util.h"

// VST3 preset support.

/*
#include "VstPreset.h"
*/

namespace Steinberg
{
	class FUID;
}

namespace VstPresetUtil
{
	std::string generateUUid();

	void WritePreset(std::wstring filename, std::string categoryName, std::string vendorName, std::string productName, const char* processorId, std::string xmlPreset);

	std::string ReadPreset(std::wstring filename, std::string* returnCategory = nullptr);

	// The VST2 id se_vst3 gives a 64-bit plug-in, made from its VST3 class id ("{...}"). An .fxp carries it.
	int32_t vst2IdFromClassId(const char* classId);
}
