package com.nxr.platform;

import java.net.Inet4Address;
import java.net.Inet6Address;
import java.net.InetAddress;
import java.net.InterfaceAddress;
import java.net.NetworkInterface;
import java.net.SocketException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Enumeration;
import java.util.List;

/** Reads local interface metadata exposed to the application by Android. */
final class AndroidNetworkInterfaces {
    private AndroidNetworkInterfaces() {}

    /** Encodes a status field followed by interface headers and their address records. */
    static byte[][] inventory() {
        List<String> fields = new ArrayList<>();
        fields.add("0");
        try {
            Enumeration<NetworkInterface> devices = NetworkInterface.getNetworkInterfaces();
            while (devices != null && devices.hasMoreElements()) {
                NetworkInterface device = devices.nextElement();
                List<String> addresses = new ArrayList<>();
                for (InterfaceAddress address : device.getInterfaceAddresses()) {
                    appendAddress(addresses, address);
                }
                String name = device.getDisplayName();
                fields.add(device.getName());
                fields.add(name == null ? device.getName() : name);
                fields.add(device.getIndex() > 0 ? Integer.toString(device.getIndex()) : "");
                fields.add(macAddress(device));
                fields.add(up(device));
                fields.add(loopback(device));
                fields.add(Integer.toString(addresses.size() / 4));
                fields.addAll(addresses);
            }
        } catch (SecurityException denied) {
            return new byte[][] {{'2'}};
        } catch (SocketException unavailable) {
            return new byte[][] {{'1'}};
        }

        byte[][] result = new byte[fields.size()][];
        for (int i = 0; i < fields.size(); ++i) {
            result[i] = fields.get(i).getBytes(StandardCharsets.UTF_8);
        }
        return result;
    }

    /** Encodes the numeric IP address, prefix length and native IPv6 scope separately. */
    private static void appendAddress(List<String> fields, InterfaceAddress record) {
        InetAddress address = record.getAddress();
        boolean ipv4 = address instanceof Inet4Address;
        if (!ipv4 && !(address instanceof Inet6Address)) {
            return;
        }
        String text = address.getHostAddress();
        int zone = text.indexOf('%');
        int scope = ipv4 ? 0 : ((Inet6Address) address).getScopeId();
        int prefix = record.getNetworkPrefixLength();
        fields.add(ipv4 ? "4" : "6");
        fields.add(zone < 0 ? text : text.substring(0, zone));
        fields.add(prefix >= 0 && prefix <= (ipv4 ? 32 : 128) ? Integer.toString(prefix) : "");
        fields.add(scope > 0 ? Integer.toString(scope) : "");
    }

    /** Converts a real six-octet MAC address when Android exposes it to this application. */
    private static String macAddress(NetworkInterface device) {
        try {
            byte[] address = device.getHardwareAddress();
            if (address == null || address.length != 6) {
                return "";
            }
            final char[] hex = "0123456789abcdef".toCharArray();
            StringBuilder text = new StringBuilder(17);
            for (byte octet : address) {
                if (text.length() != 0) {
                    text.append(':');
                }
                text.append(hex[(octet & 0xff) >>> 4]).append(hex[octet & 0x0f]);
            }
            String value = text.toString();
            return value.equals("00:00:00:00:00:00") || value.equals("02:00:00:00:00:00")
                    ? "" : value;
        } catch (SocketException | SecurityException hidden) {
            return "";
        }
    }

    /** Returns the system's up flag, or an empty field when the query failed. */
    private static String up(NetworkInterface device) {
        try {
            return device.isUp() ? "1" : "0";
        } catch (SocketException | SecurityException unavailable) {
            return "";
        }
    }

    /** Returns the loopback flag, or an empty field when the query failed. */
    private static String loopback(NetworkInterface device) {
        try {
            return device.isLoopback() ? "1" : "0";
        } catch (SocketException | SecurityException unavailable) {
            return "";
        }
    }
}
