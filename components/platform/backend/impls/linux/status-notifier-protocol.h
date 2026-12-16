/**
 * @file status-notifier-protocol.h
 * @brief Names the local D-Bus endpoints for Linux status notifier items.
 */

#ifndef NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_PROTOCOL_H
#define NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_PROTOCOL_H

namespace XOS::Platform::Internal {

/**
 * @brief Well-known name used by KDE and interoperable status notifier watchers.
 */
inline constexpr char kStatusNotifierWatcher[] = "org.kde.StatusNotifierWatcher";

/**
 * @brief Object path owned by the desktop watcher.
 */
inline constexpr char kStatusNotifierWatcherPath[] = "/StatusNotifierWatcher";

/**
 * @brief Exported status notifier object on the item's private connection.
 */
inline constexpr char kStatusNotifierPath[] = "/StatusNotifierItem";

/**
 * @brief Menu object read by a compatible tray host.
 */
inline constexpr char kStatusNotifierMenuPath[] = "/MenuBar";

/**
 * @brief KDE-compatible status notifier item contract.
 */
inline constexpr char kStatusNotifierXml[] = R"NXRSNI(
<node>
  <interface name="org.kde.StatusNotifierItem">
    <method name="ContextMenu"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
    <method name="Activate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
    <method name="SecondaryActivate"><arg type="i" direction="in"/><arg type="i" direction="in"/></method>
    <method name="Scroll"><arg type="i" direction="in"/><arg type="s" direction="in"/></method>
    <property name="Category" type="s" access="read"/>
    <property name="Id" type="s" access="read"/>
    <property name="Title" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="WindowId" type="u" access="read"/>
    <property name="IconThemePath" type="s" access="read"/>
    <property name="IconName" type="s" access="read"/>
    <signal name="NewIcon"/>
    <property name="IconPixmap" type="a(iiay)" access="read"/>
    <property name="OverlayIconName" type="s" access="read"/>
    <property name="OverlayIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionIconName" type="s" access="read"/>
    <property name="AttentionIconPixmap" type="a(iiay)" access="read"/>
    <property name="AttentionMovieName" type="s" access="read"/>
    <property name="ToolTip" type="(sa(iiay)ss)" access="read"/>
    <property name="ItemIsMenu" type="b" access="read"/>
    <property name="Menu" type="o" access="read"/>
  </interface>
</node>
)NXRSNI";

/**
 * @brief D-Bus menu methods used by the desktop to render and activate tray actions.
 */
inline constexpr char kStatusNotifierMenuXml[] = R"NXRDM(
<node>
  <interface name="com.canonical.dbusmenu">
    <method name="GetLayout">
      <arg type="i" direction="in"/><arg type="i" direction="in"/><arg type="as" direction="in"/>
      <arg type="u" direction="out"/><arg type="(ia{sv}av)" direction="out"/>
    </method>
    <method name="GetGroupProperties">
      <arg type="ai" direction="in"/><arg type="as" direction="in"/>
      <arg type="a(ia{sv})" direction="out"/>
    </method>
    <method name="GetProperty">
      <arg type="i" direction="in"/><arg type="s" direction="in"/><arg type="v" direction="out"/>
    </method>
    <method name="Event">
      <arg type="i" direction="in"/><arg type="s" direction="in"/>
      <arg type="v" direction="in"/><arg type="u" direction="in"/>
    </method>
    <method name="EventGroup">
      <arg type="a(isvu)" direction="in"/><arg type="ai" direction="out"/>
    </method>
    <method name="AboutToShow">
      <arg type="i" direction="in"/><arg type="b" direction="out"/>
    </method>
    <method name="AboutToShowGroup">
      <arg type="ai" direction="in"/><arg type="ai" direction="out"/><arg type="ai" direction="out"/>
    </method>
    <property name="Version" type="u" access="read"/>
    <property name="TextDirection" type="s" access="read"/>
    <property name="Status" type="s" access="read"/>
    <property name="IconThemePath" type="as" access="read"/>
  </interface>
</node>
)NXRDM";

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_LINUX_STATUS_NOTIFIER_PROTOCOL_H
