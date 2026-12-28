/**
 * @file navigation.cc
 * @brief Create typed controllers for each owner-modal window.
 */

#include "navigation.h"
#include "output-name.h"
#include "modal.h"
#include "../activation/c.h"
#include "../about/c.h"
#include "../font/c.h"
#include "../plans/c.h"
#include "../printer/c.h"
#include "../send/c.h"
#include "../export/c.h"
#include "../image-export/c.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Check whether an event opens a window.
 * @param command Intent delivered to the owner.
 * @return True for a supported modal route.
 */
bool IsDialog(Command command) {
    return command == Command::ACTIVATE || command == Command::ABOUT || command == Command::PLANS ||
           command == Command::PRINTER || command == Command::SEND || command == Command::EXPORT ||
           command == Command::IMAGE || command == Command::FONT_PICKER;
}

/**
 * @brief Open the requested form with shared desktop conventions.
 * @param app Application that owns the native windows.
 * @param options Owner and graphics preferences for this dialog.
 * @param command Intent delivered to the owner.
 * @param route Command destination.
 */
void OpenDialog(
    UI::Application&         app,
    const UI::WindowOptions& options,
    Command                  command,
    const Dispatch&          route,
    Project                  project,
    int                      fontIndex,
    ImageExportModel         image,
    std::string              title,
    const std::shared_ptr<WindowEvents>& owner) {
    auto modal = ModalOptions(options, app.GetBackend());
    std::shared_ptr<Host> controller;
    switch (command) {
    case Command::ACTIVATE:
        modal.title_  = Translate("@activate");
        modal.width_  = 490;
        modal.height_ = 266;
        controller    = std::make_shared<ActivationController>();
        break;
    case Command::FONT_PICKER:
        OpenFontPicker(app, options, route, fontIndex, {}, SkRect::MakeEmpty(), owner);
        return;
    case Command::ABOUT:
        modal.title_  = Translate("@about");
        modal.width_  = 490;
        modal.height_ = 352;
        controller    = std::make_shared<AboutController>();
        break;
    case Command::PLANS:
        modal.title_  = Translate("@plans");
        modal.width_  = 620;
        modal.height_ = 350;
        controller    = std::make_shared<PlansController>();
        break;
    case Command::PRINTER:
        modal.title_  = Translate("@printer");
        modal.width_  = 550;
        modal.height_ = 348;
        controller    = std::make_shared<PrinterController>();
        break;
    case Command::SEND:
        modal.title_  = Translate("@send");
        modal.width_  = 550;
        modal.height_ = 392;
        controller    = std::make_shared<SendController>();
        break;
    case Command::EXPORT:
        modal.title_  = Translate("@export");
        modal.width_  = 764;
        modal.height_ = 500;
        controller    = std::make_shared<ExportController>(std::move(project), std::move(title));
        break;
    case Command::IMAGE:
        image.name_ = OutputStem(std::move(title));
        modal.title_  = Translate("@imageExport");
        modal.width_  = 880;
        modal.height_ = 630;
        controller    = std::make_shared<ImageExportController>(std::move(image));
        break;
    default: return;
    }
    controller->ObserveAppearance(owner);
    controller->Open(app, modal, route);
}

}
