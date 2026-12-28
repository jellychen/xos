#pragma once

#include "ui/view/views.h"

namespace XOS::UI::Sample {
std::shared_ptr<Bindings> MakeTreeTableBindings();
void AttachTreeTableDemo(ElementGroup& group, std::shared_ptr<DataModel> index);
std::shared_ptr<Bindings> MakeTableBindings();
void                      AttachTableDemo(ElementGroup& group, std::shared_ptr<DataModel> source);
}
