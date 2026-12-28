#pragma once

#include "ui/view/views.h"

namespace XOS::UI::Sample {
struct Poster;
struct CommandDemo {
    std::shared_ptr<Bindings> bindings_ = std::make_shared<Bindings>();
    std::shared_ptr<Poster> poster_;
    Observation history_changes_;

    CommandDemo();
    void Attach(ElementGroup& group);
};
}
