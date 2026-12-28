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
            background="@color/hover" corner-radius="14" hover-background="@color/hover"
            pressed-background="@color/pressed" disabled-opacity="0.55">
        <Label text="Box shadow" font-size="23" font-weight="650" text-color="@color/ink" />
        <Flex flex-direction="row" gap="22" flex-wrap="wrap" padding="10" padding-bottom="30">
          <Flex width="160" height="140" background="@color/panel" corner-radius="12"
                justify-content="center" align-items="center" gap="5" border-width="hairline"
                border-color="@color/field-line"
                box-shadow="0 10px 20px -4px rgba(0,0,0,.36)">
            <Label text="Outer" style="Heading" text-color="@color/ink" />
            <Label text="Soft elevation" style="Caption" text-color="@color/muted" />
          </Flex>
          <Flex width="160" height="140" background="@color/panel" corner-radius="12"
                justify-content="center" align-items="center" gap="5" border-width="hairline"
                border-color="@color/field-line"
                box-shadow="0 2px 5px rgba(0,0,0,.25), 0 18px 27px -7px rgba(0,0,0,.48)">
            <Label text="Layered" style="Heading" text-color="@color/ink" />
            <Label text="Two outer shadows" style="Caption" text-color="@color/muted" />
          </Flex>
          <Flex width="160" height="140" background="@color/hover" corner-radius="12"
                justify-content="center" align-items="center" gap="5"
                box-shadow="inset 0 5px 12px 1px rgba(0,0,0,.40), 0 1px 0 rgba(255,255,255,.18)">
            <Label text="Inset" style="Heading" text-color="@color/ink" />
            <Label text="Inner shading" style="Caption" text-color="@color/muted" />
          </Flex>
        </Flex>
      </Flex>)xml"},
    {         "Controls",              "Overview buttons forms switches sliders", R"xml(
      <Flex style="Inset" max-width="680">
          <Flex flex-direction="row" padding="20" gap="12" align-items="center">
            <SvgView width="40" height="40" src="workspace.svg" />
            <Flex gap="3" flex-grow="1" min-width="0">
              <Label text="Workspace settings" font-size="16" font-weight="650" />
              <Label id="workspace-status" text="Rendering and live preview" style="Caption" />
            </Flex>
          </Flex>
          <Divider margin-horizontal="20" />
          <Flex style="FormRow">
            <Label text="Workspace name" font-size="13" font-weight="500" />
            <TextField id="workspace-name" text="Field notes" width="200" height="32" max-width="57%"
                       accessibility-label="Workspace name" on-text-changed="workspace-edit" />
          </Flex>
          <Divider margin-horizontal="20" />
          <Flex style="FormRow">
            <Label text="Renderer" font-size="13" font-weight="500" />
            <ComboBox id="workspace-renderer" width="200" height="32" max-width="57%" items="Automatic|CPU|GPU" selected-index="0"
                      accessibility-label="Renderer" on-selection-changed="workspace-edit" />
          </Flex>
          <Divider margin-horizontal="20" />
          <Flex style="FormRow">
            <Label text="Live preview" font-size="13" font-weight="500" />
            <Switch id="workspace-live" width="40" height="24" accessibility-label="Live preview"
                    checked="true" on-checked-changed="workspace-edit" />
          </Flex>
          <Divider margin-horizontal="20" />
          <Flex style="FormRow">
            <Label text="Preview scale" font-size="13" font-weight="500" />
            <Flex width="200" max-width="57%" flex-direction="row" align-items="center" gap="10">
              <Slider id="workspace-scale" flex-grow="1" min-width="0" height="26" value="0.5"
                    accessibility-label="Preview scale" on-value-changed="workspace-edit" />
              <Flex width="48" height="24" background="@color/shell" corner-radius="7" align-items="center" justify-content="center">
                <Label id="scale-value" text="100%" font-size="12" font-weight="600" text-color="@color/accent" />
              </Flex>
            </Flex>
          </Flex>
          <Flex flex-direction="row" margin-horizontal="20" margin-bottom="16" padding-horizontal="14"
                height="54" gap="12" corner-radius="10" background="@color/shell" align-items="center">
            <Label id="workspace-preview" text="Field notes" font-weight="600" font-size="16" flex-grow="1" min-width="0" flex-shrink="1" />
            <Label id="workspace-detail" text="Automatic" style="Caption" />
          </Flex>
          <Divider />
          <Flex style="FormRow" min-height="66" background="@color/shell" flex-wrap="wrap" align-content="center" padding-vertical="10">
            <CheckBox id="workspace-export" text="Include in export" on-checked-changed="workspace-edit" />
            <Flex flex-direction="row" gap="9" padding="4">
              <Button id="workspace-cancel" height="31" width="82" text="Cancel" icon="close" icon-gap="5" on-click="workspace-cancel" />
              <Button id="sample" height="31" width="124" style="DesktopPrimary" icon="check" icon-gap="5" text="Save changes" on-click="workspace-save" />
            </Flex>
          </Flex>
      </Flex>)xml"},
    {"Control states", "Design interaction hover pressed focus disabled icons", R"xml(
      <Flex id="sample" style="Inset" flex-direction="row" padding="14" gap="8" />
    )xml"},
    {           "Button",                 "Inputs ImageButton Borderless icons toolbar", R"xml(
      <Flex style="Inset" gap="10" padding="16" max-width="620">
        <Flex flex-direction="row" align-items="center" gap="5">
          <Label style="Heading" text="Buttons" flex-grow="1"/>
          <Button icon="back" accessibility-label="Back" borderless="true" width="30" height="30" padding="5" icon-size="16" on-click="log"/>
          <Button icon="forward" accessibility-label="Forward" borderless="true" width="30" height="30" padding="5" icon-size="16" on-click="log"/>
          <Button icon="search" accessibility-label="Search" borderless="true" width="30" height="30" padding="5" icon-size="16" on-click="log"/>
          <Button icon="share" text="Share" borderless="true" height="30" padding-horizontal="9" font-size="13" icon-gap="6" on-click="log"/>
          <Button icon="more" accessibility-label="More" borderless="true" width="30" height="30" padding="5" icon-size="16" on-click="log"/>
        </Flex>
        <Flex flex-direction="row" flex-wrap="wrap" gap="8">
          <Button id="sample" style="DesktopPrimary" text="Run action" on-click="log" />
          <Button text="Secondary" on-click="log" />
          <Button style="DesktopQuiet" text="Quiet" on-click="log" />
          <Button text="Disabled" enabled="false" />
        </Flex>
        <Divider />
        <Label style="Caption" text="Leading, trailing and icon only" />
        <Flex flex-direction="row" flex-wrap="wrap" gap="10">
          <Button text="Search" height="30" svg-icon-src="search.svg" icon-color="@color/ink" on-click="log" />
          <Button text="Find" height="30" icon-position="trailing" svg-icon-src="search.svg" icon-color="@color/ink" on-click="log" />
          <Button accessibility-label="Search" width="30" height="30" padding-horizontal="4"
                  svg-icon-src="search.svg" icon-color="@color/ink" on-click="log" />
          <ImageButton text="Search" height="30" enabled="false" svg-icon-src="search.svg" icon-color="@color/ink" />
        </Flex>
        <Divider/>
        <Label style="Heading" text="Borderless"/>
        <Flex id="borderless-states" flex-direction="row" gap="8" />
        <Divider/>
        <Flex flex-direction="row" align-items="center" gap="8" flex-wrap="wrap">
          <Button borderless="true" icon="share" text="Share" font-size="11" icon-gap="4" padding-horizontal="6" padding-vertical="3" on-click="log"/>
          <Button borderless="true" icon="share" text="Share" font-size="13" icon-gap="6" padding-horizontal="10" padding-vertical="5" on-click="log"/>
          <Button borderless="true" icon="share" text="Share" font-size="15" icon-gap="8" padding-horizontal="14" padding-vertical="7" on-click="log"/>
          <Button borderless="true" text="Edit" font-size="13" text-color="@color/accent" on-click="log"/>
        </Flex>
      </Flex>)xml"},
    {        "TextField", "Inputs EditText single multiline number password IME", R"xml(
      <Flex gap="8" width="100%" max-width="348">
        <TextField id="sample" placeholder="Text · try IME or emoji"
                   max-length="160" on-submit="log" on-text-changed="log" />
        <TextField input-type="number" placeholder="Number"
                   max-length="48" on-text-changed="log" />
        <TextField input-type="password" placeholder="Password"
                   max-length="48" on-text-changed="redact" />
        <TextField accessibility-label="Unavailable setting" text="Unavailable setting" enabled="false" />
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
      <RichEditor id="sample" accessibility-label="Formatted notes" width="100%" height="194" vertical-scrollbar="true"
                  delta='{"ops":[{"insert":"Field notes","attributes":{"bold":true}},{"insert":"\n","attributes":{"header":2}},{"insert":"Select or edit this text. "},{"insert":"The editor supports formatted runs.","attributes":{"italic":true}},{"insert":"\n"}]}' />
      )xml"},
    {     "MarkdownView",        "Text CommonMark GFM document reading", R"xml(
      <ScrollView width="100%" max-width="530" height="392" style="Inset">
        <MarkdownView id="sample" src="markdown-example.md" padding="20"
                      on-link-activated="log" />
      </ScrollView>)xml"},
    {   "MarkdownEditor",        "Text Markdown source editor", R"xml(
      <MarkdownEditor id="sample" accessibility-label="Markdown source" width="100%" height="360"
                      src="markdown-example.md" on-markdown-edited="log" />)xml"},
    {          "Console",                           "Text terminal input output", R"xml(
      <Console id="sample" accessibility-label="Console output" width="100%" height="190" prompt="› " placeholder="Enter a command" />)xml"},
    {   "sublime-editor",         "Text source code editing line numbers syntax", R"xml(
      <sublime-editor id="sample" accessibility-label="Source code" width="100%" height="210" line-numbers="true" language="cpp"
                      text="int main() {&#10;    return 0;&#10;}&#10;" />)xml"},
    {"SegmentedControl", "Inputs selection view switch tabs", R"xml(
      <SegmentedControl id="sample" items="Overview|Activity|Files" width="296" max-width="100%"
                        selected-index="1" on-selection-changed="log" />)xml"},
    {"Breadcrumb", "Navigation paths folders ancestors overflow", R"xml(
      <Breadcrumb id="sample" items="Workspace|Design|2026|Desktop|Coastline"
                  max-visible="4" max-width="100%" on-navigate="log" />)xml"},
    {         "ComboBox",                               "Inputs select dropdown", R"xml(
      <ComboBox id="sample" accessibility-label="Renderer" width="172" selected-index="1"
                items="Automatic (recommended)|CPU|GPU" popup-width="214" popup-max-height="160"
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
      <Slider id="sample" accessibility-label="Adjustment" width="280" height="23" value="0.45"
              progress-color="@color/accent" track-color="@color/line" on-value-changed="log" />)xml"},
    {          "SpinBox",                                       "Inputs integer", R"xml(
      <SpinBox id="sample" accessibility-label="Integer value" width="152" range="-20 120" value="24" step="2"
               on-value-changed="log" />)xml"},
    {    "DoubleSpinBox",                                       "Inputs decimal", R"xml(
      <DoubleSpinBox id="sample" accessibility-label="Decimal value" width="152" range="-2 12" value="1.25" step="0.25"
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
    {"Models", "DataModel SelectionModel command drag drop undo redo virtual million", R"xml(
      <Flex width="100%" max-width="458" gap="12" padding="16" background="@color/panel"
            corner-radius="13" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" gap="7" align-items="center">
          <Flex flex-grow="1" gap="2">
            <Label id="collection" text="Coastline" font-size="16" font-weight="650" text-color="@color/ink" />
            <Label id="hint" text="Drag photos to reorder" font-size="12" text-color="@color/muted" />
          </Flex>
          <Button bind-command="up" icon="up" font-size="13" icon-size="12" icon-gap="5" height="30" padding-horizontal="10" />
          <Button bind-command="down" icon="down" font-size="13" icon-size="12" icon-gap="5" height="30" padding-horizontal="10" />
        </Flex>
        <ListView id="sample" accessibility-label="Coastline photo order" height="238" row-height="34"
                  style="Inset" bind-drag="order" bind-model="photos" on-selection-changed="log" />
        <Flex flex-direction="row" gap="6" align-items="center">
          <Label id="position" text-color="@color/muted" flex-grow="1" font-size="12" />
          <Button bind-command="undo" font-size="13" icon="back" icon-size="11" icon-gap="4" height="28" padding-horizontal="9" />
          <Button bind-command="redo" font-size="13" icon="forward" icon-size="11" icon-gap="4" height="28" padding-horizontal="9" />
        </Flex>
      </Flex>)xml"},
    {"ToolBar", "Commands actions menu shortcuts undo redo tools", R"xml(
      <Flex width="100%" max-width="592" gap="7" padding="14" background="@color/panel"
            corner-radius="13" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" gap="6" align-items="center">
          <MenuBar id="editor-menu" flex-grow="1" flex-shrink="1" bind-menus="art|edit|view" on-command="log"/>
          <Label id="caption" font-size="12" text-color="@color/muted" padding-horizontal="6"/>
        </Flex>
        <ToolBar id="sample" bind-commands="undo|redo|-|add|palette|-|guides"
                 show-labels="true" on-command="log"/>
        <CanvasView id="poster" height="200" layer-cache="false"/>
      </Flex>)xml"},
    {"MenuBar", "Commands actions menu shortcuts undo redo tools", R"xml(
      <Flex width="100%" max-width="592" gap="7" padding="14" background="@color/panel"
            corner-radius="13" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" gap="6" align-items="center">
          <MenuBar id="sample" flex-grow="1" flex-shrink="1" bind-menus="art|edit|view" on-command="log"/>
          <Label id="caption" font-size="12" text-color="@color/muted" padding-horizontal="6"/>
        </Flex>
        <ToolBar id="editor-tools" bind-commands="undo|redo|-|add|palette|-|guides"
                 show-labels="false" on-command="log"/>
        <CanvasView id="poster" height="200" layer-cache="false"/>
      </Flex>)xml"},
    {"GridView", "Data virtual thumbnails assets gallery grid selection", R"xml(
      <Flex width="100%" max-width="592" gap="10" padding="15" background="@color/panel"
            corner-radius="13" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" align-items="center" gap="10" padding-horizontal="3">
          <Label id="art-title" text="Landscapes" font-size="17" font-weight="650" text-color="@color/ink"/>
          <Label id="art-count" flex-grow="1" font-size="12" text-color="@color/muted"/>
          <SegmentedControl id="density" width="148" height="28" items="Compact|Large" selected-index="0"
                            accessibility-label="Thumbnail size"/>
        </Flex>
        <GridView id="sample" accessibility-label="Landscapes" height="282" item-width="116" item-height="90"
                  item-gap="6" multi-select="true" bind-model="art" item-template="landscape"
                  on-selection-changed="log" on-item-activated="log"/>
      </Flex>)xml"},
    {"TreeTableView", "Data outline virtual folders files columns sort edit", R"xml(
      <Flex width="100%" max-width="592" gap="12" padding="16" background="@color/panel"
            corner-radius="13" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" align-items="center" gap="9">
          <Label id="project" text="Project files" font-size="17" font-weight="650" text-color="@color/ink"/>
          <Label id="count" flex-grow="1" font-size="12" text-color="@color/muted"/>
          <Button id="fold" text="Collapse all" icon="up" icon-size="11" icon-gap="5" font-size="13"
                  padding-horizontal="10" height="28"/>
        </Flex>
        <TreeTableView id="sample" accessibility-label="Project files" height="316" row-height="35"
          header-height="35" columns="Name|Kind|Size|Modified" column-widths="248|103|91|104"
          indent="17" show-icons="true" frozen-columns="1" bind-model="project-files" column-editable="true|false|false|false"
          editable="true" sortable="true" empty-text="No files"
          border-width="hairline" border-color="@color/field-line" corner-radius="8"
          on-cell-edited="log" on-node-expanded="log" on-node-collapsed="log"/>
        <Label id="hint" text-color="@color/muted" font-size="12"/>
      </Flex>)xml"},
    {"TableView", "Data virtual spreadsheet columns freeze sort filter edit cells", R"xml(
      <Flex width="100%" max-width="592" gap="14" padding="16" background="@color/panel"
            corner-radius="13" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" align-items="center" gap="10">
          <Label id="album" text="Coastline" font-size="17" font-weight="650" text-color="@color/ink"/>
          <Label id="table-status" flex-grow="1" font-size="12" text-color="@color/muted"/>
          <TextField id="find-file" accessibility-label="Filter photos" placeholder="Filter photos"
                     width="162" height="31" font-size="13"/>
        </Flex>
        <TableView id="sample" accessibility-label="Coastline photos" height="292" row-height="36"
          columns="Name|Format|Resolution|Modified" column-widths="192|94|144|115" frozen-columns="1"
          bind-model="assets" editable="true" sortable="true" empty-text="No matching photos"
          border-width="hairline" border-color="@color/field-line" corner-radius="8"
          on-cell-edited="log" on-cells-pasted="log"/>
        <Label id="table-hint" text-color="@color/muted" font-size="12"/>
      </Flex>)xml"},
    {         "ListView",                    "Layout RecyclerView virtual 50000", R"xml(
      <ListView id="sample" accessibility-label="Records" style="Inset" height="315"
                scrollbar-thumb-color="@color/scroll-thumb" />)xml"},
    {         "TreeView",                 "Layout outline files folders virtual", R"xml(
      <Flex width="300" gap="8">
        <Flex flex-direction="row" gap="6">
          <TextField id="tree-query" placeholder="Find a node" flex-grow="1"
                     on-key-command="tree-search-key" />
          <Button text="Find next" width="86" on-click="tree-search" />
        </Flex>
        <TreeView id="sample" accessibility-label="Project files" style="Inset" height="294" width="300" drag-enabled="true" multi-select="true"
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
      <ScrollBar id="sample" accessibility-label="Document position" width="16" height="250" content-size="800" viewport-size="250"
                 offset="125" thumb-color="@color/scroll-thumb" track-color="@color/line"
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
               border-width="1px" border-color="@color/accent" hover-background="@color/hover"
               pressed-background="@color/pressed" disabled-opacity="0.45" corner-radius="10"
               on-pointer-down="log" />)xml"},
    {"Tooltip", "Overlays help hover keyboard shortcut", R"xml(
      <Button id="sample" icon="share" text="Export" icon-size="12" icon-gap="6" font-size="13"
              raised="true" width="105" height="32" tooltip="Export selected images" on-click="toast" />)xml"},
    {"Toast", "Overlays banner progress invite actions", R"xml(
      <Flex gap="15" padding="16" align-items="center" width="406" max-width="100%">
        <Toast id="sample" kind="success" title="Export complete" message="12 images saved to Coastline"
               meta="Just now" on-dismissed="log"/>
        <Toast id="backup" kind="backup" title="Backing up workspace" message="Design files · 136 MB / 200 MB"
               meta="68%" progress="0.68" on-dismissed="log"/>
        <Toast id="invite" kind="invite" title="Project invitation" message="Lin invited you to Product Design."
               meta="2m ago" secondary="Ignore" action="Accept" on-action="log" on-dismissed="log"/>
        <Button id="show-toast" icon="share" text="Export" icon-size="12" icon-gap="5" font-size="13"
                raised="true" width="106" height="30" on-click="toast"/>
      </Flex>)xml"},
    {"Notification", "Overlays desktop system banner", R"xml(
      <Button id="sample" style="DesktopPrimary" text="Send notification" raised="true" font-size="13"
              width="160" height="32" on-click="notify"/>)xml"},
    {"ColorPickerWindow",                           "Overlays color picker well", R"xml(
      <Flex width="100%" max-width="394" gap="14" padding="16" background="@color/panel"
            corner-radius="12" border-width="hairline" border-color="@color/field-line">
        <Flex flex-direction="row" align-items="center" gap="10">
          <Element id="color-well" width="36" height="36" corner-radius="9" background="#ED623F"/>
          <Flex flex-grow="1" gap="3">
            <Label id="color-title" text="Fill color" font-weight="600" font-size="14"/>
            <Label id="color-value" text="#ED623F" text-color="@color/muted" font-size="12"/>
          </Flex>
          <Button id="edit-color" text="Edit color" height="30" padding-horizontal="12" on-click="color-picker"/>
        </Flex>
        <Button id="sample" style="DesktopPrimary" text="New color" height="32"
                icon="plus" icon-size="12" icon-gap="5" on-click="color-picker"/>
      </Flex>)xml"},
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
        <ImageView accessibility-label="A path along a rocky coast" width="100%" height="148" object-fit="cover" corner-radius="10" clip-to-outline="true"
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
        <ProgressBar id="sample" accessibility-label="Progress" width="260" height="12" value="0.62"
                     progress-color="@color/accent" track-color="@color/line" />
        <Slider accessibility-label="Set progress" width="260" height="28" value="0.62" progress-color="@color/accent"
                track-color="@color/line" on-value-changed="progress" />
      </Flex>)xml"},
    {"ActivityIndicator",                            "Display spinner animation", R"xml(
      <Flex gap="16" flex-direction="row" align-items="center">
        <ActivityIndicator id="sample" width="23" height="23" color="@color/accent" />
        <Button text="Toggle running" width="150" on-click="toggle-indicator" />
      </Flex>)xml"},
    {        "ImageView",                                 "Display bitmap image", R"xml(
      <ImageView id="sample" accessibility-label="A path along a rocky coast" style="Media" width="100%" height="264" corner-radius="10" clip-to-outline="true"
                 src="../chat/assets/coast.jpg" />)xml"},
    {          "GifView",                                  "Play animated GIF", R"xml(
      <GifView id="sample" accessibility-label="Animated GIF example" style="Media" width="168" height="168" src="../assets/gif-demo.gif"
               loop="true" autoplay="true" object-fit="contain" />)xml"},
    {          "SvgView",                                  "Display vector icon", R"xml(
      <SvgView id="sample" accessibility-label="White four-square grid on blue" style="Media" width="128" height="128" src="../assets/mark.svg" />)xml"},
    {       "LottieView",                            "Display Skottie animation", R"xml(
      <LottieView id="sample" accessibility-label="Pulsing blue square" style="Media" width="220" height="156" src="../assets/pulse.json"
                  autoplay="true" loop="true" />)xml"},
    {       "CanvasView",                                  "Display custom Skia", R"xml(
      <CanvasView id="sample" accessibility-label="Bar chart, 25, 57, 43, 79, 63, 91 percent" style="Media" width="304" height="184" on-pointer-down="log" />)xml"},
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
