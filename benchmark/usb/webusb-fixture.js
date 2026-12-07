/* Minimal USB device for testing the native WebUSB backend under Node.js. */
const assertUsb = require("node:assert/strict");
const usbDeviceDescriptor = [
    18, 1, 0, 2, 0, 0, 0, 64, 9, 0x12, 1, 0, 0, 1, 1, 2, 3, 1,
];
const usbConfigurationDescriptor = [
    9, 2, 32, 0, 1, 1, 0, 0x80, 50,
    9, 4, 2, 0, 2, 0xff, 0, 0, 0,
    7, 5, 0x81, 2, 64, 0, 0,
    7, 5, 0x01, 2, 64, 0, 0,
];
const usbReply = (bytes) => ({status: "ok", data: new DataView(Uint8Array.from(bytes).buffer)});
let usbClaims = 0;
let usbLanguageReads = 0;
let usbReleases = 0;
let usbIsOpen = false;
const usbFixture = {
    vendorId: 0x1209,
    productId: 1,
    deviceVersionMajor: 1,
    deviceVersionMinor: 0,
    deviceVersionSubminor: 0,
    usbVersionMajor: 2,
    usbVersionMinor: 0,
    usbVersionSubminor: 0,
    deviceClass: 0,
    deviceSubclass: 0,
    deviceProtocol: 0,
    configurations: [{configurationValue: 1}],
    configuration: {configurationValue: 1},
    async open() {
        assertUsb.equal(usbIsOpen, false);
        usbIsOpen = true;
    },
    async close() {
        assertUsb.equal(usbIsOpen, true);
        usbIsOpen = false;
        if (usbClaims > usbReleases) {
            usbReleases += 1;
        }
    },
    async controlTransferIn(setup, length) {
        assertUsb.equal(usbIsOpen, true);
        assertUsb.equal(setup.recipient, "device");
        assertUsb.equal(setup.requestType, "standard");
        if (setup.request === 8) {
            return usbReply([1]);
        }
        assertUsb.equal(setup.request, 6);
        const descriptors = {
            0x100: usbDeviceDescriptor,
            0x200: usbConfigurationDescriptor,
            0x300: [4, 3, 9, 4],
            0x301: [6, 3, 0x82, 0x53, 0x46, 0x55],
            0x302: [6, 3, 0x3d, 0xd8, 0, 0xde],
        };
        if (setup.value === 0x300) {
            usbLanguageReads += 1;
        }
        if (setup.value > 0x300) {
            assertUsb.equal(setup.index, 0x409);
        }
        if (setup.value === 0x303) {
            return {status: "stall", data: null};
        }
        return usbReply(descriptors[setup.value].slice(0, length));
    },
    async controlTransferOut(setup, data) {
        assertUsb.equal(usbIsOpen, true);
        assertUsb.equal(setup.requestType, "vendor");
        assertUsb.equal(setup.request, 1);
        assertUsb.equal(data.length, 0);
        return {status: "ok", bytesWritten: 0};
    },
    async claimInterface(number) {
        assertUsb.equal(usbIsOpen, true);
        assertUsb.equal(number, 2);
        usbClaims += 1;
    },
    async releaseInterface(number) {
        assertUsb.equal(usbIsOpen, true);
        assertUsb.equal(number, 2);
        usbReleases += 1;
    },
    async transferIn(endpoint, length) {
        assertUsb.equal(usbClaims, 1);
        assertUsb.equal(endpoint, 1);
        if (length === 15) {
            await new Promise(resolve => setTimeout(resolve, 100));
        } else {
            assertUsb.equal(length, 16);
        }
        return usbReply([10, 20, 30]);
    },
    async transferOut(endpoint, data) {
        assertUsb.equal(usbClaims, 1);
        assertUsb.equal(endpoint, 1);
        assertUsb.deepEqual(Array.from(data), [4, 5]);
        return {status: "ok", bytesWritten: 2};
    },
};
Object.defineProperty(globalThis, "navigator", {
    configurable: true,
    value: {usb: {async getDevices() {
        return globalThis.xosUsbFixtureVisible === false ? [] : [usbFixture];
    }}},
});
process.on("exit", (code) => {
    if (code === 0) {
        assertUsb.equal(usbIsOpen, false);
        assertUsb.equal(usbClaims, 1);
        assertUsb.equal(usbReleases, 1);
        assertUsb.equal(usbLanguageReads, 1);
    }
});
