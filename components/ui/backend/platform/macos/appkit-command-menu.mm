/**
 * @file appkit-command-menu.mm
 * @brief Optional application-owned command groups in the AppKit menu bar.
 */

#if !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)

#import <AppKit/AppKit.h>

#include "../../../view/model/command-list.h"
#include "../../../intl/localization-manager.h"

namespace {
using Action = XOS::UI::Bindings::Action;

/**
 * @brief Resolve the visible title of a native command menu.
 * @param title User-visible title.
 * @return Display title of the native command.
 */
NSString* MenuTitle(std::string_view title) {
    return [[NSString alloc] initWithBytes:title.data()
                                    length:title.size()
                                  encoding:NSUTF8StringEncoding]
               ?: @"";
}

/**
 * @brief Project the current command state onto the menu entry.
 * @param item Item.
 * @param action Action to perform.
 */
void SyncAction(NSMenuItem* item, const Action& action) {
    const auto& command = *action.command_;
    item.title =
        MenuTitle(command.GetTitle().empty() ? std::string_view(action.name_) : command.GetTitle());
    item.enabled = command.IsEnabled();
    item.state   = command.IsChecked() ? NSControlStateValueOn : NSControlStateValueOff;
}
}

/*
 * NSMenuItem does not retain its target. The installation owns both the target
 * and its subscription until the application explicitly removes these groups.
 */
@interface XOSCommandMenuTarget : NSObject {
@public

    /**
     * @brief Shared command action retained while the native menu target can dispatch it.
     */
    std::shared_ptr<const Action> action_;

    /**
     * @brief Observation token that keeps the native item synchronized with its command.
     */
    XOS::UI::Observation subscription_;
}
- (void)runCommand:(id)sender;
@end

@implementation XOSCommandMenuTarget

- (void)runCommand:(id)sender {
    const auto action = action_;
    if (!action) {
        return;
    }
    try {
        action->command_->Invoke();
    } catch (...) {
        NSLog(@"UI application menu command failed: %@", MenuTitle(action->name_));
    }
}

@end

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Native menu objects and their command associations for an application session.
 */
struct InstalledMenus {
    /**
     * @brief Root of the hierarchy retained by this operation.
     */
    NSMenu* root_ = nil;

    /**
     * @brief Entries used by the appkit command menu.
     */
    NSMutableArray<NSMenuItem*>* entries_ = [NSMutableArray array];

    /**
     * @brief Strong references to menu targets because native menu items do not own their targets.
     */
    NSMutableArray<XOSCommandMenuTarget*>* targets_ = [NSMutableArray array];

    /**
     * @brief Whether this scope created the native menu.
     */
    bool created_ = false;

    /**
     * @brief Build the application-level group of native menu items.
     */
    void AddApplicationGroup() {
        const bool  zh      = LocalizationManager::GetInstance().GetLocale().starts_with("zh");
        NSString*   appName = NSProcessInfo.processInfo.processName;
        NSMenuItem* header  = [[NSMenuItem alloc] initWithTitle:appName
                                                        action:nil
                                                 keyEquivalent:@""];
        NSMenu*     menu    = [[NSMenu alloc] initWithTitle:appName];
        [menu addItemWithTitle:[(zh ? @"隐藏 " : @"Hide ") stringByAppendingString:appName]
                        action:@selector(hide:)
                 keyEquivalent:@"h"];
        [menu addItem:NSMenuItem.separatorItem];
        [menu addItemWithTitle:[(zh ? @"退出 " : @"Quit ") stringByAppendingString:appName]
                        action:@selector(terminate:)
                 keyEquivalent:@"q"];
        header.submenu = menu;
        [root_ addItem:header];
        [entries_ addObject:header];
    }

    /**
     * @brief Register the native menu item and its command.
     * @param group Group.
     */
    void Add(const Bindings::Menu& group) {
        NSString* title  = MenuTitle(group.title_);
        auto*     header = [[NSMenuItem alloc] initWithTitle:title action:nil keyEquivalent:@""];
        auto*     menu   = [[NSMenu alloc] initWithTitle:title];
        menu.autoenablesItems = NO;
        for (const auto& action : group.items_) {
            if (!action) {
                [menu addItem:NSMenuItem.separatorItem];
                continue;
            }
            NSString* key = @"";
            if (const auto shortcut = action->shortcut_) {
                key = MenuTitle(std::string_view(&shortcut->letter_, 1));

                /*
                 * AppKit compares the shifted character for a letter key equivalent.
                 */
                if (shortcut->shift_) {
                    key = key.uppercaseString;
                }
            }
            auto* item                     = [[NSMenuItem alloc] initWithTitle:@""
                                                    action:@selector(runCommand:)
                                             keyEquivalent:key];
            item.keyEquivalentModifierMask = NSEventModifierFlagCommand;
            auto* target                   = [[XOSCommandMenuTarget alloc] init];
            target->action_                = action;
            __weak NSMenuItem* weakItem    = item;
            target->subscription_          = action->command_->Observe([weakItem, info = action] {
                if (auto* current = weakItem) {
                    SyncAction(current, *info);
                }
            });
            item.target                    = target;
            [targets_ addObject:target];
            SyncAction(item, *action);
            [menu addItem:item];
        }
        header.submenu = menu;
        [root_ addItem:header];
        [entries_ addObject:header];
    }

    /**
     * @brief Release the resources retained by the installed menus instance.
     */
    ~InstalledMenus() {
        for (XOSCommandMenuTarget* target in targets_) {
            target->subscription_.Reset();
            target->action_.reset();
        }
        for (NSMenuItem* entry in entries_) {
            if (entry.menu == root_) {
                [root_ removeItem:entry];
            }
        }
        if (created_ && NSApp.mainMenu == root_ && root_.numberOfItems == 0) {
            NSApp.mainMenu = nil;
        }
    }
};

}

Observation InstallAppKitMenus(const std::vector<std::shared_ptr<const Bindings::Menu>>& groups) {
    if (![NSThread isMainThread] || !NSApp || groups.empty()) {
        return {};
    }
    static std::weak_ptr<InstalledMenus> current;
    if (!current.expired()) {
        return {};
    }
    auto owner      = std::make_shared<InstalledMenus>();
    current         = owner;
    owner->root_    = NSApp.mainMenu;
    owner->created_ = owner->root_ == nil;
    if (owner->created_) {
        owner->root_ = [[NSMenu alloc] initWithTitle:@""];
    }
    if (owner->root_.numberOfItems == 0) {
        owner->AddApplicationGroup();
    }
    for (const auto& group : groups) {
        owner->Add(*group);
    }
    if (owner->created_) {
        NSApp.mainMenu = owner->root_;
    }
    return Observation(std::move(owner));
}

}
#endif
