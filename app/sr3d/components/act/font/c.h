/**
 * @file c.h
 * @brief Own a single font window and its bounded asynchronous working set.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_FONT_C_H
#define APP_SR3D_COMPONENTS_ACT_FONT_C_H

#include "../host/host.h"
#include "m.h"
#include "cache.h"
#include "common/thread/task-runner.h"
#include <unordered_set>

namespace XOS::UI {
class ListView;
class TextField;
class ComboBox;
}

namespace XOS::Sr3d::Detail {

/** @brief Present the native picker, optionally aligned to the selected object's font field. */
std::shared_ptr<UI::ElementHost> OpenFontPicker(
    UI::Application&         app,
    const UI::WindowOptions& options,
    const Dispatch&          route,
    int                      initial,
    std::string              specimen = {},
    SkRect                   anchor   = SkRect::MakeEmpty(),
    const std::shared_ptr<WindowEvents>& owner = {});

class FontController final : public Host {
public:

    explicit FontController(int initial, std::string specimen = {})
        : initial_(initial), specimen_(std::move(specimen)) {
    }

private:

    Node                          Describe(const Dispatch& send) const override;
    void                          Attached() override;
    void                          Handle(Command command, int value) override;
    void                          Keyboard(UI::ViewEvent& event);
    void                          BindList(std::size_t count);
    void                          Project();
    void                          Escape();
    void                          Choose(std::size_t row, std::size_t style, bool center = false);
    void                          Preview();
    void                          Fit();
    void                          Schedule();
    void                          Pump();
    void                          Loaded(Face key, FontSample value);
    std::weak_ptr<FontController> Weak();

    int                            initial_;
    std::string                    specimen_;
    FontModel                      model_;
    FontCache                      cache_;
    std::shared_ptr<UI::ListView>  list_;
    std::shared_ptr<UI::TextField> query_;
    std::shared_ptr<UI::TextField> sample_;
    std::shared_ptr<UI::ComboBox>  styles_;
    bool                           ready_     = false;
    bool                           updating_  = false;
    bool                           custom_    = false;
    bool                           scheduled_ = false;
    std::vector<Face>              wanted_;
    std::unordered_set<Face>       pending_;
    static constexpr std::size_t   kParallel = 4;
    Common::TaskRunner             workers_{kParallel, kParallel};
};

}

#endif
