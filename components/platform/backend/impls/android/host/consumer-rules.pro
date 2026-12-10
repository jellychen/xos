-keep class com.nxr.platform.PlatformBackendProvider {
    native <methods>;
    private static byte[] timeZone();
    private static boolean supportsStatus(android.content.Context, int);
    private static boolean isWearDevice(android.content.Context);
    private static int desktopShortcut(android.content.Context, byte[], boolean);
    private static boolean startStatusObserver(android.content.Context, int);
    private static void stopStatusObserver(int);
    private static byte[] readClipboard(android.content.Context);
    private static int writeClipboard(android.content.Context, byte[]);
    private static int scheduleAccess(android.content.Context, int);
    private static byte[][] scheduleData(android.content.Context, int, long, long, byte[][], long);
    private static int localReminder(android.content.Context, long, byte[][]);
    private static byte[][] networkInterfaceInventory();
    private static byte[][] hardwareInventory(android.content.Context, boolean);
    private static byte[][] inputMethod(android.content.Context);
    private static long[] snapshot(android.content.Context, int);
    private static int control(android.content.Context, int, int);
    private static byte[] directory(android.content.Context, boolean);
    private static byte[] homeDirectory(android.content.Context);
    private static int intent(android.content.Context, java.lang.String, java.lang.String, boolean, boolean);
    private static int openFile(android.content.Context, byte[], java.lang.String, boolean);
}
