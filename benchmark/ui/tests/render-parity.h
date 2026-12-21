#pragma once

#include "ui/backend/backend-kind.h"
#include <functional>

class SkCanvas;

// The callback runs on a verified native GPU context.
void RunRenderParity(XOS::UI::BackendKind kind, const std::function<void(SkCanvas&)>& extra);
