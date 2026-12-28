/** Application menu installation must preserve all unrelated host entries. */
#import <AppKit/AppKit.h>
#include "ui/view/model/bindings.h"
#include <cstdio>

namespace XOS::UI {
bool CheckAppKitCommandMenu() {
#if defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
    return false;
#else
    @autoreleasepool {
        struct Restore {
            NSMenu* original_ = NSApp.mainMenu;
            ~Restore() { NSApp.mainMenu = original_; }
        } restore;
#define REQUIRE_MENU(...) if (!(__VA_ARGS__)) { std::fprintf(stderr, "Menu check at %d: %s\n", __LINE__, #__VA_ARGS__); return false; }
        auto* root = [[NSMenu alloc] initWithTitle:@"Test"];
        auto* host = [root addItemWithTitle:@"Host" action:nil keyEquivalent:@""];
        host.submenu = [[NSMenu alloc] initWithTitle:@"Host"];
        NSApp.mainMenu = root;
        const auto before = root.numberOfItems;
        Bindings scope;
        int calls = 0;
        auto publish=std::make_shared<Command>("Publish",[&]{++calls;});
        auto proof=std::make_shared<Command>("Proof",[]{});
        REQUIRE_MENU(scope.AddCommand("publish",publish,Shortcut{'e',true}) &&
                  scope.AddCommand("proof",proof) && scope.AddMenu("file","Artwork","publish|-|proof") &&
                  scope.AddMenu("view","View","proof"));
        REQUIRE_MENU(!scope.InstallApplicationMenu("file|missing") && root.numberOfItems==before);
        auto token = scope.InstallApplicationMenu("file|view");
        REQUIRE_MENU(token && !scope.InstallApplicationMenu("file") && NSApp.mainMenu==root &&
              root.numberOfItems==before+2 && [root itemAtIndex:0]==host);
        NSMenu* file = [root itemWithTitle:@"Artwork"].submenu;
        REQUIRE_MENU(file.numberOfItems==3 && [file itemAtIndex:1].separatorItem);
        NSMenuItem* entry = [file itemAtIndex:0];
        REQUIRE_MENU([entry.keyEquivalent isEqualToString:@"E"] &&
               entry.keyEquivalentModifierMask==NSEventModifierFlagCommand);
        [file performActionForItemAtIndex:0];
        REQUIRE_MENU(calls==1);
        publish->SetChecked(true);
        publish->SetEnabled(false);
        publish->SetTitle("发布");
        REQUIRE_MENU(entry.state==NSControlStateValueOn && !entry.enabled && [entry.title isEqualToString:@"发布"]);
        [NSApp sendAction:entry.action to:entry.target from:entry];
        REQUIRE_MENU(calls==1);
        publish->SetEnabled(true);
        NSEvent* key=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                     modifierFlags:NSEventModifierFlagCommand | NSEventModifierFlagShift
                     timestamp:0 windowNumber:0 context:nil characters:@"E"
                     charactersIgnoringModifiers:@"E" isARepeat:NO keyCode:14];
        NSEvent* plain=[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint
                     modifierFlags:NSEventModifierFlagCommand timestamp:0 windowNumber:0 context:nil
                     characters:@"e" charactersIgnoringModifiers:@"e" isARepeat:NO keyCode:14];
        REQUIRE_MENU(![root performKeyEquivalent:plain] && calls==1);
        REQUIRE_MENU([root performKeyEquivalent:key] && calls==2);
        auto* extra=[root addItemWithTitle:@"Extra" action:nil keyEquivalent:@""];
        token.Reset();
        REQUIRE_MENU(root.numberOfItems==before+1 && host.menu==root && extra.menu==root &&
              ![root itemWithTitle:@"Artwork"] && ![root itemWithTitle:@"View"]);
        publish->SetTitle("Unbound");
        REQUIRE_MENU([entry.title isEqualToString:@"发布"]);
        NSApp.mainMenu=nil;
        // AppKit can supply a default application group even after assigning nil.
        NSArray<NSMenuItem*>* baseline = [NSApp.mainMenu.itemArray copy];
        token=scope.InstallApplicationMenu("view");
        REQUIRE_MENU(token && NSApp.mainMenu.numberOfItems>=2 && [NSApp.mainMenu itemWithTitle:@"View"]);
        token.Reset();
        REQUIRE_MENU(baseline ? [NSApp.mainMenu.itemArray isEqualToArray:baseline]
                              : NSApp.mainMenu.numberOfItems==0);
#undef REQUIRE_MENU
        return true;
    }
#endif
}
}
