#pragma once

#include "ui/view/views.h"

namespace XOS::UI::Sample {
std::shared_ptr<Bindings> MakeGridBindings();
void                      AttachGridDemo(ElementGroup& group);
}
