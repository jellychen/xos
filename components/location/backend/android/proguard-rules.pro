# JNI uses the bridge and nested request names when loading the native module.
-keep class org.xos.location.LocationBridge { *; }
-keep class org.xos.location.LocationBridge$Request { *; }
