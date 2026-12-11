/**
 * @file catalog.cc
 * @brief Supplies editable examples for the public desktop UI controls.
 */

#include "catalog.h"

namespace XOS::UI::Sample {
namespace {

/**
 * @brief XML samples in developer navigation order.
 */
constexpr GallerySpecimen kCatalog[]{
    {"Box Shadow", "Appearance materials glass window elevation inset blur", R"xml(
      <Flex id="sample" width="100%" gap="22" padding="22" max-width="640"
            background="#D8E0E5" corner-radius="14">
        <Label text="Box shadow" font-size="23" font-weight="650" text-color="#1B2830" />
        <Flex flex-direction="row" gap="22" flex-wrap="wrap" padding="10" padding-bottom="30">
          <Flex width="172" height="144" background="#F7FAFB" corner-radius="12"
                justify-content="center" align-items="center" gap="5" border-width="hairline"
                border-color="#CCD7DD"
                box-shadow="0 10px 20px -4px rgba(16,34,45,.36)">
            <Label text="Outer" style="Heading" text-color="#1B2830" />
            <Label text="Soft elevation" style="Caption" text-color="#465C67" />
          </Flex>
          <Flex width="172" height="144" background="#F7FAFB" corner-radius="12"
                justify-content="center" align-items="center" gap="5" border-width="hairline"
                border-color="#CCD7DD"
                box-shadow="0 2px 5px rgba(16,34,45,.25), 0 18px 27px -7px rgba(16,34,45,.48)">
            <Label text="Layered" style="Heading" text-color="#1B2830" />
            <Label text="Two outer shadows" style="Caption" text-color="#465C67" />
          </Flex>
          <Flex width="172" height="144" background="#D8E0E5" corner-radius="12"
                justify-content="center" align-items="center" gap="5"
                box-shadow="inset 0 5px 12px 1px rgba(16,34,45,.40), 0 1px 0 rgba(255,255,255,.65)">
            <Label text="Inset" style="Heading" text-color="#1B2830" />
            <Label text="Inner shading" style="Caption" text-color="#465C67" />
          </Flex>
        </Flex>
      </Flex>)xml"},
    {         "Controls",              "Overview buttons forms switches sliders", R"xml(
      <Flex gap="14" max-width="570">
        <Flex style="Inset">
          <Flex padding-horizontal="14" padding-vertical="11">
            <Label text="Workspace settings" font-size="15" font-weight="650" />
          </Flex>
          <Divider />
          <Flex style="FormRow">
            <Label text="Workspace name" font-weight="560" />
            <TextField text="Field notes" width="196" max-width="57%"
                       accessibility-label="Workspace name" on-text-changed="log" />
          </Flex>
          <Divider />
          <Flex style="FormRow">
            <Label text="Renderer" font-weight="560" />
            <ComboBox width="196" max-width="57%" items="Automatic|CPU|GPU" selected-index="0"
                      accessibility-label="Renderer" on-selection-changed="log" />
          </Flex>
          <Divider />
          <Flex style="FormRow">
            <Label text="Live preview" font-weight="560" />
            <Switch width="40" height="24" accessibility-label="Live preview"
                    checked="true" on-checked-changed="log" />
          </Flex>
          <Divider />
          <Flex style="FormRow">
            <Label text="Preview scale" font-weight="560" />
            <Slider width="196" height="24" max-width="57%" value="0.61"
                    accessibility-label="Preview scale" on-value-changed="log" />
          </Flex>
          <Divider />
          <Flex style="FormRow" background="@color/shell">
            <CheckBox text="Include settings in export" on-checked-changed="log" />
            <Flex flex-direction="row" gap="6">
              <Button style="DesktopQuiet" text="Cancel" on-click="log" />
              <Button id="sample" style="DesktopPrimary" text="Save changes" on-click="log" />
            </Flex>
          </Flex>
        </Flex>
      </Flex>)xml"},
    {           "Button",                                   "Inputs ImageButton", R"xml(
      <Flex style="Inset" gap="14" padding="16" max-width="620">
        <Label style="Heading" text="Button variants" />
        <Flex flex-direction="row" flex-wrap="wrap" gap="8">
          <Button id="sample" style="DesktopPrimary" text="Run action" on-click="log" />
          <Button text="Secondary" on-click="log" />
          <Button style="DesktopQuiet" text="Quiet" on-click="log" />
          <Button text="Disabled" enabled="false" />
        </Flex>
        <Divider />
        <ImageButton text="Search" icon-size="12" align-self="start"
                     svg-icon-src="search.svg" on-click="log" />
      </Flex>)xml"},
    {        "TextField", "Inputs EditText single multiline number password IME", R"xml(
      <Flex gap="8" width="100%" max-width="348">
        <TextField id="sample" placeholder="Text · try IME or emoji"
                   max-length="160" on-submit="log" on-text-changed="log" />
        <TextField input-type="number" placeholder="Number"
                   max-length="48" on-text-changed="log" />
        <TextField input-type="password" placeholder="Password"
                   max-length="48" on-text-changed="redact" />
        <TextField text="Unavailable setting" enabled="false" />
        <TextField height="88" multiline="true" placeholder="Multiline text"
                   max-length="160" on-text-changed="log" />
      </Flex>)xml"},
    {         "RichText",               "Text inline image formatted selectable", R"xml(
      <RichText id="sample" style="Inset" max-width="430" padding="20"
                text-color="@color/ink" on-selection-changed="log">
        <Run text="Coastal field notes" font-size="24" bold="true" />
        <Break />
        <Break />
        <Run text="At low tide, " />
        <Image src="../chat/assets/coast.jpg" width="92" alt="[coast at low tide]" />
        <Run text=" the rock pools open up along the shore." />
        <Break />
        <Break />
        <Run text="Updated route" color="@color/accent" bold="true" underline="true" />
        <Run text=" · " />
        <Run text="old trail" strikethrough="true" />
        <Run text=" · Drag to select and copy." italic="true" />
      </RichText>)xml"},
    {       "RichEditor",            "Text rich editor selection formatting IME", R"xml(
      <RichEditor id="sample" width="100%" height="194" vertical-scrollbar="true"
                  delta='{"ops":[{"insert":"Field notes","attributes":{"bold":true}},{"insert":"\n","attributes":{"header":2}},{"insert":"Select or edit this text. "},{"insert":"The editor supports formatted runs.","attributes":{"italic":true}},{"insert":"\n"}]}' />
      )xml"},
    {     "MarkdownView",        "Text CommonMark GFM document reading", R"xml(
      <ScrollView width="100%" max-width="530" height="392" style="Inset">
        <MarkdownView id="sample" src="markdown-example.md" padding="20"
                      on-link-activated="log" />
      </ScrollView>)xml"},
    {   "MarkdownEditor",        "Text Markdown source editor", R"xml(
      <MarkdownEditor id="sample" width="100%" height="360"
                      src="markdown-example.md" on-markdown-edited="log" />)xml"},
    {          "Console",                           "Text terminal input output", R"xml(
      <Console id="sample" width="100%" height="190" prompt="› " placeholder="Enter a command" />)xml"},
    {   "sublime-editor",         "Text source code editing line numbers syntax", R"xml(
      <sublime-editor id="sample" width="100%" height="210" line-numbers="true" language="cpp"
                      text="int main() {&#10;    return 0;&#10;}&#10;" />)xml"},
    {         "ComboBox",                               "Inputs select dropdown", R"xml(
      <ComboBox id="sample" width="172" selected-index="1"
                items="Automatic (use the system's recommended renderer)|CPU|GPU" popup-max-height="160"
                on-selection-changed="log" />)xml"},
    {         "CheckBox",                                               "Inputs", R"xml(
      <Flex gap="12">
        <CheckBox id="sample" text="Include workspace settings" text-color="@color/ink"
                  checked="true" on-checked-changed="log" />
        <CheckBox text="Disabled" text-color="@color/muted" enabled="false" />
      </Flex>)xml"},
    {      "RadioButton",                                    "Inputs RadioGroup", R"xml(
      <RadioGroup id="sample" gap="12">
        <RadioButton group="render-mode" text-color="@color/ink" text="Automatic" checked="true"
                     on-checked-changed="log" />
        <RadioButton group="render-mode" text-color="@color/ink" text="Manual"
                     on-checked-changed="log" />
      </RadioGroup>)xml"},
    {           "Switch",                                        "Inputs toggle", R"xml(
      <Flex gap="10" max-width="340">
        <Switch id="sample" text="Live preview" checked="true" on-checked-changed="log" />
        <Switch text="Show whitespace" on-checked-changed="log" />
        <Switch text="Sync across devices" enabled="false" />
      </Flex>)xml"},
    {           "Slider",                                       "Inputs SeekBar", R"xml(
      <Slider id="sample" width="280" height="23" value="0.45"
              progress-color="@color/accent" track-color="@color/line" on-value-changed="log" />)xml"},
    {          "SpinBox",                                       "Inputs integer", R"xml(
      <SpinBox id="sample" width="152" range="-20 120" value="24" step="2"
               on-value-changed="log" />)xml"},
    {    "DoubleSpinBox",                                       "Inputs decimal", R"xml(
      <DoubleSpinBox id="sample" width="152" range="-2 12" value="1.25" step="0.25"
                     on-value-changed="log" />)xml"},
    {       "DatePicker",                                          "Dates input", R"xml(
      <DatePicker id="sample" width="208" date="2028-02-29"
                  minimum-date="2028-02-01" maximum-date="2028-12-31"
                  on-date-changed="log" on-date-input-invalid="log" on-clear="log" />)xml"},
    {  "DateRangePicker",                                    "Dates range input", R"xml(
      <DateRangePicker id="sample" width="258"
                       date-range="2028-02-26|2028-03-05" minimum-date="2028-02-01"
                       maximum-date="2028-12-31" disabled-dates="2028-03-01"
                       on-date-range-changed="log" on-date-range-input-invalid="log"
                       on-clear="log" />)xml"},
    {     "CalendarView",                                          "Dates month", R"xml(
      <CalendarView id="sample" date="2028-02-29" minimum-date="2028-02-01"
                    maximum-date="2028-12-31" on-date-changed="log" on-date-selected="log" />)xml"},
    {"Carousel", "Display slides gallery image animation drag", R"xml(
      <Carousel id="sample" width="100%" height="294" max-width="620" corner-radius="12"
                background="#182630" show-arrow="true" dot-type="line"
                draggable="true" on-current-changed="log">
        <Flex width="100%" height="100%">
          <ImageView width="100%" height="100%" object-fit="cover"
                     src="../chat/assets/coast.jpg" accessibility-label="A path along a rocky coast" />
        </Flex>
        <Flex width="100%" height="100%" background="#253B3E" justify-content="center"
              padding-horizontal="72" gap="8">
          <Label text="Along the headland" font-size="23" font-weight="600" text-color="#F2F7F6" />
          <Label text="Follow the shoreline path to the lookout." wrap="true" text-color="#D1E2DF" />
        </Flex>
        <Flex width="100%" height="100%" background="#324158" justify-content="center"
              padding-horizontal="72" gap="8">
          <Label text="Across the bay" font-size="23" font-weight="600" text-color="#F1F5FD" />
          <Label text="See the offshore islands from the eastern point." wrap="true" text-color="#DAE5F5" />
        </Flex>
      </Carousel>)xml"},
    {"Charts", "Data visualization line area grouped column scatter", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Weekly order volume"
              wheel-zoom="true" on-item-activated="log" on-legend-changed="log" />)xml"},
    {"Charts Donut", "Data visualization pie doughnut", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Orders by channel"
              on-item-activated="log" on-legend-changed="log" />)xml"},
    {"Charts Scatter", "Data visualization correlation", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Response time and payload size"
              wheel-zoom="true" on-item-activated="log" on-legend-changed="log" />)xml"},
    {"Charts Line", "Data visualization line trend", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Weekly orders" wheel-zoom="true"
              on-item-activated="log" />)xml"},
    {"Charts Area", "Data visualization area time series", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Processing volume" wheel-zoom="true"
              on-item-activated="log" />)xml"},
    {"Charts Bars", "Data visualization vertical columns", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Online orders" wheel-zoom="true"
              on-item-activated="log" />)xml"},
    {"Charts Pie", "Data visualization pie distribution", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Orders by channel"
              on-item-activated="log" />)xml"},
    {"Charts Radar", "Data visualization radar multivariate profile", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Experience by platform"
              on-item-activated="log" />)xml"},
    {"Charts Gauge", "Data visualization gauge meter", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="System capacity"
              on-item-activated="log" />)xml"},
    {"Charts Tree", "Data visualization tree hierarchy", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Workspace structure"
              on-item-activated="log" />)xml"},
    {"Charts Treemap", "Data visualization treemap hierarchy weights", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Repository footprint"
              on-item-activated="log" />)xml"},
    {"Charts Graph", "Data visualization graph network relationships", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Service dependencies"
              on-item-activated="log" />)xml"},
    {"Charts Chord", "Data visualization chord relationship weights", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Regional exchanges"
              on-item-activated="log" />)xml"},
    {"Charts Sankey", "Data visualization sankey flows", R"xml(
      <Charts id="sample" width="100%" height="316" style="Inset" title="Customer journey"
              on-item-activated="log" />)xml"},
    {         "ListView",                    "Layout RecyclerView virtual 50000", R"xml(
      <ListView id="sample" style="Inset" height="315"
                scrollbar-thumb-color="@color/scroll-thumb" />)xml"},
    {         "TreeView",                 "Layout outline files folders virtual", R"xml(
      <Flex width="300" gap="8">
        <Flex flex-direction="row" gap="6">
          <TextField id="tree-query" placeholder="Find a node" flex-grow="1"
                     on-key-command="tree-search-key" />
          <Button text="Find next" width="86" on-click="tree-search" />
        </Flex>
        <TreeView id="sample" style="Inset" height="294" width="300" drag-enabled="true" multi-select="true"
                  on-selection-changed="log" on-selection-set-changed="log" on-node-moved="log"
                  on-node-found="log" on-search-miss="log" />
      </Flex>)xml"},
    {       "ScrollView",                              "Layout nested scrollbar", R"xml(
      <ScrollView id="sample" style="Inset" height="229" scrollbar-thumb-color="@color/scroll-thumb">
        <Flex padding="16" gap="18">
          <Label style="Heading" text="Scrollable content" />
          <Label style="Body" text="Wheel, trackpad or drag the scrollbar." />
          <View height="180" background="@color/highlight" corner-radius="6" />
          <Label style="Body" text="The last item" />
        </Flex>
      </ScrollView>)xml"},
    {        "ScrollBar",                                        "Layout scroll", R"xml(
      <ScrollBar id="sample" width="16" height="250" content-size="800" viewport-size="250"
                 offset="125" thumb-color="@color/accent" track-color="@color/line"
                 on-scroll-changed="log" />)xml"},
    {          "TabView",                                       "Layout TabPage", R"xml(
      <TabView id="sample" style="Inset" height="164" selected-index="0" on-selection-changed="log">
        <TabPage title="Overview" padding="14">
          <Label style="Body" text="Overview page" />
        </TabPage>
        <TabPage title="Details" padding="14">
          <TextField height="27" placeholder="Page state is retained"
                     max-length="80" on-text-changed="log" />
        </TabPage>
      </TabView>)xml"},
    {      "StackedView",                                         "Layout pages", R"xml(
      <Flex gap="12">
        <Button text="Switch page" width="135" on-click="switch-page" />
        <StackedView id="sample" style="Inset" height="136" current-index="0" on-current-changed="log">
          <Flex padding="14"><Label style="Body" text="First page" /></Flex>
          <Flex padding="14"><Label style="Body" text="Second page" /></Flex>
        </StackedView>
      </Flex>)xml"},
    {        "SplitView",                                     "Layout SplitPane", R"xml(
      <SplitView id="sample" style="Inset" height="196" divider-size="6"
                 divider-color="@color/line" active-divider-color="@color/accent"
                 on-divider-moved="log">
        <SplitPane weight="1" minimum-size="96" padding="14">
          <Label style="Body" text="Left pane" />
        </SplitPane>
        <SplitPane weight="2" minimum-size="96" padding="14" background="@color/highlight">
          <Label style="Body" text="Right pane" />
        </SplitPane>
      </SplitView>)xml"},
    {     "ElementGroup",              "Layout Flex LinearLayout ViewGroup Yoga", R"xml(
      <ElementGroup id="sample" style="Inset" width="100%" height="136" padding="14"
                    gap="10" flex-direction="row">
        <View width="58" height="52" background="@color/accent" corner-radius="5" />
        <View flex-grow="1" height="52" background="@color/highlight" corner-radius="5" />
      </ElementGroup>)xml"},
    {          "Element",                                     "Layout View base", R"xml(
      <Element id="sample" width="186" height="94" background="@color/highlight"
               border-width="1" border-color="@color/accent" corner-radius="10"
               on-pointer-down="log" />)xml"},
    {"ColorPickerWindow",                           "Overlays color picker well", R"xml(
      <Button id="sample" style="DesktopPrimary" text="Choose color" width="146"
              height="28" on-click="color-picker" />)xml"},
    {"FilePickerWindow", "Overlays files folders open save", R"xml(
      <Button id="sample" style="DesktopPrimary" text="Browse files" width="146"
              height="28" on-click="file-picker" />)xml"},
    {       "MenuWindow",                                "Overlays menu submenu", R"xml(
      <Button id="sample" text="Open menu" width="120" on-click="menu" />)xml"},
    {            "Popup",                                             "Overlays", R"xml(
      <Flex width="316" gap="6">
        <Button id="sample" text="Edit image details" width="160" height="26" on-click="popup"
                normal-background="@color/field" hover-background="@color/hover"
                transition="100ms ease-out" />
        <ImageView width="100%" height="148" object-fit="cover" corner-radius="10" clip-to-outline="true"
                   src="../chat/assets/coast.jpg" />
      </Flex>)xml"},
    {           "Dialog",                                      "Overlays window", R"xml(
      <Button id="sample" style="DesktopPrimary" text="Open modal dialog" width="188"
              height="28" on-click="dialog" />)xml"},
    {       "MessageBox",                                       "Overlays alert", R"xml(
      <Button id="sample" style="DesktopPrimary" text="Open confirmation" width="186"
              height="28" on-click="message" />)xml"},
    {            "Label",                                     "Display TextView", R"xml(
      <Flex gap="12">
        <Label id="sample" style="Body" width="220"
               text="Single-line text is truncated to fit the available width." />
        <Label width="220" mode="url" text="https://example.com/documentation" />
        <Label mode="email" text="Email support" link-target="support@example.com" />
      </Flex>)xml"},
    {          "Divider",                                    "Display separator", R"xml(
      <Flex gap="14">
        <Label style="Body" text="First section" />
        <Divider id="sample" width="100%" height="1" background="@color/line" />
        <Label style="Body" text="Second section" />
      </Flex>)xml"},
    {      "ProgressBar",                                     "Display progress", R"xml(
      <Flex gap="12">
        <ProgressBar id="sample" width="260" height="12" value="0.62"
                     progress-color="@color/accent" track-color="@color/line" />
        <Slider width="260" height="28" value="0.62" progress-color="@color/accent"
                track-color="@color/line" on-value-changed="progress" />
      </Flex>)xml"},
    {"ActivityIndicator",                            "Display spinner animation", R"xml(
      <Flex gap="16" flex-direction="row" align-items="center">
        <ActivityIndicator id="sample" width="23" height="23" color="@color/accent" />
        <Button text="Toggle running" width="150" on-click="toggle-indicator" />
      </Flex>)xml"},
    {        "ImageView",                                 "Display bitmap image", R"xml(
      <ImageView id="sample" width="100%" height="264" corner-radius="10" clip-to-outline="true"
                 src="../chat/assets/coast.jpg" />)xml"},
    {          "GifView",                                  "Play animated GIF", R"xml(
      <GifView id="sample" width="168" height="168" src="../assets/gif-demo.gif"
               loop="true" autoplay="true" object-fit="contain" />)xml"},
    {          "SvgView",                                  "Display vector icon", R"xml(
      <SvgView id="sample" width="128" height="128" src="../assets/mark.svg" />)xml"},
    {       "LottieView",                            "Display Skottie animation", R"xml(
      <LottieView id="sample" width="220" height="156" src="../assets/pulse.json"
                  autoplay="true" loop="true" />)xml"},
    {       "CanvasView",                                  "Display custom Skia", R"xml(
      <CanvasView id="sample" width="304" height="184" on-pointer-down="log" />)xml"},
    {      "CanvasBoard",                               "Draw on demand", R"xml(
      <Flex gap="8">
        <Flex flex-direction="row" gap="6">
          <Button text="Draw" on-click="board-draw" />
          <Button text="Clear" on-click="board-clear" />
        </Flex>
        <CanvasBoard id="sample" width="304" height="184" layer-cache="true" />
      </Flex>)xml"},
    {          "WebView",                               "Display browser native", R"xml(
      <Flex width="100%" gap="10">
        <Button text="Skia button" style="DesktopPrimary" height="27" on-click="log" />
        <WebView id="sample" width="100%" height="210" />
      </Flex>)xml"},
};

}

/**
 * @brief Expose the static XML fixture declarations to the workbench.
 * @return Catalog in navigation order.
 */
std::span<const GallerySpecimen> GetGalleryCatalog() noexcept {
    return kCatalog;
}

}
