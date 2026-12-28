target("system-fonts")
    add_files("../unix/files.cc")
    add_defines('XOS_SYSTEM_FONTS_DIRS="/usr/X11R7/lib/X11/fonts","/usr/pkg/share/fonts","/usr/pkg/lib/X11/fonts"')
target_end()
