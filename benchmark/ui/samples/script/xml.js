const page = UI.FromXml(`
    <Column padding="24" gap="16">
        <Text id="status" font-size="20" text="Ready"/>
        <Row gap="10">
            <Button id="add" text="Add one" on-click="increment"/>
            <Button id="reset" text="Reset" enabled="false"/>
        </Row>
    </Column>
`);

const status = page.QuerySelector("#status");
const reset = page.QuerySelector("#reset");
let count = 0;
UI.Action("increment", () => {
    status.textContent = "Count: " + (++count);
    reset.enabled = true;
});

reset.On("click", function() {
    count = 0;
    status.textContent = "Ready";
    this.enabled = false;
});

UI.OpenWindow(page, {title: "XOS  /  JavaScript XML", width: 420, height: 200});
