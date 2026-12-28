/**
 * @file appkit-accessibility.mm
 * @brief Exercises semantic controls through the native AppKit accessibility interface.
 */

#include "../large-editor-document.h"

#include "ui/backend/application.h"
#include "ui/backend/window-options.h"
#include "ui/view/base/element-group.h"
#include "ui/view/base/element-host.h"
#include "ui/view/controller/container/list-view.h"
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
#include "ui/view/controller/container/tree-table-view.h"
#endif
#include "ui/view/controller/basic/button.h"
#include "ui/view/controller/basic/combo-box.h"
#include "ui/view/controller/basic/image.h"
#include "ui/view/controller/basic/check-box.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/basic/slider.h"
#include "ui/view/controller/basic/text-field.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>

#import <AppKit/AppKit.h>

namespace XOS::UI {
namespace {

/**
 * @brief Locate one exposed component by accessible name instead of the paint tree's order.
 * @param view AppKit content view.
 * @param label Name furnished by the system-facing control.
 * @return Native accessibility object or nil if not exposed.
 */
id<NSAccessibility> FindControl(NSView* view, NSString* label) {
    for (id<NSAccessibility> child in view.accessibilityChildren) {
        if ([child.accessibilityLabel isEqualToString:label]) {
            return child;
        }
    }
    return nil;
}

/**
 * @brief Exercise AppKit list counts, lazy rows, scrolling and stale identities.
 * @param view AppKit content view exposing this fixture's controls.
 * @param list Logical list whose data outlives recycled visual rows.
 * @param activated Last logical index received by the fixture's activation callback.
 * @param bound Number of calls to the visual row binder.
 * @param described Number of calls to the accessibility description callback.
 * @return True when the native tree can inspect and act on the logical model.
 */
bool CheckVirtualRows(
    NSView*      view,
    ListView&    list,
    std::size_t& activated,
    std::size_t& bound,
    std::size_t& described) {
    auto       nativeList          = FindControl(view, @"Virtual rows");
    const auto initialBindings     = bound;
    const auto initialDescriptions = described;
    const auto rows                = nativeList.accessibilityRows;
    if (![nativeList.accessibilityRole isEqual:NSAccessibilityListRole] ||
        nativeList.accessibilityRowCount != 200000 || rows.count != 200000 ||
        described != initialDescriptions) {
        return false;
    }
    id<NSAccessibility> first = rows[0];
    id<NSAccessibility> far   = rows[150000];
    if (first != nativeList.accessibilityRows[0] || far.accessibilityIndex != 150000 ||
        far.accessibilityParent != nativeList ||
        ![far.accessibilityRole isEqual:NSAccessibilityRowRole] ||
        ![far.accessibilityLabel isEqual:@"Row 150000"] || !NSIsEmptyRect(far.accessibilityFrame) ||
        bound != initialBindings) {
        return false;
    }
    auto* action = far.accessibilityCustomActions.firstObject;
    if (!action.handler || !action.handler() || bound == initialBindings ||
        list.GetRealizedCount() > 12 || !NSIsEmptyRect(first.accessibilityFrame) ||
        ![first.accessibilityLabel isEqual:@"Row 0"]) {
        return false;
    }
    const auto frame = far.accessibilityFrame;
    if (NSIsEmptyRect(frame) || ![nativeList.accessibilityVisibleRows containsObject:far]) {
        return false;
    }
    const auto descriptionsBeforeHit = described;
    const auto listFrame             = nativeList.accessibilityFrame;
    if ([view accessibilityHitTest:NSMakePoint(NSMidX(frame), NSMidY(frame))] != far ||
        [view accessibilityHitTest:NSMakePoint(NSMaxX(listFrame) - 1, NSMidY(frame))] !=
            nativeList ||
        described != descriptionsBeforeHit || ![far accessibilityPerformPress] ||
        activated != 150000) {
        return false;
    }
    list.SetEnabled(false);
    const bool disabled =
        !far.isAccessibilityEnabled && ![far accessibilityPerformPress] && !action.handler();
    list.SetEnabled(true);
    return disabled &&
           list.SetItems(
               1, [] { return std::make_shared<Label>(); }, [](Element&, std::size_t) {}) &&
           !first.isAccessibilityElement && !far.isAccessibilityElement &&
           ![far accessibilityPerformPress] && !action.handler() &&
           nativeList.accessibilityRowCount == 1 && nativeList.accessibilityRows[0] != first &&
           activated == 150000;
}

/**
 * @brief Verify native UTF-16 range reads and measure metadata cost for a large editor.
 * @param window Live platform window supplying semantic snapshots.
 * @param field Public editor mounted in the content view.
 * @param native Native accessibility wrapper for the editor.
 * @param secret Native wrapper for a password field.
 * @return True when native accessors can read public text and preserve password privacy.
 */
bool CheckLargeAccessibleText(
    Window&             window,
    TextField&          field,
    id<NSAccessibility> native,
    id<NSAccessibility> secret) {
    auto document = Benchmark::BuildLargeEditorDocument({});
    document.text_ += "A😎Z";
    if (!field.SetMultiline(true) || !field.SetText(document.text_)) {
        return false;
    }
    auto*      expected = [[NSString alloc] initWithBytes:document.text_.data()
                                              length:document.text_.size()
                                            encoding:NSUTF8StringEncoding];
    const auto units    = expected.length;
    if (!expected || units < 4) {
        return false;
    }
    [native setAccessibilityFocused:YES];
    const auto range = NSMakeRange(units - 3, 2);
    field.SetSelection(units - 1, units - 3);

    const auto  metadata = window.QueryAccessibilityNode(field, AccessibilityQuery::METADATA);
    const auto  full     = window.GetAccessibilityNode(field);
    const auto* value    = full ? std::get_if<std::string>(&full->value_) : nullptr;
    if (!metadata || !metadata->text_ || metadata->text_->length_ != units ||
        !std::holds_alternative<std::monostate>(metadata->value_) || !value ||
        *value != document.text_ ||
        native.accessibilityNumberOfCharacters != static_cast<NSInteger>(units) ||
        !NSEqualRanges(native.accessibilitySelectedTextRange, range) ||
        ![native.accessibilitySelectedText isEqual:@"😎"] ||
        ![[native accessibilityStringForRange:range] isEqual:@"😎"] ||
        [native accessibilityStringForRange:NSMakeRange(units, 1)] ||
        ![native.accessibilityValue isEqual:expected] || secret.accessibilityNumberOfCharacters ||
        secret.accessibilitySelectedText ||
        [secret accessibilityStringForRange:NSMakeRange(0, 1)]) {
        return false;
    }

    [native setAccessibilitySelectedTextRange:NSMakeRange(0, 0)];
    if (!NSEqualRanges(native.accessibilitySelectedTextRange, NSMakeRange(0, 0))) {
        return false;
    }
    [native setAccessibilitySelectedTextRange:NSMakeRange(range.location + 1, 1)];
    [native setAccessibilitySelectedTextRange:NSMakeRange(units, 1)];
    const auto frame = [native accessibilityFrameForRange:range];
    const auto caret = [native accessibilityFrameForRange:NSMakeRange(units - 1, 0)];
    if (!NSEqualRanges(native.accessibilitySelectedTextRange, range) || NSIsEmptyRect(frame) ||
        NSIsEmptyRect(caret) || !NSContainsRect(native.accessibilityFrame, frame) ||
        !NSContainsRect(native.accessibilityFrame, caret) ||
        !NSIsEmptyRect([native accessibilityFrameForRange:NSMakeRange(0, 1)]) ||
        !NSIsEmptyRect([native accessibilityFrameForRange:NSMakeRange(units, 1)]) ||
        !NSIsEmptyRect([secret accessibilityFrameForRange:NSMakeRange(0, 1)]) ||
        [secret isAccessibilitySelectorAllowed:@selector(setAccessibilitySelectedTextRange:)] ||
        ![native isAccessibilitySelectorAllowed:@selector(setAccessibilitySelectedTextRange:)]) {
        return false;
    }
    field.SetEnabled(false);
    [native setAccessibilitySelectedTextRange:NSMakeRange(0, 0)];
    const bool blocked =
        NSEqualRanges(native.accessibilitySelectedTextRange, range) &&
        ![native isAccessibilitySelectorAllowed:@selector(setAccessibilitySelectedTextRange:)];
    field.SetEnabled(true);
    if (!blocked) {
        return false;
    }

    const auto firstLine  = [native accessibilityRangeForLine:0];
    const auto nextLine   = [native accessibilityRangeForLine:1];
    const auto firstBreak = [expected rangeOfString:@"\n"].location;
    if (firstLine.location != 0 || firstLine.length == 0 || firstLine.length >= firstBreak ||
        nextLine.location != NSMaxRange(firstLine) ||
        [native accessibilityLineForIndex:static_cast<NSInteger>(nextLine.location)] != 1 ||
        [native accessibilityLineForIndex:static_cast<NSInteger>(units + 1)] != NSNotFound ||
        [secret accessibilityRangeForLine:0].location != NSNotFound ||
        [secret isAccessibilitySelectorAllowed:@selector(accessibilityLineForIndex:)]) {
        return false;
    }
    [native setAccessibilitySelectedTextRange:NSMakeRange(nextLine.location, 0)];
    if (native.accessibilityInsertionPointLineNumber != 1) {
        return false;
    }

    const auto start  = Window::Clock::now();
    const auto number =
        [native accessibilityLineForIndex:static_cast<NSInteger>(range.location)];
    const auto initialMs =
        std::chrono::duration<double, std::milli>(Window::Clock::now() - start).count();
    const auto lastLine = [native accessibilityRangeForLine:number];
    if (number == NSNotFound || !NSLocationInRange(range.location, lastLine) ||
        NSMaxRange(lastLine) != units) {
        return false;
    }
    std::array<double, 64> lineSamples{};
    for (auto& sample : lineSamples) {
        const auto begin = Window::Clock::now();
        const auto line  = [native accessibilityRangeForLine:number];
        sample = std::chrono::duration<double, std::micro>(Window::Clock::now() - begin).count();
        if (!NSEqualRanges(line, lastLine)) {
            return false;
        }
    }
    std::ranges::sort(lineSamples);
    std::cout << "Accessibility distant visual line, index build " << initialMs
              << " ms, repeated range p95 " << lineSamples[60] << " us\n";

    constexpr std::size_t kSamples = 64;
    for (const auto query : {AccessibilityQuery::FULL, AccessibilityQuery::METADATA}) {
        std::array<double, kSamples> samples{};
        for (auto& sample : samples) {
            const auto begin = Window::Clock::now();
            const auto node  = window.QueryAccessibilityNode(field, query);
            sample =
                std::chrono::duration<double, std::micro>(Window::Clock::now() - begin).count();
            if (!node || !node->text_ || node->text_->length_ != units ||
                (query == AccessibilityQuery::FULL) !=
                    std::holds_alternative<std::string>(node->value_)) {
                return false;
            }
        }
        std::ranges::sort(samples);
        std::cout << "Accessibility " << (query == AccessibilityQuery::FULL ? "full" : "metadata")
                  << " (us) p50 " << samples[kSamples / 2] << " p95 "
                  << samples[kSamples * 95 / 100 - 1] << '\n';
    }
    return true;
}
}

/**
 * @brief Verify native accessibility semantics, focus, actions, clipping and stale handles.
 * @param app Application creating the AppKit window.
 * @return True if the AppKit view reflects the live Skia scene and routes valid actions.
 */
bool CheckAppKitAccessibility(Application& app) {
    using namespace std::chrono_literals;
    @autoreleasepool {
        auto window = app.OpenWindow(
            {.title_       = "NXR accessibility check",
             .width_       = 420,
             .height_      = 352,
             .render_mode_ = RenderMode::CPU});
        auto               root          = std::make_shared<ElementGroup>();
        auto               label         = std::make_shared<Label>("Preferences");
        auto               button        = std::make_shared<Button>("Apply");
        auto               check         = std::make_shared<CheckBox>("Remember");
        auto               field         = std::make_shared<TextField>();
        auto               password      = std::make_shared<TextField>();
        auto               below         = std::make_shared<Button>("Outside viewport");
        auto               underneath    = std::make_shared<Button>("Underneath");
        auto               list          = std::make_shared<ListView>();
        auto combo = std::make_shared<ComboBox>();
        auto image = std::make_shared<ImageView>();
        auto slider = std::make_shared<Slider>();
        auto progress = std::make_shared<ProgressBar>();
        slider->SetValue(.25f);
        progress->SetValue(.25f);
        std::size_t        rowActivated  = 0;
        std::size_t        bound         = 0;
        std::size_t        describedRows = 0;
        std::vector<float> heights(200000, 24.f);
        for (std::size_t row = 1; row < heights.size(); row += 2) {
            heights[row] = 35.f;
        }
        button->SetZIndex(2);
        list->SetAccessibleRows(
            [&](std::size_t row) {
                ++describedRows;
                return "Row " + std::to_string(row);
            },
            [&](std::size_t row) { rowActivated = row; });
        if (!window || !label->SetSize(SkSize::Make(200, 32)) ||
            !button->SetSize(SkSize::Make(160, 32)) || !check->SetSize(SkSize::Make(160, 32)) ||
            !field->SetSize(SkSize::Make(180, 32)) || !password->SetSize(SkSize::Make(180, 32)) ||
            !field->SetText("Visible content") ||
            !password->SetInputType(TextField::InputType::PASSWORD) ||
            !password->SetText("hidden content") ||
            !field->SetAttribute("accessibility-label", "Notes") ||
            !password->SetAttribute("accessibility-label", "Secret") ||
            !below->SetAttribute("position", "absolute") || !below->SetAttribute("top", "580") ||
            !underneath->SetAttribute("position", "absolute") ||
            !underneath->SetAttribute("top", "32") || !underneath->SetSize(SkSize::Make(160, 32)) ||
            !below->SetSize(SkSize::Make(150, 32)) || !root->AddChild(label) ||
            !root->AddChild(button) || !root->AddChild(check) || !root->AddChild(field) ||
            !root->AddChild(password) || !root->AddChild(below) ||
            !list->SetSize(SkSize::Make(240, 90)) || !list->SetRowHeight(24) ||
            !list->SetAttribute("accessibility-label", "Virtual rows") ||
            !list->SetSizedItems(
                heights,
                [] { return std::make_shared<Label>(); },
                [&](Element&, std::size_t) { ++bound; }) ||
            !root->AddChild(list) || !root->AddChild(underneath) ||
            !slider->SetSize({160, 28}) || !progress->SetSize({160, 28}) ||
            !slider->SetAttribute("accessibility-label", "Volume") ||
            !progress->SetAttribute("accessibility-label", "Transfer") ||
            !root->AddChild(slider) || !root->AddChild(progress) ||
            !combo->SetSize({140, 30}) || !combo->SetAttribute("position", "absolute") ||
            !combo->SetAttribute("left", "260") || !combo->SetAttribute("top", "10") ||
            !combo->SetItems({"Light", "Dark"}) || !combo->SetSelectedIndex(1) ||
            !combo->SetAttribute("accessibility-label", "Theme") ||
            !image->SetSize({40, 30}) || !image->SetAttribute("position", "absolute") ||
            !image->SetAttribute("left", "260") || !image->SetAttribute("top", "60") ||
            !image->SetAttribute("accessibility-label", "Logo") ||
            !root->AddChild(combo) || !root->AddChild(image)) {
            return false;
        }
#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        auto tree = std::make_shared<TreeTableView>();
        constexpr TreeNode nodes[] = {{100,0,true}, {22,1}, {23,1}, {77,0}};
        if (!tree->SetNodes(nodes) || !tree->SetColumns({{"Name", 130}}) ||
            !tree->SetSize({140, 160}) || !tree->SetAttribute("position", "absolute") ||
            !tree->SetAttribute("left", "260") || !tree->SetAttribute("top", "106") ||
            !tree->SetAttribute("accessibility-label", "Outline") || !root->AddChild(tree)) return false;
#endif
        auto      host   = ElementHost::Attach(window, root);
        NSWindow* native = nil;
        for (NSWindow* candidate in NSApp.windows) {
            if ([candidate.title isEqualToString:@"NXR accessibility check"]) {
                native = candidate;
                break;
            }
        }
        auto* view = native.contentView;
        if (!host || !view) {
            return false;
        }
        [native makeKeyAndOrderFront:nil];
        const auto deadline = Window::Clock::now() + 2s;
        while ((!native.keyWindow || button->GetBounds().isEmpty()) &&
               Window::Clock::now() < deadline && app.Pump(15ms)) {
        }
        if (!native.keyWindow || button->GetBounds().isEmpty()) {
            return false;
        }

#if !defined(XOS_UI_DISABLE_VIEW_TREE_TABLE_VIEW)
        auto outline = FindControl(view, @"Outline");
        if (![outline.accessibilityRole isEqual:NSAccessibilityOutlineRole] ||
            outline.accessibilityRowCount != 4) return false;
        id<NSAccessibility> folder = outline.accessibilityRows[0];
        id<NSAccessibility> leaf = outline.accessibilityRows[1];
        if (!folder.isAccessibilityDisclosed || !folder.isAccessibilityExpanded ||
            folder.accessibilityDisclosureLevel != 0 || leaf.accessibilityDisclosureLevel != 1 ||
            [leaf isAccessibilitySelectorAllowed:@selector(setAccessibilityDisclosed:)]) return false;
        [folder setAccessibilityDisclosed:NO];
        if (leaf.isAccessibilityElement || folder.isAccessibilityElement ||
            outline.accessibilityRowCount != 2 || tree->IsExpanded(100)) return false;
        id<NSAccessibility> closed = outline.accessibilityRows[0];
        [closed setAccessibilityExpanded:YES];
        if (outline.accessibilityRowCount != 4 || !tree->IsExpanded(100)) return false;
#endif
        auto apply      = FindControl(view, @"Apply");
        auto remember   = FindControl(view, @"Remember");
        auto notes      = FindControl(view, @"Notes");
        auto secret     = FindControl(view, @"Secret");
        auto picture = FindControl(view, @"Logo");
        auto choice = FindControl(view, @"Theme");
        if (![picture.accessibilityRole isEqual:NSAccessibilityImageRole] ||
            ![choice.accessibilityRole isEqual:NSAccessibilityPopUpButtonRole] ||
            ![choice.accessibilityValue isEqual:@"Dark"] || [choice isAccessibilityExpanded] ||
            ![choice accessibilityPerformPress] || ![choice isAccessibilityExpanded]) return false;
        [choice setAccessibilityExpanded:NO];
        if ([choice isAccessibilityExpanded] || ![choice.accessibilityValue isEqual:@"Dark"]) return false;
        auto volume = FindControl(view, @"Volume");
        auto transfer = FindControl(view, @"Transfer");
        if (![volume.accessibilityRole isEqual:NSAccessibilitySliderRole] ||
            ![transfer.accessibilityRole isEqual:NSAccessibilityProgressIndicatorRole] ||
            ![volume.accessibilityMinValue isEqual:@0] || ![volume.accessibilityMaxValue isEqual:@1] ||
            ![volume.accessibilityValue isEqual:@0.25] || ![transfer.accessibilityValue isEqual:@0.25]) {
            return false;
        }
        [transfer setAccessibilityValue:@0.75];
        [volume setAccessibilityValue:@0.75];
        if (progress->GetValue() != .25f || slider->GetValue() != .75f ||
            ![volume accessibilityPerformIncrement] || slider->GetValue() <= .75f ||
            ![volume accessibilityPerformDecrement] || slider->GetValue() != .75f) return false;
        bool foundLabel = false;
        for (id<NSAccessibility> child in view.accessibilityChildren) {
            if ([child.accessibilityRole isEqualToString:NSAccessibilityStaticTextRole] &&
                [child.accessibilityValue isEqual:@"Preferences"]) {
                foundLabel = true;
            }
        }
        const bool described =
            foundLabel && [apply.accessibilityRole isEqualToString:NSAccessibilityButtonRole] &&
            [remember.accessibilityRole isEqualToString:NSAccessibilityCheckBoxRole] &&
            [remember.accessibilityValue isEqual:@NO] &&
            [notes.accessibilityValue isEqual:@"Visible content"] &&
            [secret.accessibilitySubrole isEqualToString:NSAccessibilitySecureTextFieldSubrole] &&
            !secret.accessibilityValue && !FindControl(view, @"Outside viewport");

        const auto bounds      = button->GetBounds();
        const auto expected    = [native convertRectToScreen:[view convertRect:NSMakeRect(
                                                                                bounds.x(),
                                                                                bounds.y(),
                                                                                bounds.width(),
                                                                                bounds.height())
                                                                     toView:nil]];
        const auto frame       = apply.accessibilityFrame;
        const auto screenPoint = NSMakePoint(NSMidX(expected), NSMidY(expected));
        const id   hit         = [view accessibilityHitTest:screenPoint];
        const bool positioned  = NSEqualRects(frame, expected) && hit == apply &&
                                apply == FindControl(view, @"Apply") &&
                                apply.accessibilityParent == view;
        auto* nativeButton = [NSButton buttonWithTitle:@"Native fixture" target:nil action:nil];
        nativeButton.frame = NSMakeRect(bounds.x(), bounds.y(), bounds.width(), bounds.height());
        [view addSubview:nativeButton];
        id<NSAccessibility> nativeHit = [view accessibilityHitTest:screenPoint];
        const bool nativePriority     = [nativeHit.accessibilityLabel isEqual:@"Native fixture"];
        [nativeButton removeFromSuperview];
        [notes setAccessibilityFocused:YES];
        const bool focused =
            notes.isAccessibilityFocused && view.accessibilityFocusedUIElement == notes;
        [notes setAccessibilityValue:@"Updated 😎"];
        [secret setAccessibilityValue:@"private edit"];
        const bool edited = [notes.accessibilityValue isEqual:@"Updated 😎"] &&
                            secret.accessibilityValue == nil &&
                            password->GetText() == "hidden content" &&
                            host->OnTextInput(MakeTextCommand(TextCommand::UNDO)) &&
                            field->GetText() == "Visible content";

        unsigned clicks = 0;
        button->SetOnClick([&] { ++clicks; });
        const bool activated = [apply accessibilityPerformPress] && clicks == 1 &&
                               [remember accessibilityPerformPress] && check->IsChecked() &&
                               [remember.accessibilityValue isEqual:@YES];
        button->SetEnabled(false);
        const bool disabled =
            !apply.isAccessibilityEnabled && ![apply accessibilityPerformPress] && clicks == 1;
        static_cast<void>(root->RemoveChild(*button));
        const bool invalidated =
            !apply.isAccessibilityElement && ![apply accessibilityPerformPress] &&
            !FindControl(view, @"Apply") && clicks == 1 &&
            [view accessibilityHitTest:screenPoint] == FindControl(view, @"Underneath");
        const bool logicalRows = CheckVirtualRows(view, *list, rowActivated, bound, describedRows);
        const bool textRanges  = CheckLargeAccessibleText(*window, *field, notes, secret) &&
                                root->RemoveChild(*field) && !notes.isAccessibilityElement &&
                                ![notes accessibilityStringForRange:NSMakeRange(0, 1)] &&
                                NSIsEmptyRect([notes accessibilityFrameForRange:NSMakeRange(0, 1)]);
        window->Close();
        if (!described || !positioned || !nativePriority || !focused || !edited || !activated ||
            !disabled || !invalidated || !logicalRows || !textRanges) {
            std::cerr << "AppKit accessibility: described=" << described
                      << " positioned=" << positioned << " native priority=" << nativePriority
                      << " focused=" << focused << " edited=" << edited
                      << " activated=" << activated << " disabled=" << disabled
                      << " invalidated=" << invalidated << " logical rows=" << logicalRows
                      << " text ranges=" << textRanges << '\n';
        }
        return described && positioned && nativePriority && focused && edited && activated &&
               disabled && invalidated && logicalRows && textRanges;
    }
}

}
