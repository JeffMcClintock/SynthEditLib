#pragma once
#include "IPluginGui.h"
#include "modules/shared/RawView.h"

class PatchParameter_base;

// A user's edit of one of a parameter's fields, made an undo step. Views call this instead of SetValue.
void editParameterField(PatchParameter_base* parameter, ParameterFieldType field, RawView value);
